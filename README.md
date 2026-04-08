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
1. rsync source to `agrabah:~/trcc/`
2. Build the binary on agrabah
3. Stop `trcc-aio.service`
4. Bake `/usr/share/video/aio.mp4` → `/usr/share/video/aio.mjpeg` at 1600×720, 15fps
5. Install binary to `/usr/local/bin/aio-lcd`
6. Update and restart `trcc-aio.service`

## Usage

```sh
aio-lcd [--fps N] <video.mjpeg>
aio-lcd --probe          # handshake only: print WxH and exit
```

Default: 15 fps.

## Protocol

USB bulk transfers to VID:PID 87AD:70DB. Protocol reverse-engineered from
the Python `trcc` source (`bulk_usblcdnew` implementation).

- **Handshake:** 64-byte write, 1024-byte read. PM=resp[24] → device type.
- **Frame:** 64-byte header + JPEG payload in 16 KiB chunks + optional ZLP.
- **Header:** magic(4) + cmd(4) + width(4) + height(4) + zeros + mode=2(4) + len(4)

## Version

See [VERSION](VERSION) and [CHANGELOG](CHANGELOG.md).
