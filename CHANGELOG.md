# Changelog

All notable changes to aio-lcd are documented here.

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
