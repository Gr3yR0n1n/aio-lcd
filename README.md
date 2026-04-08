# aio-lcd

Minimal C replacement for `trcc video` — loops a pre-baked MJPEG on the
ChiZhu Tech GrandVision 360 AIO LCD (87AD:70DB) via USB bulk transfer.

Cuts CPU from ~25% (Python trcc) to ~1% (C + direct libusb).

## Requirements

- Linux host (Ubuntu 24.04+ recommended)
- `libusb-1.0-0-dev` (build), `libusb-1.0-0` (runtime)
- `ffmpeg` on the remote host (for baking the MJPEG; not needed at runtime)
- USB device 87AD:70DB (ChiZhu Tech GrandVision 360 AIO)

## Build

```sh
make
```

## Deploy

Edit the configuration block at the top of `deploy.sh` to match your server:

```sh
REMOTE=myserver       # SSH host (hostname, alias, or user@host)
REMOTE_USER=myuser    # non-root user on the remote host
VIDEO_SRC=/usr/share/video/aio.mp4   # source video on the remote host
VIDEO_OUT=/usr/share/video/aio.mjpeg # destination for the baked MJPEG
FPS=15
```

Then run from your local machine:

```sh
./deploy.sh
```

`deploy.sh` will:
1. rsync source to `$REMOTE:/home/$REMOTE_USER/aio-lcd/`
2. Build the binary on the remote host
3. Probe the device resolution (defaults to 1600×720 if device is busy)
4. Bake the source video → `/tmp/aio.mjpeg` via ffmpeg (no sudo needed)
5. Write `sudo-install.sh` on the remote host

Then SSH into the remote host and run:

```sh
sudo /home/$REMOTE_USER/aio-lcd/sudo-install.sh
```

This stops the old service, moves the MJPEG into place, installs the binary
to `/usr/local/bin/aio-lcd`, writes the systemd service file, and restarts.

**One-time setup for passwordless future deploys** (optional):

```sh
echo "$REMOTE_USER ALL=(root) NOPASSWD: /bin/systemctl, /usr/bin/install, /usr/bin/tee" \
  | sudo tee /etc/sudoers.d/aio-lcd
```

## Usage

```sh
aio-lcd [--fps N] <video.mjpeg>
aio-lcd --probe          # handshake only: print WxH and exit
```

Default: 15 fps.

## Why MJPEG?

The AIO LCD device expects raw JPEG frames sent over USB — not H.264 or any
container format. Python trcc decoded the MP4 and re-encoded each frame to JPEG
at runtime, which burned ~25% CPU.

`aio-lcd` pre-bakes the video once (via `deploy.sh`):

```
aio.mp4 (H.264, ~2 MB) ──ffmpeg──▶ aio.mjpeg (raw JPEGs, ~22 MB)
```

MJPEG is simply JPEG frames concatenated back-to-back — no codec, no container.
At runtime the binary reads the next JPEG out of the file and sends it straight
to USB. No decode, no encode. That's where the CPU saving comes from.

To convert an MP4 manually (replace `1600x720` with your device resolution):

```sh
ffmpeg -i input.mp4 -vf 'scale=1600:720' -r 15 -q:v 3 -f mjpeg output.mjpeg
```

`deploy.sh` runs this automatically using the resolution reported by `--probe`.

## Protocol

USB bulk transfers to VID:PID 87AD:70DB. Protocol reverse-engineered from
the Python `trcc` source (`bulk_usblcdnew` implementation).

- **Handshake:** 64-byte write, 1024-byte read. PM=resp[24] → device type.
- **Frame:** 64-byte header + JPEG payload in 16 KiB chunks + optional ZLP.
- **Header:** magic(4) + cmd(4) + width(4) + height(4) + zeros + mode=2(4) + len(4)

## Version

See [VERSION](VERSION) and [CHANGELOG](CHANGELOG.md).
