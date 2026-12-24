/*
 * RTL-SDR Vita - Gate 0 USB host probe.
 *
 * This is a diagnostic build, not the final renderer. It deliberately uses one
 * direct display framebuffer and logs to ux0:data/rtlsdr-vita/gate0.log so the
 * USB-host question can be answered before spending time on the GXM spectrum
 * UI. It never writes to the dongle or to EEPROM.
 */

#include <psp2/display.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/modulemgr.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/power.h>
#include <psp2/types.h>
#include <psp2/usbd.h>
#include <psp2/usbserv.h>
#include <taihen.h>

#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "font8x8_basic.h"

#define LOG_DIR "ux0:data/rtlsdr-vita"
#define LOG_PATH LOG_DIR "/gate0.log"
#define KLOG_PATH LOG_DIR "/gate0-kernel.log"

#define SCREEN_W 960
#define SCREEN_H 544
#define SCREEN_PIXELS (SCREEN_W * SCREEN_H)
#define SCREEN_ALLOC_BYTES 0x200000u /* whole 256 KiB CDRAM units */
#define MAX_LINES 256
#define LINE_CHARS 220
#define VISIBLE_LINES 42
#define TEXT_SCALE 2
#define SMALL_SCALE 1

static SceUID g_fb_uid = -1;
static uint32_t *g_fb = NULL;
static FILE *g_log_file = NULL;
static char g_lines[MAX_LINES][LINE_CHARS];
static int g_line_first = 0;
static int g_line_count = 0;
static int g_dirty = 1;
static char g_state[LINE_CHARS] = "BOOT";
static char g_usb_state[LINE_CHARS] = "USB: NOT STARTED";
static int g_kernel_mode = 0;
static int g_klog_lines_seen = 0;
static long g_klog_bytes_seen = 0;

static uint32_t abgr(uint8_t r, uint8_t g, uint8_t b)
{
    return 0xFF000000u | ((uint32_t)b << 16) | ((uint32_t)g << 8) | r;
}

static void append_log_file(const char *line)
{
    if (!g_log_file)
        return;
    fputs(line, g_log_file);
    fputc('\n', g_log_file);
    fflush(g_log_file);
}

static void history_append(const char *line)
{
    if (g_line_count < MAX_LINES) {
        snprintf(g_lines[(g_line_first + g_line_count) % MAX_LINES],
                 LINE_CHARS, "%s", line);
        g_line_count++;
    } else {
        snprintf(g_lines[g_line_first], LINE_CHARS, "%s", line);
        g_line_first = (g_line_first + 1) % MAX_LINES;
    }
    g_dirty = 1;
}

static void log_add(const char *category, const char *fmt, ...)
{
    char body[LINE_CHARS];
    char line[LINE_CHARS];
    va_list ap;

    va_start(ap, fmt);
    vsnprintf(body, sizeof(body), fmt, ap);
    va_end(ap);
    snprintf(line, sizeof(line), "%s %s", category, body);
    history_append(line);
    append_log_file(line);
}

static void log_import_line(const char *line)
{
    history_append(line);
    append_log_file(line);
}

static void draw_glyph(int x, int y, unsigned char ch, int scale, uint32_t color)
{
    const unsigned char *rows;
    int row, col;

    if (!g_fb || x < 0 || y < 0)
        return;
    if (ch >= 128)
        ch = '?';
    rows = (const unsigned char *)font8x8_basic[ch];
    for (row = 0; row < 8; row++) {
        for (col = 0; col < 8; col++) {
            if (!(rows[row] & (1u << col)))
                continue;
            for (int sy = 0; sy < scale; sy++) {
                for (int sx = 0; sx < scale; sx++) {
                    int px = x + col * scale + sx;
                    int py = y + row * scale + sy;
                    if (px >= 0 && px < SCREEN_W && py >= 0 && py < SCREEN_H)
                        g_fb[py * SCREEN_W + px] = color;
                }
            }
        }
    }
}

static void draw_text(int x, int y, const char *text, int scale, uint32_t color,
                      int max_chars)
{
    int i = 0;
    for (; *text && i < max_chars; text++, i++)
        draw_glyph(x + i * 8 * scale, y, (unsigned char)*text, scale, color);
}

static void screen_init(void)
{
    SceDisplayFrameBuf fb;
    void *base = NULL;
    int rc;

    g_fb_uid = sceKernelAllocMemBlock("rtlsdr_gate0_fb",
                                     SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW,
                                     SCREEN_ALLOC_BYTES, NULL);
    if (g_fb_uid < 0) {
        log_add("[RAM-bound]", "bound=none not-bound=display; framebuffer alloc rc=0x%08X",
                (unsigned)g_fb_uid);
        return;
    }
    rc = sceKernelGetMemBlockBase(g_fb_uid, &base);
    if (rc < 0 || !base) {
        log_add("[RAM-bound]", "bound=none not-bound=display; framebuffer base rc=0x%08X",
                (unsigned)rc);
        return;
    }

    g_fb = (uint32_t *)base;
    memset(g_fb, 0, SCREEN_PIXELS * sizeof(uint32_t));
    memset(&fb, 0, sizeof(fb));
    fb.size = sizeof(fb);
    fb.base = g_fb;
    fb.pitch = SCREEN_W;
    fb.pixelformat = SCE_DISPLAY_PIXELFORMAT_A8B8G8R8;
    fb.width = SCREEN_W;
    fb.height = SCREEN_H;
    rc = sceDisplaySetFrameBuf(&fb, SCE_DISPLAY_SETBUF_NEXTFRAME);
    if (rc < 0) {
        log_add("[GPU-bound]", "bound=none not-bound=display submit; setFrameBuf rc=0x%08X",
                (unsigned)rc);
        g_fb = NULL;
        return;
    }
    log_add("[RAM-bound]", "bound=CPU direct framebuffer not-bound=GXM/GPU; fb=2.00MiB alloc cap=112MiB");
}

static void screen_redraw(void)
{
    const uint32_t bg = abgr(7, 12, 21);
    const uint32_t fg = abgr(222, 234, 244);
    const uint32_t dim = abgr(130, 160, 185);
    const uint32_t accent = abgr(110, 235, 190);
    const uint32_t warn = abgr(255, 192, 110);
    int start, count, i, y;

    if (!g_fb)
        return;
    for (i = 0; i < SCREEN_PIXELS; i++)
        g_fb[i] = bg;

    draw_text(16, 12, "RTL-SDR VITA / GATE 0 USB HOST PROBE", TEXT_SCALE, accent, 38);
    draw_text(16, 40, g_state, SMALL_SCALE, fg, 112);
    draw_text(16, 52, g_usb_state, SMALL_SCALE, warn, 112);

    start = g_line_first;
    count = g_line_count;
    if (count > VISIBLE_LINES) {
        start = (start + (count - VISIBLE_LINES)) % MAX_LINES;
        count = VISIBLE_LINES;
    }
    y = 72;
    for (i = 0; i < count; i++) {
        const char *line = g_lines[(start + i) % MAX_LINES];
        uint32_t color = fg;
        if (strncmp(line, "[bandwidth-bound]", 17) == 0)
            color = abgr(139, 206, 255);
        else if (strncmp(line, "[RAM-bound]", 11) == 0)
            color = warn;
        draw_text(12, y, line, SMALL_SCALE, color, 117);
        y += 10;
    }
    draw_text(12, 526, "DIAGNOSTIC ONLY - GXM SPECTRUM UI FOLLOWS AFTER USB GATE", SMALL_SCALE, dim, 112);
    g_dirty = 0;
}

static const char *model_name(int model)
{
    switch (model) {
    case 0x10000: return "PSVITA";
    case 0x20000: return "PSVITA-TV";
    default: return "UNKNOWN";
    }
}

static void log_clocks(const char *when)
{
    log_add("[CPU-bound]",
            "bound=%s requested=500/222 bus=166 not-bound=not-under-load; "
            "arm=%d gpu=%d bus=%d xbar=%d",
            when, scePowerGetArmClockFrequency(), scePowerGetGpuClockFrequency(),
            scePowerGetBusClockFrequency(), scePowerGetGpuXbarClockFrequency());
}

static void apply_clocks(void)
{
    int ra, rb, rg;
    int arm, gpu;

    log_clocks("before");
    ra = scePowerSetArmClockFrequency(500);
    rb = scePowerSetBusClockFrequency(166);
    rg = scePowerSetGpuClockFrequency(222);
    arm = scePowerGetArmClockFrequency();
    gpu = scePowerGetGpuClockFrequency();
    log_add("[CPU-bound]",
            "bound=clock request only not-bound=not-under-load; "
            "setArm=0x%08X setBus=0x%08X setGpu=0x%08X",
            (unsigned)ra, (unsigned)rb, (unsigned)rg);
    log_clocks("after");
    if (arm >= 500 && gpu >= 222) {
        snprintf(g_state, sizeof(g_state), "CLOCKS %d MHz CPU / %d MHz GPU", arm, gpu);
    } else {
        snprintf(g_state, sizeof(g_state),
                 "CLOCK REQUEST NOT APPLIED: %d CPU / %d GPU (wanted 500/222)", arm, gpu);
    }
    g_dirty = 1;
}

static uint16_t le16(const unsigned char *p)
{
    return (uint16_t)(p[0] | ((uint16_t)p[1] << 8));
}

static int is_rtl2832(uint16_t vid, uint16_t pid)
{
    return vid == 0x0BDA && (pid == 0x2832 || pid == 0x2838);
}

static void inspect_descriptors(SceUID usb_uid, SceUID device_id,
                                const unsigned char *buf, int size)
{
    uint16_t vid = 0, pid = 0, bcd_usb = 0;
    unsigned int speed = 0xFFFFFFFFu;
    int speed_rc, off;
    int ep_count = 0;
    int saw_config = 0;

    if (size >= 18 && buf[0] >= 18 && buf[1] == USB_DESCRIPTOR_DEVICE) {
        bcd_usb = le16(buf + 2);
        vid = le16(buf + 8);
        pid = le16(buf + 10);
        log_add("[bandwidth-bound]",
                "bound=descriptor only not-bound=bulk stream; dev=%08X vid=%04X pid=%04X usb=%04X",
                (unsigned)device_id, vid, pid, bcd_usb);
        log_add("[bandwidth-bound]",
                "bound=enumeration not-bound=test-mode data; class=%02X ep0=%u configs=%u bytes=%d",
                buf[4], buf[7], buf[17], size);
        if (!is_rtl2832(vid, pid)) {
            log_add("[bandwidth-bound]",
                    "bound=none not-bound=RTL2832U; this VID/PID is not a supported RTL-SDR target");
        }
    }

    speed_rc = sceUsbdGetDeviceSpeed(usb_uid, device_id, &speed);
    if (speed_rc < 0) {
        log_add("[bandwidth-bound]",
                "bound=unknown not-bound=High-Speed check; getSpeed rc=0x%08X", (unsigned)speed_rc);
    } else {
        log_add("[bandwidth-bound]",
                "bound=%s not-bound=bulk stream; speed=%u (%s) required=2 (HS)",
                speed == SCE_USBD_DEVICE_SPEED_HS ? "HS link" : "link only",
                speed,
                speed == SCE_USBD_DEVICE_SPEED_HS ? "HIGH-SPEED" : "NOT-HS");
    }

    for (off = 0; off + 1 < size;) {
        unsigned int len = buf[off];
        unsigned int type = buf[off + 1];
        if (len < 2 || off + (int)len > size) {
            log_add("[bandwidth-bound]",
                    "bound=descriptor parse not-bound=stream; malformed at offset=%d len=%u", off, len);
            break;
        }
        if (type == USB_DESCRIPTOR_CONFIGURATION && len >= 9) {
            saw_config = 1;
            log_add("[bandwidth-bound]",
                    "bound=descriptor only not-bound=stream; config total=%u interfaces=%u value=%u",
                    le16(buf + off + 2), buf[off + 4], buf[off + 5]);
        } else if (type == USB_DESCRIPTOR_INTERFACE && len >= 9) {
            log_add("[bandwidth-bound]",
                    "bound=descriptor only not-bound=stream; interface=%u alt=%u eps=%u class=%02X",
                    buf[off + 2], buf[off + 3], buf[off + 4], buf[off + 5]);
        } else if (type == USB_DESCRIPTOR_ENDPOINT && len >= 7) {
            ep_count++;
            log_add("[bandwidth-bound]",
                    "bound=descriptor only not-bound=stream; endpoint=%02X type=%02X maxpacket=%u interval=%u",
                    buf[off + 2], buf[off + 3] & 3u, le16(buf + off + 4), buf[off + 6]);
        }
        off += (int)len;
    }
    if (!saw_config)
        log_add("[bandwidth-bound]",
                "bound=none not-bound=stream; config descriptor absent (endpoints=%d)", ep_count);
}

typedef struct {
    SceUsbdDeviceInfo dev[8];
    int count;
} DeviceSet;

static int same_device_set(const DeviceSet *a, const DeviceSet *b)
{
    int i;
    if (a->count != b->count)
        return 0;
    for (i = 0; i < a->count; i++) {
        if (a->dev[i].port != b->dev[i].port ||
            a->dev[i].device_num != b->dev[i].device_num)
            return 0;
    }
    return 1;
}

static SceUID g_usb_uid = -1;
static DeviceSet g_last_set;
static DeviceSet g_waiting_zero;
static unsigned int g_poll_count = 0;
static int g_first_poll_logged = 0;

static void kernel_log_tail(void)
{
    FILE *f;
    char line[LINE_CHARS];
    long size;
    int idx = 0;

    f = fopen(KLOG_PATH, "rb");
    if (!f)
        return;
    if (fseek(f, 0, SEEK_END) != 0) {
        fclose(f);
        return;
    }
    size = ftell(f);
    if (size < g_klog_bytes_seen)
        g_klog_lines_seen = 0;
    g_klog_bytes_seen = size;
    rewind(f);
    while (fgets(line, sizeof(line), f)) {
        size_t n;
        if (idx++ < g_klog_lines_seen)
            continue;
        n = strlen(line);
        while (n > 0 && (line[n - 1] == '\n' || line[n - 1] == '\r'))
            line[--n] = '\0';
        if (n == 0)
            continue;
        log_import_line(line);
        if (strstr(line, "attach complete") || strstr(line, "attach failed")) {
            snprintf(g_usb_state, sizeof(g_usb_state),
                     "USB: %s", strstr(line, "attach complete") ?
                     "KERNEL ATTACH COMPLETE - SEE LOG" : "KERNEL ATTACH FAILED - SEE LOG");
        } else if (strstr(line, "kernel helper start")) {
            snprintf(g_usb_state, sizeof(g_usb_state), "USB: KERNEL HELPER RUNNING - WAITING");
        }
    }
    g_klog_lines_seen = idx;
    fclose(f);
}

static void usb_try_init(void)
{
    int acc, rc;
    SceUID uid = -1;
    SceUID helper;

    /* taiHEN performs this load in kernel context, where the app0: alias is
     * not resolved for module loading. Prefer the easily replaced data copy,
     * then fall back to the helper shipped inside the installed VPK. */
    helper = taiLoadStartKernelModule("ux0:data/rtlsdr-vita/gate0_host.skprx", 0, NULL, 0);
    if (helper < 0)
        helper = taiLoadStartKernelModule("ux0:app/RTLV00001/gate0_host.skprx", 0, NULL, 0);
    log_add("[bandwidth-bound]",
            "bound=none not-bound=USB host; kernelHelperLoad rc=0x%08X (0x8002D021=already-loaded)",
            (unsigned)helper);
    if (helper >= 0) {
        g_kernel_mode = 1;
        snprintf(g_usb_state, sizeof(g_usb_state),
                 "USB: KERNEL HOST HELPER LOADED - WAITING FOR DEVICE EVENTS");
        g_dirty = 1;
        return;
    }

    acc = sceUsbServAccessoryActivate();
    log_add("[bandwidth-bound]",
            "bound=none not-bound=USB host; accessoryActivate rc=0x%08X", (unsigned)acc);
    rc = sceUsbdInit(&uid);
    log_add("[bandwidth-bound]",
            "bound=none not-bound=USB host; sceUsbdInit rc=0x%08X uid=0x%08X",
            (unsigned)rc, (unsigned)uid);
    if (rc == 0) {
        g_usb_uid = uid;
        snprintf(g_usb_state, sizeof(g_usb_state),
                 "USB: HOST INIT OK - WAITING FOR DEVICE");
    } else {
        g_usb_uid = -1;
        snprintf(g_usb_state, sizeof(g_usb_state),
                 "USB: HOST INIT FAILED rc=0x%08X - NO STREAM", (unsigned)rc);
    }
    g_dirty = 1;
}

static void usb_poll(void)
{
    SceUsbdDeviceInfo slots[8];
    DeviceSet now;
    int rc, i;
    int was_empty;

    if (g_kernel_mode) {
        kernel_log_tail();
        return;
    }
    if (g_usb_uid < 0)
        return;

    if (!g_first_poll_logged) {
        g_first_poll_logged = 1;
        log_add("[bandwidth-bound]",
                "bound=host initialized not-bound=device data; calling getDeviceList (first poll)");
        snprintf(g_usb_state, sizeof(g_usb_state),
                 "USB: HOST INIT OK - PROBING DEVICE LIST");
        g_dirty = 1;
    }

    memset(slots, 0, sizeof(slots));
    rc = sceUsbdGetDeviceList(g_usb_uid, 8, slots);
    g_poll_count++;
    if (rc < 0) {
        if ((g_poll_count & 15u) == 1u) {
            log_add("[bandwidth-bound]",
                    "bound=none not-bound=USB host; getDeviceList rc=0x%08X", (unsigned)rc);
            snprintf(g_usb_state, sizeof(g_usb_state),
                     "USB: DEVICE LIST ERROR rc=0x%08X", (unsigned)rc);
            g_dirty = 1;
        }
        memset(&g_last_set, 0, sizeof(g_last_set));
        return;
    }

    memset(&now, 0, sizeof(now));
    for (i = 0; i < 8; i++) {
        if (slots[i].port == 0 && slots[i].device_num == 0 && slots[i].unk3 == 0)
            continue;
        now.dev[now.count++] = slots[i];
    }
    if (same_device_set(&now, &g_last_set))
        return;

    was_empty = g_last_set.count == 0;
    g_last_set = now;
    if (now.count == 0) {
        log_add("[bandwidth-bound]",
                "bound=none not-bound=USB stream; device list is empty (host initialized, was_empty=%d)",
                was_empty);
        snprintf(g_usb_state, sizeof(g_usb_state),
                 "USB: HOST INIT OK - NO DEVICE SEEN (check OTG cable/ID/VBUS)");
        g_dirty = 1;
        return;
    }

    for (i = 0; i < now.count; i++) {
        unsigned int port = now.dev[i].port;
        unsigned int num = now.dev[i].device_num;
        SceUID device_id = (SceUID)((port << 16) | num);
        int dsize;
        unsigned char desc[4096];
        SceUID control_pipe;

        log_add("[bandwidth-bound]",
                "bound=enumerated slot only not-bound=bulk stream; slot=%d port=%u dev=%u raw=%08X id=%08X",
                i, port, num, now.dev[i].unk3, (unsigned)device_id);
        dsize = sceUsbdGetDescriptorSize(g_usb_uid, device_id);
        log_add("[bandwidth-bound]",
                "bound=enumerated slot only not-bound=bulk stream; getDescriptorSize=%d",
                dsize);
        if (dsize <= 0 || dsize > (int)sizeof(desc)) {
            snprintf(g_usb_state, sizeof(g_usb_state),
                     "USB: DEVICE %08X - DESCRIPTOR SIZE %d", (unsigned)device_id, dsize);
            g_dirty = 1;
            continue;
        }
        memset(desc, 0, sizeof(desc));
        rc = sceUsbdGetDescriptor(g_usb_uid, device_id, desc, (SceSize)dsize);
        if (rc < 0) {
            log_add("[bandwidth-bound]",
                    "bound=enumerated slot only not-bound=bulk stream; getDescriptor rc=0x%08X",
                    (unsigned)rc);
            continue;
        }
        inspect_descriptors(g_usb_uid, device_id, desc, dsize);

        control_pipe = sceUsbdOpenDefaultPipe(g_usb_uid, device_id);
        if (control_pipe >= 0) {
            log_add("[bandwidth-bound]",
                    "bound=control pipe only not-bound=bulk stream; defaultPipe=0x%08X open=OK",
                    (unsigned)control_pipe);
            sceUsbdClosePipe(g_usb_uid, control_pipe);
        } else {
            log_add("[bandwidth-bound]",
                    "bound=none not-bound=control/bulk; defaultPipe open rc=0x%08X",
                    (unsigned)control_pipe);
        }

        if (dsize >= 12) {
            uint16_t vid = le16(desc + 8);
            uint16_t pid = le16(desc + 10);
            if (is_rtl2832(vid, pid)) {
                snprintf(g_usb_state, sizeof(g_usb_state),
                         "USB: RTL2832U FOUND vid=%04X pid=%04X id=%08X - DESCRIPTOR DONE",
                         vid, pid, (unsigned)device_id);
            } else {
                snprintf(g_usb_state, sizeof(g_usb_state),
                         "USB: UNKNOWN dev=%04X:%04X id=%08X", vid, pid, (unsigned)device_id);
            }
        }
        g_dirty = 1;
    }
}

int main(int argc, char **argv)
{
    SceKernelSystemSwVersion version;
    int model;

    (void)argc;
    (void)argv;
    sceIoMkdir(LOG_DIR, 0777);
    g_log_file = fopen(LOG_PATH, "w");
    log_add("[CPU-bound]",
            "bound=startup only not-bound=stream/render; gate0 diagnostic no RF claim");

    memset(&version, 0, sizeof(version));
    version.size = sizeof(version);
    if (sceKernelGetSystemSwVersion(&version) == 0)
        log_add("[CPU-bound]",
                "bound=boot info only not-bound=stream/render; fw=%s raw=%08X",
                version.versionString, (unsigned)version.version);
    model = sceKernelGetModel();
    log_add("[CPU-bound]",
            "bound=boot info only not-bound=stream/render; model=%s (%08X)",
            model_name(model), (unsigned)model);

    screen_init();
    screen_redraw();
    apply_clocks();

    usb_try_init();
    for (;;) {
        if (g_dirty) {
            screen_redraw();
            if (g_fb)
                sceDisplayWaitVblankStart();
        }
        usb_poll();
        sceKernelDelayThread(250000);
    }
    return 0;
}
