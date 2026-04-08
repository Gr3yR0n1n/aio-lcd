#!/usr/bin/env bash
# deploy.sh — build aio-lcd on agrabah, bake MJPEG, install, restart service
#
# Non-sudo steps run automatically.
# Sudo steps are written to ~/trcc/sudo-install.sh on agrabah.
# Run that script once on agrabah to complete the install.
#
# One-time setup for passwordless future deploys:
#   echo "agrabah ALL=(root) NOPASSWD: /bin/systemctl, /usr/bin/install, /usr/bin/tee" \
#     | sudo tee /etc/sudoers.d/aio-lcd
set -euo pipefail

REMOTE=agrabah
REMOTE_DIR=/home/agrabah/trcc
VIDEO_SRC=/usr/share/video/aio.mp4
VIDEO_OUT=/usr/share/video/aio.mjpeg
SERVICE=trcc-aio.service
BINARY=/usr/local/bin/aio-lcd
FPS=15

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"

# ── 1. Sync source ───────────────────────────────────────────────
echo "==> Syncing source to $REMOTE:$REMOTE_DIR/"
rsync -av --exclude='.git' --exclude='aio-lcd' --exclude='*.mjpeg' \
    "$SCRIPT_DIR/" "$REMOTE:$REMOTE_DIR/"

# ── 2. Build ─────────────────────────────────────────────────────
echo "==> Building on $REMOTE"
ssh "$REMOTE" "cd $REMOTE_DIR && make clean && make"

# ── 3. Probe device resolution ───────────────────────────────────
# Probe runs as root via sudo; falls back to confirmed default if device busy.
echo "==> Probing device resolution"
RESOLUTION=$(ssh "$REMOTE" "sudo $REMOTE_DIR/aio-lcd --probe 2>/dev/null" 2>/dev/null || true)
if [[ -z "$RESOLUTION" || ! "$RESOLUTION" =~ ^[0-9]+x[0-9]+$ ]]; then
    echo "    Probe skipped (needs sudo or device busy), using default 1600x720"
    RESOLUTION="1600x720"
fi
W="${RESOLUTION%x*}"
H="${RESOLUTION#*x}"
echo "    Device: ${W}x${H}"

# ── 4. Bake MJPEG to /tmp (no sudo needed) ───────────────────────
echo "==> Baking MJPEG at ${W}x${H} ${FPS}fps → /tmp/aio.mjpeg"
# NOTE: FBL=114 (1600x720) may need 180° rotation if display is upside-down.
# Change the vf filter to: 'scale=${W}:${H},rotate=PI:fillcolor=black'
ssh "$REMOTE" "ffmpeg -y -i $VIDEO_SRC \
    -vf 'scale=${W}:${H}' \
    -r $FPS \
    -q:v 3 \
    -f mjpeg \
    /tmp/aio.mjpeg"

# ── 5. Write sudo-install.sh on agrabah ──────────────────────────
echo "==> Writing $REMOTE_DIR/sudo-install.sh"
ssh "$REMOTE" "cat > $REMOTE_DIR/sudo-install.sh" <<ENDSSH
#!/usr/bin/env bash
set -e

echo "--- Stopping $SERVICE"
systemctl stop $SERVICE || true
sleep 1

echo "--- Installing MJPEG to $VIDEO_OUT"
mv /tmp/aio.mjpeg $VIDEO_OUT

echo "--- Installing $BINARY"
install -m 755 $REMOTE_DIR/aio-lcd $BINARY

echo "--- Writing $SERVICE"
cat > /etc/systemd/system/$SERVICE <<'SERVICE_EOF'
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
SERVICE_EOF

echo "--- Reloading and starting $SERVICE"
systemctl daemon-reload
systemctl start $SERVICE
sleep 2
systemctl status $SERVICE --no-pager -l | head -15
echo "Done."
ENDSSH
ssh "$REMOTE" "chmod +x $REMOTE_DIR/sudo-install.sh"

echo ""
echo "Build and MJPEG bake complete."
echo ""
echo "To finish the install, run on agrabah:"
echo "  sudo $REMOTE_DIR/sudo-install.sh"
echo ""
echo "Version: $(cat "$SCRIPT_DIR/VERSION")"
