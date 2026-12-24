/*
 * RTL-SDR Vita Gate 0 - minimal kernel SceUsbd host probe.
 *
 * Loaded on demand by the user-mode Gate 0 app through taiHEN. It only
 * asserts host mode on USB port 2, registers a driver for the two generic
 * RTL2832U USB IDs, logs descriptors and negotiated speed, and restores client
 * mode in module_stop. No raw EHCI registers are touched and no DSP runs here.
 */

#include <psp2kern/io/fcntl.h>
#include <psp2kern/kernel/modulemgr.h>
#include <psp2kern/kernel/sysclib.h>
#include <psp2kern/kernel/threadmgr.h>
#include <psp2kern/kernel/threadmgr/thread.h>
#include <psp2kern/kernel/threadmgr/misc.h>
#include <psp2kern/usbd.h>
#include <psp2kern/usbserv.h>

#include <stdarg.h>
#include <stdint.h>

#define KLOG_PATH "ux0:data/rtlsdr-vita/gate0-kernel.log"
#define RTL_VID 0x0BDA
#define STREAM_RATE_HZ 2048000u
#define TEST_XFER_COUNT 12
#define TEST_XFER_BYTES 16384u
#define TEST_WARMUP_US 1000000u
#define TEST_RUN_US 5000000u

static SceUID g_log_fd = -1;
static int g_started;
static SceUID g_last_device = -1;
static SceUID g_control_pipe = -1;
static SceUID g_bulk_pipe = -1;
static volatile int g_cfg_done;
static volatile int g_cfg_result;
static volatile int g_cfg_count;
static volatile int g_ctrl_done;
static volatile int g_ctrl_result;
static volatile int g_ctrl_count;
static volatile int g_device_ready;
static volatile int g_stream_on;
static volatile int g_inflight;
static volatile uint32_t g_bytes;
static volatile uint32_t g_xfers_ok;
static volatile uint32_t g_xfers_err;
static volatile uint32_t g_mono_steps;
static volatile uint32_t g_bad_steps;
static volatile int g_first_err;
static volatile uint32_t g_bad_samples[8];
static volatile int g_bad_sample_count;
static volatile int g_first_done_seen;
static volatile unsigned char g_first16[16];
static volatile unsigned char g_first_mid[8];
static unsigned char g_xfer_buf[TEST_XFER_COUNT][TEST_XFER_BYTES] __attribute__((aligned(64)));
static unsigned char g_ctrl_buf[64] __attribute__((aligned(64)));
static SceUID g_worker_thread = -1;

static void klog(const char *fmt, ...)
{
    char buffer[512];
    va_list ap;
    int len;

    va_start(ap, fmt);
    len = vsnprintf(buffer, sizeof(buffer), fmt, ap);
    va_end(ap);
    if (len <= 0)
        return;
    if ((unsigned int)len >= sizeof(buffer) - 1)
        len = (int)sizeof(buffer) - 2;
    buffer[len++] = '\n';
    if (g_log_fd >= 0)
        ksceIoWrite(g_log_fd, buffer, (SceSize)len);
}

static int is_rtl2832(const SceUsbdDeviceDescriptor *d)
{
    return d && d->idVendor == RTL_VID &&
           (d->idProduct == 0x2832 || d->idProduct == 0x2838);
}

static void cfg_done_cb(int32_t result, int32_t count, void *arg)
{
    (void)arg;
    g_cfg_result = result;
    g_cfg_count = count;
    g_cfg_done = 1;
}

static void ctrl_done_cb(int32_t result, int32_t count, void *arg)
{
    (void)arg;
    g_ctrl_result = result;
    g_ctrl_count = count;
    g_ctrl_done = 1;
}

static int control_transfer(uint8_t req_type, uint8_t req,
                            uint16_t value, uint16_t index,
                            unsigned char *buffer, uint16_t length)
{
    SceUsbdDeviceRequest r;
    int rc, i, is_in;

    if (length > sizeof(g_ctrl_buf))
        return -5;
    is_in = (req_type & 0x80u) != 0;
    if (!is_in && length > 0 && buffer) {
        for (i = 0; i < length; i++)
            g_ctrl_buf[i] = buffer[i];
    }

    r.bmRequestType = req_type;
    r.bRequest = req;
    r.wValue = value;
    r.wIndex = index;
    r.wLength = length;
    g_ctrl_done = 0;
    g_ctrl_result = -1;
    g_ctrl_count = 0;
    rc = ksceUsbdControlTransfer(g_control_pipe, &r, length ? g_ctrl_buf : 0,
                                 ctrl_done_cb, 0);
    if (rc < 0) {
        static int submit_logs;
        if (submit_logs++ < 4)
            klog("[bandwidth-bound] bound=none not-bound=USB control; submit type=%02X value=%04X index=%04X len=%u rc=0x%08X pipe=0x%08X",
                 req_type, value, index, length, (unsigned)rc, (unsigned)g_control_pipe);
        return rc;
    }
    for (i = 0; i < 1000 && !g_ctrl_done; i++)
        ksceKernelDelayThread(1000);
    if (!g_ctrl_done) {
        klog("[bandwidth-bound] bound=none not-bound=USB control; timeout type=%02X value=%04X index=%04X len=%u",
             req_type, value, index, length);
        return -2;
    }
    if (g_ctrl_result != 0) {
        klog("[bandwidth-bound] bound=none not-bound=USB control; callback type=%02X value=%04X index=%04X len=%u result=0x%08X count=%d",
             req_type, value, index, length, (unsigned)g_ctrl_result, g_ctrl_count);
        return g_ctrl_result < 0 ? g_ctrl_result : -3;
    }
    if (g_ctrl_count != length) {
        klog("[bandwidth-bound] bound=none not-bound=USB control; short type=%02X value=%04X index=%04X want=%u got=%d",
             req_type, value, index, length, g_ctrl_count);
        return -4;
    }
    if (is_in && length > 0 && buffer) {
        for (i = 0; i < length; i++)
            buffer[i] = g_ctrl_buf[i];
    }
    return 0;
}

static int rtl_write_reg(uint8_t block, uint16_t addr, uint16_t value, uint8_t len)
{
    unsigned char data[2];
    data[0] = (len == 1) ? (unsigned char)value : (unsigned char)(value >> 8);
    data[1] = (unsigned char)value;
    return control_transfer(0x40, 0, addr, (uint16_t)((block << 8) | 0x10), data, len);
}

static int rtl_demod_write_reg(uint8_t page, uint16_t addr, uint16_t value, uint8_t len)
{
    unsigned char data[2];
    unsigned char dummy[2];
    int rc;

    data[0] = (len == 1) ? (unsigned char)value : (unsigned char)(value >> 8);
    data[1] = (unsigned char)value;
    rc = control_transfer(0x40, 0, (uint16_t)((addr << 8) | 0x20),
                          (uint16_t)(0x10 | page), data, len);
    if (rc < 0)
        return rc;
    /* Upstream performs this read after every demodulator write. */
    (void)control_transfer(0xC0, 0, 0x0120, 0x0a, dummy, 1);
    return 0;
}

static int host_probe(int device_id)
{
    const SceUsbdDeviceDescriptor *d;

    d = (const SceUsbdDeviceDescriptor *)ksceUsbdScanStaticDescriptor(
        (SceUID)device_id, 0, SCE_USBD_DESCRIPTOR_DEVICE);
    if (!d) {
        klog("[bandwidth-bound] bound=none not-bound=USB descriptor; probe device=%08X no-device-descriptor",
             (unsigned)device_id);
        return SCE_USBD_PROBE_FAILED;
    }
    klog("[bandwidth-bound] bound=host enumeration only not-bound=bulk stream; probe device=%08X vid=%04X pid=%04X",
         (unsigned)device_id, d->idVendor, d->idProduct);
    return is_rtl2832(d) ? SCE_USBD_PROBE_SUCCEEDED : SCE_USBD_PROBE_FAILED;
}

static int host_attach(int device_id)
{
    const SceUsbdDeviceDescriptor *dd;
    const SceUsbdConfigurationDescriptor *cd;
    const SceUsbdEndpointDescriptor *ep;
    const SceUsbdEndpointDescriptor *next;
    const SceUsbdEndpointDescriptor *bulk_ep = 0;
    unsigned char speed = 0xFF;
    int rc, i;
    SceUID control_pipe;

    dd = (const SceUsbdDeviceDescriptor *)ksceUsbdScanStaticDescriptor(
        (SceUID)device_id, 0, SCE_USBD_DESCRIPTOR_DEVICE);
    if (!is_rtl2832(dd))
        return SCE_USBD_ATTACH_FAILED;
    cd = (const SceUsbdConfigurationDescriptor *)ksceUsbdScanStaticDescriptor(
        (SceUID)device_id, 0, SCE_USBD_DESCRIPTOR_CONFIGURATION);

    klog("[bandwidth-bound] bound=USB attach callback not-bound=stream; device=%08X vid=%04X pid=%04X usb=%04X",
         (unsigned)device_id, dd->idVendor, dd->idProduct, dd->bcdUSB);
    rc = ksceUsbdGetDeviceSpeed((SceUID)device_id, &speed);
    klog("[bandwidth-bound] bound=%s not-bound=bulk stream; getSpeed rc=0x%08X speed=%u required=2 (HS)",
         speed == SCE_USBD_DEVICE_SPEED_HS ? "HS link" : "link only",
         (unsigned)rc, (unsigned)speed);
    if (!cd) {
        klog("[bandwidth-bound] bound=attach only not-bound=USB config; no configuration descriptor");
        return SCE_USBD_ATTACH_FAILED;
    }
    klog("[bandwidth-bound] bound=attach only not-bound=bulk stream; config value=%u interfaces=%u total=%u",
         cd->bConfigurationValue, cd->bNumInterfaces, cd->wTotalLength);

    ep = 0;
    for (i = 0; i < 16; i++) {
        next = (const SceUsbdEndpointDescriptor *)ksceUsbdScanStaticDescriptor(
            (SceUID)device_id, (void *)ep, SCE_USBD_DESCRIPTOR_ENDPOINT);
        if (!next)
            break;
        ep = next;
        klog("[bandwidth-bound] bound=descriptor only not-bound=stream; endpoint=%02X type=%u maxpacket=%u interval=%u",
             ep->bEndpointAddress, ep->bmAttributes & 3u, ep->wMaxPacketSize, ep->bInterval);
        if (ep->bEndpointAddress == 0x81 && (ep->bmAttributes & 3u) == 2u)
            bulk_ep = ep;
    }

    control_pipe = ksceUsbdOpenPipe(device_id, 0);
    klog("[bandwidth-bound] bound=control pipe only not-bound=stream; defaultPipe=0x%08X",
         (unsigned)control_pipe);
    if (control_pipe < 0)
        return SCE_USBD_ATTACH_FAILED;

    g_cfg_done = 0;
    g_cfg_result = -1;
    g_cfg_count = 0;
    rc = ksceUsbdSetConfiguration(control_pipe, cd->bConfigurationValue,
                                  cfg_done_cb, 0);
    if (rc >= 0) {
        for (i = 0; i < 2000 && !g_cfg_done; i++)
            ksceKernelDelayThread(1000);
    }
    klog("[bandwidth-bound] bound=USB config only not-bound=stream; setConfig submit=0x%08X done=%d result=0x%08X count=%d",
         (unsigned)rc, g_cfg_done, (unsigned)g_cfg_result, g_cfg_count);

    if (rc < 0 || !g_cfg_done || g_cfg_result != 0)
        return SCE_USBD_ATTACH_FAILED;
    if (!bulk_ep) {
        klog("[bandwidth-bound] bound=attach only not-bound=bulk stream; no bulk IN 0x81");
        return SCE_USBD_ATTACH_FAILED;
    }
    g_bulk_pipe = ksceUsbdOpenPipe(device_id, (SceUsbdEndpointDescriptor *)bulk_ep);
    klog("[bandwidth-bound] bound=pipe open only not-bound=transfers; bulkIn81 pipe=0x%08X",
         (unsigned)g_bulk_pipe);
    if (g_bulk_pipe < 0)
        return SCE_USBD_ATTACH_FAILED;
    g_control_pipe = control_pipe;
    g_last_device = (SceUID)device_id;
    klog("[bandwidth-bound] bound=descriptor/pipe only not-bound=throughput; attach complete device=%08X",
         (unsigned)device_id);
    __atomic_store_n(&g_device_ready, 1, __ATOMIC_RELEASE);
    return SCE_USBD_ATTACH_SUCCEEDED;
}

static int host_detach(int device_id)
{
    klog("[bandwidth-bound] bound=detach callback only not-bound=stream; device=%08X detach",
         (unsigned)device_id);
    __atomic_store_n(&g_stream_on, 0, __ATOMIC_RELEASE);
    __atomic_store_n(&g_device_ready, 0, __ATOMIC_RELEASE);
    if (g_bulk_pipe >= 0)
        ksceUsbdClosePipe(g_bulk_pipe);
    g_bulk_pipe = -1;
    g_last_device = -1;
    return SCE_USBD_DETACH_SUCCEEDED;
}

static const SceUsbdDriver g_driver = {
    .name = "rtlsdr_vita_gate0",
    .probe = host_probe,
    .attach = host_attach,
    .detach = host_detach,
};

static void bulk_done_cb(int32_t result, int32_t count, void *arg)
{
    int slot = (int)(uintptr_t)arg;
    int rc;

    if (result == 0 && count > 0) {
        const unsigned char *b = g_xfer_buf[slot];
        uint32_t mono = 0, bad = 0;
        int i;

        if (!__atomic_exchange_n(&g_first_done_seen, 1, __ATOMIC_RELAXED)) {
            for (i = 0; i < 16 && i < count; i++)
                g_first16[i] = b[i];
            for (i = 0; i < 8 && (i + 1020) < count; i++)
                g_first_mid[i] = b[1020 + i];
        }
        for (i = 1; i < count; i++) {
            if ((unsigned char)(b[i - 1] + 1u) == b[i])
                mono++;
            else {
                int n;
                bad++;
                n = __atomic_fetch_add(&g_bad_sample_count, 1, __ATOMIC_RELAXED);
                if (n < 8)
                    g_bad_samples[n] = ((uint32_t)i << 16) |
                                       ((uint32_t)b[i - 1] << 8) | b[i];
            }
        }
        __atomic_add_fetch(&g_bytes, (uint32_t)count, __ATOMIC_RELAXED);
        __atomic_add_fetch(&g_xfers_ok, 1u, __ATOMIC_RELAXED);
        __atomic_add_fetch(&g_mono_steps, mono, __ATOMIC_RELAXED);
        __atomic_add_fetch(&g_bad_steps, bad, __ATOMIC_RELAXED);
    } else {
        int seen = __atomic_exchange_n(&g_first_err, result ? result : -1, __ATOMIC_RELAXED);
        (void)seen;
        __atomic_add_fetch(&g_xfers_err, 1u, __ATOMIC_RELAXED);
    }

    if (__atomic_load_n(&g_stream_on, __ATOMIC_ACQUIRE) &&
        __atomic_load_n(&g_xfers_err, __ATOMIC_RELAXED) < 32u) {
        rc = ksceUsbdBulkTransfer(g_bulk_pipe, g_xfer_buf[slot], TEST_XFER_BYTES,
                                  bulk_done_cb, arg);
        if (rc >= 0)
            return;
        __atomic_add_fetch(&g_xfers_err, 1u, __ATOMIC_RELAXED);
    }
    __atomic_sub_fetch(&g_inflight, 1, __ATOMIC_ACQ_REL);
}

static int submit_initial_bulk(void)
{
    int i, rc;

    for (i = 0; i < TEST_XFER_COUNT; i++) {
        __atomic_add_fetch(&g_inflight, 1, __ATOMIC_ACQ_REL);
        klog("[bandwidth-bound] bound=bulk submit not-bound=stream; submitting slot=%d bytes=%u",
             i, TEST_XFER_BYTES);
        rc = ksceUsbdBulkTransfer(g_bulk_pipe, g_xfer_buf[i], TEST_XFER_BYTES,
                                  bulk_done_cb, (void *)(uintptr_t)i);
        klog("[bandwidth-bound] bound=bulk submit not-bound=stream; submitted slot=%d rc=0x%08X",
             i, (unsigned)rc);
        if (rc < 0) {
            __atomic_sub_fetch(&g_inflight, 1, __ATOMIC_ACQ_REL);
            __atomic_add_fetch(&g_xfers_err, 1u, __ATOMIC_RELAXED);
            klog("[bandwidth-bound] bound=bulk submit not-bound=stream; slot=%d rc=0x%08X",
                 i, (unsigned)rc);
            return rc;
        }
    }
    return 0;
}

static void run_test_mode(void)
{
    static const unsigned char fir[20] = {
        0xca, 0xdc, 0xd7, 0xd8, 0xe0, 0xf2, 0x0e, 0x35, 0x06, 0x50,
        0x9c, 0x0d, 0x71, 0x11, 0x14, 0x71, 0x74, 0x19, 0x41, 0xa5
    };
    const char *failed = "none";
    int first_rc = 0;
    int rc, i, n;
    uint32_t fgba;
    uint32_t warm_bytes, warm_ok, warm_err, warm_bad;
    int64_t t0, t1;
    SceInt64 rate_bps;

#define TRY(step, expression) do { \
        rc = (expression); \
        if (rc < 0 && first_rc == 0) { failed = (step); first_rc = rc; } \
    } while (0)
#define W(step, block, addr, val, len) TRY(step, rtl_write_reg((block), (addr), (val), (len)))
#define DW(step, page, addr, val, len) TRY(step, rtl_demod_write_reg((page), (addr), (val), (len)))

    W("usb_sysctl", 1, 0x2000, 0x09, 1);
    W("usb_epa_maxpkt", 1, 0x2158, 0x0002, 2);
    W("usb_epa_ctl_init", 1, 0x2148, 0x1002, 2);
    W("demod_ctl_1", 2, 0x300b, 0x22, 1);
    W("demod_ctl", 2, 0x3000, 0xe8, 1);
    DW("demod_reset_14", 1, 0x01, 0x14, 1);
    DW("demod_reset_10", 1, 0x01, 0x10, 1);
    DW("inversion", 1, 0x15, 0x00, 1);
    DW("adjacent", 1, 0x16, 0x0000, 2);
    for (i = 0; i < 6; i++)
        DW("if_shift_clear", 1, (uint16_t)(0x16 + i), 0x00, 1);
    for (i = 0; i < 20; i++)
        DW("fir", 1, (uint16_t)(0x1c + i), fir[i], 1);
    DW("sdr_mode", 0, 0x19, 0x05, 1);
    DW("fsm93", 1, 0x93, 0xf0, 1);
    DW("fsm94", 1, 0x94, 0x0f, 1);
    DW("agc11", 1, 0x11, 0x00, 1);
    DW("agc04", 1, 0x04, 0x00, 1);
    DW("pid_filter", 0, 0x61, 0x60, 1);
    DW("adc_iq", 0, 0x06, 0x80, 1);
    DW("zero_if", 1, 0xb1, 0x1b, 1);
    DW("clock_out", 0, 0x0d, 0x83, 1);
    /* 2.048 MS/s from the 28.8 MHz crystal; ratio 0x03840000. */
    DW("rate_hi", 1, 0x9f, 0x0384, 2);
    DW("rate_lo", 1, 0xa1, 0x0000, 2);
    DW("ppm_lo", 1, 0x3f, 0x00, 1);
    DW("ppm_hi", 1, 0x3e, 0x00, 1);
    DW("rate_reset_14", 1, 0x01, 0x14, 1);
    DW("rate_reset_10", 1, 0x01, 0x10, 1);
    DW("test_mode", 0, 0x19, 0x03, 1);
    W("epa_reset_1", 1, 0x2148, 0x1002, 2);
    W("epa_reset_0", 1, 0x2148, 0x0000, 2);
#undef W
#undef DW
#undef TRY

    klog("[bandwidth-bound] bound=control init not-bound=bulk stream; rate=2048000 testMode=%s firstFail=%s rc=0x%08X",
         first_rc == 0 ? "set" : "incomplete", failed, (unsigned)first_rc);
    if (first_rc != 0)
        return;

    __atomic_store_n(&g_bytes, 0u, __ATOMIC_RELAXED);
    __atomic_store_n(&g_xfers_ok, 0u, __ATOMIC_RELAXED);
    __atomic_store_n(&g_xfers_err, 0u, __ATOMIC_RELAXED);
    __atomic_store_n(&g_mono_steps, 0u, __ATOMIC_RELAXED);
    __atomic_store_n(&g_bad_steps, 0u, __ATOMIC_RELAXED);
    __atomic_store_n(&g_inflight, 0, __ATOMIC_RELAXED);
    __atomic_store_n(&g_first_err, 0, __ATOMIC_RELAXED);
    __atomic_store_n(&g_bad_sample_count, 0, __ATOMIC_RELAXED);
    __atomic_store_n(&g_first_done_seen, 0, __ATOMIC_RELAXED);
    __atomic_store_n(&g_stream_on, 1, __ATOMIC_RELEASE);
    if (submit_initial_bulk() < 0) {
        __atomic_store_n(&g_stream_on, 0, __ATOMIC_RELEASE);
        return;
    }
    for (n = 0; n < (int)(TEST_WARMUP_US / 20000u); n++)
        ksceKernelDelayThread(20000);
    /* Do not write storage while the stream is active: keep the worker's
     * warm-up path I/O-free so completion callbacks cannot delay it. */
    warm_bytes = __atomic_load_n(&g_bytes, __ATOMIC_RELAXED);
    warm_ok = __atomic_load_n(&g_xfers_ok, __ATOMIC_RELAXED);
    warm_err = __atomic_load_n(&g_xfers_err, __ATOMIC_RELAXED);
    warm_bad = __atomic_load_n(&g_bad_steps, __ATOMIC_RELAXED);

    __atomic_store_n(&g_bytes, 0u, __ATOMIC_RELAXED);
    __atomic_store_n(&g_xfers_ok, 0u, __ATOMIC_RELAXED);
    __atomic_store_n(&g_xfers_err, 0u, __ATOMIC_RELAXED);
    __atomic_store_n(&g_mono_steps, 0u, __ATOMIC_RELAXED);
    __atomic_store_n(&g_bad_steps, 0u, __ATOMIC_RELAXED);
    __atomic_store_n(&g_first_err, 0, __ATOMIC_RELAXED);
    __atomic_store_n(&g_bad_sample_count, 0, __ATOMIC_RELAXED);
    t0 = ksceKernelGetSystemTimeWide();
    for (n = 0; n < (int)(TEST_RUN_US / 20000u); n++)
        ksceKernelDelayThread(20000);
    t1 = ksceKernelGetSystemTimeWide();
    __atomic_store_n(&g_stream_on, 0, __ATOMIC_RELEASE);
    for (i = 0; i < 200 && __atomic_load_n(&g_inflight, __ATOMIC_ACQUIRE) > 0; i++)
        ksceKernelDelayThread(10000);

    rate_bps = (int64_t)(((uint64_t)g_bytes * 1000000ULL + (uint64_t)(t1 - t0) / 2u) /
                         (uint64_t)((t1 - t0) ? (t1 - t0) : 1));
    klog("[bandwidth-bound] bound=USB bulk stream not-bound=UI/GXM; elapsed_us=%u bytes=%u xfers_ok=%u xfers_err=%u inflight=%d first_err=0x%08X",
         (unsigned)(t1 - t0), (unsigned)g_bytes, (unsigned)g_xfers_ok, (unsigned)g_xfers_err,
         __atomic_load_n(&g_inflight, __ATOMIC_ACQUIRE), (unsigned)g_first_err);
    klog("[bandwidth-bound] bound=USB bulk stream not-bound=UI/GXM; warmup_bytes=%u xfers_ok=%u xfers_err=%u bad_steps=%u",
         (unsigned)warm_bytes, (unsigned)warm_ok, (unsigned)warm_err, (unsigned)warm_bad);
    klog("[bandwidth-bound] bound=USB bulk stream not-bound=API ceiling; rate_Bps=%u required_Bps=4096000 counter_steps=%u bad_steps=%u",
         (unsigned)rate_bps, (unsigned)g_mono_steps, (unsigned)g_bad_steps);
    klog("[bandwidth-bound] bound=counter diagnostics not-bound=stream fix; first16=%02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X",
         g_first16[0], g_first16[1], g_first16[2], g_first16[3],
         g_first16[4], g_first16[5], g_first16[6], g_first16[7],
         g_first16[8], g_first16[9], g_first16[10], g_first16[11],
         g_first16[12], g_first16[13], g_first16[14], g_first16[15]);
    klog("[bandwidth-bound] bound=counter diagnostics not-bound=stream fix; bytes1020..1027=%02X %02X %02X %02X %02X %02X %02X %02X",
         g_first_mid[0], g_first_mid[1], g_first_mid[2], g_first_mid[3],
         g_first_mid[4], g_first_mid[5], g_first_mid[6], g_first_mid[7]);
    for (i = 0; i < 8 && i < g_bad_sample_count; i++) {
        uint32_t v = g_bad_samples[i];
        klog("[bandwidth-bound] bound=counter diagnostics not-bound=stream fix; bad[%d] offset=%u prev=%02X got=%02X",
             i, (unsigned)(v >> 16), (unsigned)((v >> 8) & 0xFF), (unsigned)(v & 0xFF));
    }
    fgba = (g_bad_steps == 0 && g_xfers_err == 0 && rate_bps >= 4096000) ? 1u : 0u;
    klog("[bandwidth-bound] bound=gate0 stream test not-bound=RF/tuner; result=%s rate_meets_4096000=%u",
         fgba ? "PASS" : "FAIL", fgba);
}

static int worker_entry(SceSize args, void *argp)
{
    (void)args;
    (void)argp;
    while (!__atomic_load_n(&g_device_ready, __ATOMIC_ACQUIRE))
        ksceKernelDelayThread(20000);
    klog("[bandwidth-bound] bound=worker started not-bound=bulk stream; init sequence begin");
    run_test_mode();
    klog("[bandwidth-bound] bound=none not-bound=UI; worker test finished");
    return 0;
}

void _start(void) __attribute__((weak, alias("module_start")));

int module_start(SceSize args, void *argp)
{
    int before, after, select_rc, register_rc;

    (void)args;
    (void)argp;
    g_log_fd = ksceIoOpen(KLOG_PATH, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0666);
    klog("[bandwidth-bound] bound=none not-bound=USB host; helper start logfd=0x%08X",
         (unsigned)g_log_fd);
    if (g_log_fd < 0)
        return SCE_KERNEL_START_FAILED;

    before = ksceUsbServMacGet(2);
    select_rc = ksceUsbServMacSelect(2, 0);
    after = ksceUsbServMacGet(2);
    klog("[bandwidth-bound] bound=host-mode request not-bound=USB data; macSelect(2,host)=0x%08X mode=%d->%d",
         (unsigned)select_rc, before, after);

    register_rc = ksceUsbdRegisterDriver(&g_driver);
    klog("[bandwidth-bound] bound=host driver registration not-bound=USB data; register=0x%08X",
         (unsigned)register_rc);
    if (register_rc < 0) {
        ksceUsbServMacSelect(2, before ? 1 : 0);
        ksceIoClose(g_log_fd);
        g_log_fd = -1;
        return SCE_KERNEL_START_FAILED;
    }
    g_worker_thread = ksceKernelCreateThread("rtlsdr_gate0_worker", worker_entry,
                                             0x10000100, 0x8000, 0, 0, 0);
    klog("[bandwidth-bound] bound=none not-bound=USB data; worker thread=0x%08X",
         (unsigned)g_worker_thread);
    if (g_worker_thread >= 0)
        ksceKernelStartThread(g_worker_thread, 0, 0);
    g_started = 1;
    return SCE_KERNEL_START_SUCCESS;
}

int module_stop(SceSize args, void *argp)
{
    (void)args;
    (void)argp;
    if (!g_started)
        return SCE_KERNEL_STOP_SUCCESS;
    g_started = 0;
    __atomic_store_n(&g_stream_on, 0, __ATOMIC_RELEASE);
    __atomic_store_n(&g_device_ready, 0, __ATOMIC_RELEASE);
    klog("[bandwidth-bound] bound=none not-bound=USB data; helper stop unregister driver");
    ksceUsbdUnregisterDriver(&g_driver);
    if (g_bulk_pipe >= 0)
        ksceUsbdClosePipe(g_bulk_pipe);
    if (g_control_pipe >= 0)
        ksceUsbdClosePipe(g_control_pipe);
    g_bulk_pipe = -1;
    g_control_pipe = -1;
    ksceUsbServMacSelect(2, 1);
    if (g_log_fd >= 0) {
        ksceIoClose(g_log_fd);
        g_log_fd = -1;
    }
    return SCE_KERNEL_STOP_SUCCESS;
}
