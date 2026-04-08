# Changelog

All notable changes to aio-lcd are documented here.

## [0.1.3] - 2026-04-08

### Docs
- README: added manual ffmpeg conversion command to "Why MJPEG?" section

## [0.1.2] - 2026-04-08

### Changed
- `deploy.sh`: hardcoded `agrabah` hostname and username replaced with
  `REMOTE` and `REMOTE_USER` variables at the top of the script
- `deploy.sh`: `REMOTE_DIR` now derived from `REMOTE_USER` automatically
- `deploy.sh`: service renamed `trcc-aio.service` → `aio-lcd.service`
- README: updated deploy section with configurable variable instructions

## [0.1.1] - 2026-04-08

### Fixed
- `deploy.sh`: `REMOTE_DIR=~/trcc` was expanding `~` to the local Mac home path;
  changed to absolute `/home/agrabah/trcc`
- `deploy.sh`: sudo steps require an interactive terminal — restructured so
  non-sudo steps (build, MJPEG bake to `/tmp`) run automatically, and a
  `sudo-install.sh` is generated on agrabah for the user to run manually

### Changed
- MJPEG is now baked to `/tmp/aio.mjpeg` first (no sudo needed), then moved
  to `/usr/share/video/aio.mjpeg` by `sudo-install.sh`

### Docs
- README: added "Why MJPEG?" section explaining the pre-bake approach and CPU savings
- README: updated deploy steps to reflect the `sudo-install.sh` workflow
- README: added one-time sudoers setup snippet for passwordless future deploys

## [0.1.0] - 2026-04-08

### Added
- Initial C implementation of USB bulk LCD video loop
- Protocol reverse-engineered from Python `trcc` (`bulk_usblcdnew`)
- Handshake: 64-byte write + 1024-byte read to initialize device
- Frame send: 64-byte header + JPEG payload in 16 KiB chunks with ZLP support
- MJPEG file reader: scans FF D8 / FF D9 JPEG markers, loops on EOF
- `--fps N` flag (default: 15)
- `--probe` mode: handshake only, print `WxH` and exit
- Autosuspend disable via sysfs to prevent USB resets
- USB reconnect-and-retry on send failure
- Signal handling (SIGINT/SIGTERM) for clean shutdown
- `Makefile` with `build` and `install` targets
- `deploy.sh`: rsync → build → bake MJPEG → install → restart service
- `README.md`, `CHANGELOG.md`, `VERSION`
