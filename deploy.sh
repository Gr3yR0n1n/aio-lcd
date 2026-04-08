#!/usr/bin/env bash
# deploy.sh — build aio-lcd on agrabah, bake MJPEG, install, restart service
set -euo pipefail

REMOTE=agrabah
REMOTE_DIR=~/trcc
VIDEO_SRC=/usr/share/video/aio.mp4
VIDEO_OUT=/usr/share/video/aio.mjpeg
SERVICE=trcc-aio.service
BINARY=/usr/local/bin/aio-lcd
FPS=15

# ── 1. Sync source ───────────────────────────────────────────────
echo "==> Syncing source to $REMOTE:$REMOTE_DIR/"
rsync -av --exclude='.git' --exclude='aio-lcd' --exclude='*.mjpeg' \
    "$(dirname "$0")/" "$REMOTE:$REMOTE_DIR/"

# ── 2. Install build dep if missing ─────────────────────────────
ssh "$REMOTE" "dpkg -l libusb-1.0-0-dev &>/dev/null || sudo apt-get install -y libusb-1.0-0-dev"

# ── 3. Build ─────────────────────────────────────────────────────
echo "==> Building on $REMOTE"
ssh "$REMOTE" "cd $REMOTE_DIR && make clean && make"

# ── 4. Stop service ──────────────────────────────────────────────
echo "==> Stopping $SERVICE"
ssh "$REMOTE" "sudo systemctl stop $SERVICE || true"
sleep 1

# ── 5. Probe device resolution ──────────────────────────────────
echo "==> Probing device resolution"
RESOLUTION=$(ssh "$REMOTE" "sudo $REMOTE_DIR/aio-lcd --probe 2>/dev/null")
if [[ -z "$RESOLUTION" ]]; then
    echo "WARNING: probe failed, defaulting to 1600x720"
    RESOLUTION="1600x720"
fi
W="${RESOLUTION%x*}"
H="${RESOLUTION#*x}"
echo "    Device: ${W}x${H}"

# ── 6. Bake MJPEG ───────────────────────────────────────────────
# NOTE: FBL=114 (1600x720) devices may need 180° rotation.
# If the display appears upside-down after deploy, add:
#   -vf "scale=${W}:${H},rotate=PI:fillcolor=black"
# and re-run deploy.sh.
echo "==> Baking MJPEG: $VIDEO_SRC → $VIDEO_OUT at ${W}x${H} ${FPS}fps"
ssh "$REMOTE" "ffmpeg -y -i $VIDEO_SRC \
    -vf 'scale=${W}:${H}' \
    -r $FPS \
    -q:v 3 \
    -f mjpeg \
    $VIDEO_OUT"

# ── 7. Install binary ────────────────────────────────────────────
echo "==> Installing $BINARY"
ssh "$REMOTE" "sudo install -m 755 $REMOTE_DIR/aio-lcd $BINARY"

# ── 8. Update service ExecStart ─────────────────────────────────
echo "==> Updating $SERVICE"
ssh "$REMOTE" "sudo tee /etc/systemd/system/$SERVICE > /dev/null <<'EOF'
[Unit]
Description=AIO LCD video loop (aio-lcd)
After=multi-user.target

[Service]
Type=simple
User=root
ExecStart=$BINARY $VIDEO_OUT --fps $FPS
Restart=on-failure
RestartSec=5

[Install]
WantedBy=multi-user.target
EOF"

ssh "$REMOTE" "sudo systemctl daemon-reload && sudo systemctl start $SERVICE"

# ── 9. Verify ────────────────────────────────────────────────────
sleep 2
echo "==> Service status:"
ssh "$REMOTE" "systemctl status $SERVICE --no-pager -l | head -15"

echo ""
echo "Done. Version $(cat "$(dirname "$0")/VERSION")"
echo "If the display is upside-down, add 'rotate=PI' to the ffmpeg vf filter in deploy.sh and re-run."
