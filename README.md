# aio-lcd

Minimal C replacement for `trcc video` — loops a pre-baked MJPEG on the
ChiZhu Tech GrandVision 360 AIO LCD (87AD:70DB) via USB bulk transfer.

Cuts CPU from ~25% (Python trcc) to ~1% (C + direct libusb).

## Requirements

- Linux (Ubuntu 24.04+)
- `libusb-1.0-dev`
- `ffmpeg` (for baking the MJPEG; not needed at runtime)
- USB device 87AD:70DB with udev permissions configured

## Build

```sh
make
```

## Deploy

From this directory on your local machine:

```sh
./deploy.sh
```

`deploy.sh` will:
1. rsync source to `agrabah:/home/agrabah/trcc/`
2. Build the binary on agrabah
3. Probe device resolution (defaults to 1600×720 if device is busy)
4. Bake `/usr/share/video/aio.mp4` → `/tmp/aio.mjpeg` via ffmpeg
5. Write `sudo-install.sh` on agrabah

Then run on agrabah to complete the install:

```sh
sudo /home/agrabah/trcc/sudo-install.sh
```

`sudo-install.sh` stops the old service, moves the MJPEG into place, installs
the binary to `/usr/local/bin/aio-lcd`, writes the updated service file, and
restarts.

**One-time setup for passwordless future deploys** (optional):

```sh
echo "agrabah ALL=(root) NOPASSWD: /bin/systemctl, /usr/bin/install, /usr/bin/tee, /home/agrabah/trcc/aio-lcd" \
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

## Protocol

USB bulk transfers to VID:PID 87AD:70DB. Protocol reverse-engineered from
the Python `trcc` source (`bulk_usblcdnew` implementation).

- **Handshake:** 64-byte write, 1024-byte read. PM=resp[24] → device type.
- **Frame:** 64-byte header + JPEG payload in 16 KiB chunks + optional ZLP.
- **Header:** magic(4) + cmd(4) + width(4) + height(4) + zeros + mode=2(4) + len(4)

## Version

See [VERSION](VERSION) and [CHANGELOG](CHANGELOG.md).
