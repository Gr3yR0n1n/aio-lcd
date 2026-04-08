/*
 * aio-lcd — USB bulk video loop for ChiZhu Tech GrandVision 360 AIO (87AD:70DB)
 *
 * Protocol reverse-engineered from Python trcc (bulk_usblcdnew implementation).
 * Loops a pre-baked MJPEG file on the AIO cooler LCD at a fixed framerate.
 *
 * Usage: aio-lcd [--fps N] <video.mjpeg>
 *        aio-lcd --probe          # handshake only: print WxH and exit
 *
 * Build: gcc -O2 -Wall -o aio-lcd aio-lcd.c -lusb-1.0
 * Deps:  libusb-1.0 only (no FFmpeg at runtime)
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <unistd.h>
#include <signal.h>
#include <time.h>
#include <errno.h>
#include <libusb-1.0/libusb.h>

/* ── Device constants ───────────────────────────────────────────── */

#define VID                  0x87AD
#define PID                  0x70DB
#define HANDSHAKE_TIMEOUT_MS 1000
#define WRITE_TIMEOUT_MS     5000
#define CHUNK_SIZE           (16 * 1024)
#define HEADER_SIZE          64
#define HANDSHAKE_READ_SIZE  1024
#define DEFAULT_FPS          15

/*
 * 64-byte handshake payload from USBLCDNew.exe ThreadSendDeviceData.
 * Magic at [0..3], flag byte at [56].
 */
static const uint8_t HANDSHAKE_PAYLOAD[HEADER_SIZE] = {
    0x12, 0x34, 0x56, 0x78, 0, 0, 0, 0, 0, 0,
       0,    0,    0,    0, 0, 0, 0, 0, 0, 0,
       0,    0,    0,    0, 0, 0, 0, 0, 0, 0,
       0,    0,    0,    0, 0, 0, 0, 0, 0, 0,
       0,    0,    0,    0, 0, 0, 0, 0, 0, 0,
       0,    0,    0,    0, 0, 0, 1, 0, 0, 0,
       0,    0,    0,    0,
};

/* ── Types ──────────────────────────────────────────────────────── */

typedef struct {
    libusb_device_handle *handle;
    uint8_t  ep_out;
    uint8_t  ep_in;
    int      iface;
    uint32_t width;
    uint32_t height;
    int      use_jpeg;   /* 1 = JPEG cmd=2 (default), 0 = RGB565 cmd=3 (PM=32) */
    int      pm;
    int      sub;
} Device;

/* ── Signal handling ────────────────────────────────────────────── */

static volatile int g_running = 1;

static void on_signal(int sig)
{
    (void)sig;
    g_running = 0;
}

/* ── Little-endian u32 write ────────────────────────────────────── */

static void put_le32(uint8_t *buf, uint32_t v)
{
    buf[0] = (uint8_t)(v);
    buf[1] = (uint8_t)(v >> 8);
    buf[2] = (uint8_t)(v >> 16);
    buf[3] = (uint8_t)(v >> 24);
}

/* ── PM → (width, height) lookup ───────────────────────────────── */
/*
 * Derived from trcc/core/models.py: pm_to_fbl() + fbl_to_resolution().
 * Only the PM values used by bulk devices (87AD:70DB) are included.
 * Default (unknown PM): 480×480.
 */
static void pm_to_resolution(int pm, int sub, uint32_t *w, uint32_t *h)
{
    /* PM=32 → FBL=100 → 320×320 (RGB565 mode) */
    if (pm == 32) { *w = 320; *h = 320; return; }

    /* (PM=1, SUB=48) → FBL=114 → 1600×720 */
    if (pm == 1 && sub == 48) { *w = 1600; *h = 720; return; }
    /* (PM=1, SUB=49) → FBL=192 → 1920×462 */
    if (pm == 1 && sub == 49) { *w = 1920; *h = 462; return; }

    switch (pm) {
        /* FBL=50  → 320×240 */  case  5: *w = 320;  *h = 240;  return;
        /* FBL=64  → 640×480 */  case  7: *w = 640;  *h = 480;  return;
        /* FBL=224 → 854×480 */  case  9: *w = 854;  *h = 480;  return;
        /* FBL=224 → 960×540 */  case 10: *w = 960;  *h = 540;  return;
        /* FBL=224 → 854×480 */  case 11: *w = 854;  *h = 480;  return;
        /* FBL=224 → 800×480 */  case 12: *w = 800;  *h = 480;  return;
        /* FBL=224 → 960×320 */  case 13: *w = 960;  *h = 320;  return;
        /* FBL=64  → 640×480 */  case 14: *w = 640;  *h = 480;  return;
        /* FBL=224 → 640×172 */  case 15: *w = 640;  *h = 172;  return;
        /* FBL=224 → 960×540 */  case 16: *w = 960;  *h = 540;  return;
        /* FBL=224 → 960×320 */  case 17: *w = 960;  *h = 320;  return;
        /* FBL=50  → 320×240 */  case 50: *w = 320;  *h = 240;  return;
        /* FBL=114 → 1600×720 */ case 63: *w = 1600; *h = 720;  return;
        /* FBL=114 → 1600×720 */ case 64: *w = 1600; *h = 720;  return;
        /* FBL=192 → 1920×462 */ case 65: *w = 1920; *h = 462;  return;
        /* FBL=192 → 1920×462 */ case 66: *w = 1920; *h = 462;  return;
        /* FBL=192 → 1280×480 */ case 68: *w = 1280; *h = 480;  return;
        /* FBL=192 → 1920×440 */ case 69: *w = 1920; *h = 440;  return;
        /* FBL=72  → 480×480  */ default: *w = 480;  *h = 480;  return;
    }
}

/* ── USB helpers ────────────────────────────────────────────────── */

static void disable_autosuspend(libusb_device_handle *h)
{
    libusb_device *dev = libusb_get_device(h);
    uint8_t bus  = libusb_get_bus_number(dev);
    uint8_t addr = libusb_get_device_address(dev);

    char path[256];
    snprintf(path, sizeof(path),
             "/sys/bus/usb/devices/%d-%d/power/autosuspend", bus, addr);
    FILE *f = fopen(path, "w");
    if (f) { fputs("-1", f); fclose(f); }
    /* failure is non-fatal — autosuspend may reset device after ~30s */
}

static int find_vendor_iface(libusb_device_handle *h)
{
    libusb_device *dev = libusb_get_device(h);
    struct libusb_config_descriptor *cfg;
    if (libusb_get_active_config_descriptor(dev, &cfg) != 0) return 0;

    int found = 0;
    for (int i = 0; i < cfg->bNumInterfaces; i++) {
        if (cfg->interface[i].altsetting[0].bInterfaceClass == 0xFF) {
            found = i;
            break;
        }
    }
    libusb_free_config_descriptor(cfg);
    return found;
}

static int find_bulk_eps(libusb_device_handle *h, int iface,
                          uint8_t *ep_out, uint8_t *ep_in)
{
    libusb_device *dev = libusb_get_device(h);
    struct libusb_config_descriptor *cfg;
    if (libusb_get_active_config_descriptor(dev, &cfg) != 0) return -1;

    const struct libusb_interface_descriptor *intf =
        &cfg->interface[iface].altsetting[0];

    *ep_out = 0;
    *ep_in  = 0;

    for (int i = 0; i < intf->bNumEndpoints; i++) {
        const struct libusb_endpoint_descriptor *ep = &intf->endpoint[i];
        int type = ep->bmAttributes & LIBUSB_TRANSFER_TYPE_MASK;
        int dir  = ep->bEndpointAddress & LIBUSB_ENDPOINT_DIR_MASK;
        if (type != LIBUSB_TRANSFER_TYPE_BULK) continue;
        if (dir == LIBUSB_ENDPOINT_OUT && !*ep_out) *ep_out = ep->bEndpointAddress;
        if (dir == LIBUSB_ENDPOINT_IN  && !*ep_in)  *ep_in  = ep->bEndpointAddress;
    }

    libusb_free_config_descriptor(cfg);
    return (*ep_out && *ep_in) ? 0 : -1;
}

static int device_open(Device *d)
{
    libusb_device_handle *h = libusb_open_device_with_vid_pid(NULL, VID, PID);
    if (!h) {
        fprintf(stderr, "aio-lcd: device %04x:%04x not found\n", VID, PID);
        return -1;
    }

    for (int i = 0; i < 4; i++) {
        if (libusb_kernel_driver_active(h, i) == 1)
            libusb_detach_kernel_driver(h, i);
    }

    int iface = find_vendor_iface(h);
    int r = libusb_claim_interface(h, iface);
    if (r != 0) {
        fprintf(stderr, "aio-lcd: cannot claim interface %d: %s\n",
                iface, libusb_error_name(r));
        libusb_close(h);
        return -1;
    }

    uint8_t ep_out = 0, ep_in = 0;
    if (find_bulk_eps(h, iface, &ep_out, &ep_in) != 0) {
        fprintf(stderr, "aio-lcd: cannot find bulk endpoints\n");
        libusb_release_interface(h, iface);
        libusb_close(h);
        return -1;
    }

    d->handle = h;
    d->ep_out = ep_out;
    d->ep_in  = ep_in;
    d->iface  = iface;
    disable_autosuspend(h);
    return 0;
}

static void device_close(Device *d)
{
    if (d->handle) {
        libusb_release_interface(d->handle, d->iface);
        libusb_close(d->handle);
        d->handle = NULL;
    }
}

/* ── Handshake ──────────────────────────────────────────────────── */

static int device_handshake(Device *d)
{
    int transferred = 0;

    int r = libusb_bulk_transfer(d->handle, d->ep_out,
                                  (uint8_t *)HANDSHAKE_PAYLOAD, HEADER_SIZE,
                                  &transferred, HANDSHAKE_TIMEOUT_MS);
    if (r != 0) {
        fprintf(stderr, "aio-lcd: handshake write failed: %s\n",
                libusb_error_name(r));
        return -1;
    }

    uint8_t resp[HANDSHAKE_READ_SIZE];
    r = libusb_bulk_transfer(d->handle, d->ep_in,
                              resp, HANDSHAKE_READ_SIZE,
                              &transferred, HANDSHAKE_TIMEOUT_MS);
    if (r != 0 && r != LIBUSB_ERROR_TIMEOUT) {
        fprintf(stderr, "aio-lcd: handshake read failed: %s\n",
                libusb_error_name(r));
        return -1;
    }

    if (transferred < 41 || resp[24] == 0) {
        fprintf(stderr, "aio-lcd: handshake failed (resp[24]=%d)\n",
                transferred > 24 ? resp[24] : -1);
        return -1;
    }

    d->pm       = resp[24];
    d->sub      = resp[36];
    d->use_jpeg = (d->pm != 32);

    pm_to_resolution(d->pm, d->sub, &d->width, &d->height);

    fprintf(stderr, "aio-lcd: handshake OK — PM=%d SUB=%d %ux%u %s\n",
            d->pm, d->sub, d->width, d->height,
            d->use_jpeg ? "JPEG" : "RGB565");
    return 0;
}

/* ── Frame send ─────────────────────────────────────────────────── */

static int device_send_frame(Device *d, const uint8_t *jpeg, size_t jpeg_len)
{
    uint8_t header[HEADER_SIZE];
    memset(header, 0, HEADER_SIZE);
    memcpy(header, HANDSHAKE_PAYLOAD, 4);           /* magic 12 34 56 78 */
    put_le32(header +  4, d->use_jpeg ? 2 : 3);    /* cmd */
    put_le32(header +  8, d->width);               /* width */
    put_le32(header + 12, d->height);              /* height */
    put_le32(header + 56, 2);                      /* mode */
    put_le32(header + 60, (uint32_t)jpeg_len);     /* payload length */

    /* total bytes on wire = header + payload */
    size_t total = HEADER_SIZE + jpeg_len;

    /* Build contiguous buffer: header then payload */
    /* We send the header first, then payload in chunks */
    int transferred = 0;

    /* Send header */
    int r = libusb_bulk_transfer(d->handle, d->ep_out,
                                  header, HEADER_SIZE,
                                  &transferred, WRITE_TIMEOUT_MS);
    if (r != 0) return r;

    /* Send payload in 16 KiB chunks */
    size_t offset = 0;
    while (offset < jpeg_len) {
        size_t chunk = jpeg_len - offset;
        if (chunk > CHUNK_SIZE) chunk = CHUNK_SIZE;
        r = libusb_bulk_transfer(d->handle, d->ep_out,
                                  (uint8_t *)jpeg + offset, (int)chunk,
                                  &transferred, WRITE_TIMEOUT_MS);
        if (r != 0) return r;
        offset += chunk;
    }

    /* ZLP when total wire bytes are 512-aligned */
    if (total % 512 == 0) {
        uint8_t zlp = 0;
        libusb_bulk_transfer(d->handle, d->ep_out, &zlp, 0,
                              &transferred, WRITE_TIMEOUT_MS);
    }

    return 0;
}

/* ── JPEG frame dimensions (from SOF0/SOF2 marker) ─────────────── */

static int jpeg_dimensions(const uint8_t *data, size_t len,
                            uint32_t *w, uint32_t *h)
{
    for (size_t i = 0; i + 9 < len; i++) {
        if (data[i] != 0xFF) continue;
        uint8_t marker = data[i + 1];
        /* SOF0=C0, SOF1=C1, SOF2=C2 contain image dimensions */
        if (marker == 0xC0 || marker == 0xC1 || marker == 0xC2) {
            *h = ((uint32_t)data[i + 5] << 8) | data[i + 6];
            *w = ((uint32_t)data[i + 7] << 8) | data[i + 8];
            return 0;
        }
        /* Skip other markers */
        if (marker == 0xD8 || marker == 0xD9) { i++; continue; }
        if (i + 3 < len) {
            uint16_t seg_len = ((uint16_t)data[i + 2] << 8) | data[i + 3];
            i += seg_len + 1;
        }
    }
    return -1;
}

/* ── MJPEG reader ───────────────────────────────────────────────── */

/*
 * MJPEG = concatenated JPEG files. Each starts FF D8, ends FF D9.
 * We scan the file for SOI/EOI markers and return one frame at a time.
 */
typedef struct {
    FILE   *fp;
    uint8_t *buf;
    size_t   buf_cap;
    size_t   frame_len;
} MJPEGReader;

static int mjpeg_open(MJPEGReader *r, const char *path)
{
    r->fp = fopen(path, "rb");
    if (!r->fp) { perror(path); return -1; }
    r->buf_cap  = 2 * 1024 * 1024;  /* 2 MiB initial */
    r->buf      = malloc(r->buf_cap);
    r->frame_len = 0;
    if (!r->buf) { fclose(r->fp); return -1; }
    return 0;
}

static void mjpeg_close(MJPEGReader *r)
{
    if (r->fp)  { fclose(r->fp);  r->fp  = NULL; }
    if (r->buf) { free(r->buf);   r->buf = NULL; }
}

/* Read next JPEG frame into r->buf, return 1 on success, 0 on EOF, -1 on error */
static int mjpeg_next_frame(MJPEGReader *r)
{
    /* Scan for SOI: FF D8 */
    int c, prev = 0;
    for (;;) {
        c = fgetc(r->fp);
        if (c == EOF) return 0;
        if (prev == 0xFF && c == 0xD8) break;
        prev = c;
    }

    /* Write SOI into buffer */
    r->buf[0] = 0xFF;
    r->buf[1] = 0xD8;
    size_t len = 2;

    /* Read until EOI: FF D9 */
    prev = 0;
    for (;;) {
        c = fgetc(r->fp);
        if (c == EOF) return -1;  /* truncated frame */

        /* Grow buffer if needed */
        if (len >= r->buf_cap) {
            size_t new_cap = r->buf_cap * 2;
            uint8_t *new_buf = realloc(r->buf, new_cap);
            if (!new_buf) return -1;
            r->buf     = new_buf;
            r->buf_cap = new_cap;
        }

        r->buf[len++] = (uint8_t)c;

        if (prev == 0xFF && c == 0xD9) break;  /* EOI */
        prev = c;
    }

    r->frame_len = len;
    return 1;
}

/* ── nanosleep helper ───────────────────────────────────────────── */

static void sleep_ms(long ms)
{
    struct timespec ts = { ms / 1000, (ms % 1000) * 1000000L };
    nanosleep(&ts, NULL);
}

/* ── Main ───────────────────────────────────────────────────────── */

int main(int argc, char *argv[])
{
    int   fps        = DEFAULT_FPS;
    int   probe_only = 0;
    const char *mjpeg_path = NULL;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--probe") == 0) {
            probe_only = 1;
        } else if (strcmp(argv[i], "--fps") == 0 && i + 1 < argc) {
            fps = atoi(argv[++i]);
            if (fps <= 0) fps = DEFAULT_FPS;
        } else {
            mjpeg_path = argv[i];
        }
    }

    if (!probe_only && !mjpeg_path) {
        fprintf(stderr, "Usage: aio-lcd [--fps N] <video.mjpeg>\n"
                        "       aio-lcd --probe\n");
        return 1;
    }

    signal(SIGINT,  on_signal);
    signal(SIGTERM, on_signal);

    if (libusb_init(NULL) != 0) {
        fprintf(stderr, "aio-lcd: libusb_init failed\n");
        return 1;
    }

    Device dev = {0};

    if (device_open(&dev) != 0) {
        libusb_exit(NULL);
        return 1;
    }

    if (device_handshake(&dev) != 0) {
        device_close(&dev);
        libusb_exit(NULL);
        return 1;
    }

    if (probe_only) {
        printf("%ux%u\n", dev.width, dev.height);
        device_close(&dev);
        libusb_exit(NULL);
        return 0;
    }

    MJPEGReader mjpeg = {0};
    if (mjpeg_open(&mjpeg, mjpeg_path) != 0) {
        device_close(&dev);
        libusb_exit(NULL);
        return 1;
    }

    /* Parse resolution from first JPEG frame — must match device */
    {
        int ret = mjpeg_next_frame(&mjpeg);
        if (ret <= 0) {
            fprintf(stderr, "aio-lcd: cannot read first frame from %s\n", mjpeg_path);
            mjpeg_close(&mjpeg);
            device_close(&dev);
            libusb_exit(NULL);
            return 1;
        }
        uint32_t fw = 0, fh = 0;
        if (jpeg_dimensions(mjpeg.buf, mjpeg.frame_len, &fw, &fh) == 0) {
            fprintf(stderr, "aio-lcd: MJPEG frame size %ux%u, device %ux%u\n",
                    fw, fh, dev.width, dev.height);
            if (fw != dev.width || fh != dev.height) {
                fprintf(stderr, "aio-lcd: WARNING — size mismatch, "
                        "re-bake MJPEG with deploy.sh\n");
                /* Use JPEG dimensions as authoritative — device header must match */
                dev.width  = fw;
                dev.height = fh;
            }
        }
        /* Send first frame already read */
        int r = device_send_frame(&dev, mjpeg.buf, mjpeg.frame_len);
        if (r != 0)
            fprintf(stderr, "aio-lcd: send error: %s\n", libusb_error_name(r));
    }

    long frame_ms = 1000 / fps;
    fprintf(stderr, "aio-lcd: playing %s at %d fps (%ld ms/frame)\n",
            mjpeg_path, fps, frame_ms);

    while (g_running) {
        struct timespec t0, t1;
        clock_gettime(CLOCK_MONOTONIC, &t0);

        int ret = mjpeg_next_frame(&mjpeg);
        if (ret == 0) {
            /* EOF — rewind and loop */
            rewind(mjpeg.fp);
            ret = mjpeg_next_frame(&mjpeg);
        }
        if (ret <= 0) {
            fprintf(stderr, "aio-lcd: MJPEG read error, retrying\n");
            sleep_ms(100);
            continue;
        }

        int r = device_send_frame(&dev, mjpeg.buf, mjpeg.frame_len);
        if (r != 0) {
            fprintf(stderr, "aio-lcd: send failed (%s), reconnecting\n",
                    libusb_error_name(r));
            device_close(&dev);
            sleep_ms(500);
            if (device_open(&dev) == 0)
                device_handshake(&dev);
            continue;
        }

        /* Sleep remaining frame budget */
        clock_gettime(CLOCK_MONOTONIC, &t1);
        long elapsed_ms = (t1.tv_sec  - t0.tv_sec)  * 1000
                        + (t1.tv_nsec - t0.tv_nsec) / 1000000;
        long remaining = frame_ms - elapsed_ms;
        if (remaining > 0) sleep_ms(remaining);
    }

    fprintf(stderr, "aio-lcd: shutting down\n");
    mjpeg_close(&mjpeg);
    device_close(&dev);
    libusb_exit(NULL);
    return 0;
}
