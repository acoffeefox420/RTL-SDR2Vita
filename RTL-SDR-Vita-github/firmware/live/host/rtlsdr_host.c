/*
 * RTL-SDR Vita live USB helper.
 *
 * Loaded on demand by the user-mode application. It owns the SceUsbd host
 * driver, RTL2832U register initialization, the bulk-IN request pool, and a
 * small kernel queue. A worker copies completed buffers into a user-memory
 * ring described by RtlvModuleArgs. No SDR DSP runs in the kernel.
 *
 * Gate 1 scope: 2.048 MS/s RTL2832U test mode over the live ring. Tuner setup
 * and user-requested retuning follow once this transport is verified.
 */

#include <psp2kern/io/fcntl.h>
#include <psp2kern/kernel/modulemgr.h>
#include <psp2kern/kernel/sysclib.h>
#include <psp2kern/kernel/sysmem/data_transfers.h>
#include <psp2kern/kernel/threadmgr.h>
#include <psp2kern/kernel/threadmgr/misc.h>
#include <psp2kern/kernel/threadmgr/thread.h>
#include <psp2kern/usbd.h>
#include <psp2kern/usbserv.h>

#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>

#include "rtlv_shared.h"

#define KLOG_PATH "ux0:data/rtlsdr-vita/host.log"
#define RTL_VID 0x0BDA
#define STREAM_RATE_HZ 1024000u
#define XFER_COUNT 6
#define XFER_BYTES RTLV_SAMPLE_BYTES
#define DONE_SLOTS 8u

static SceUID g_log_fd = -1;
static SceUID g_worker_thread = -1;
static SceUID g_control_pipe = -1;
static SceUID g_bulk_pipe = -1;
static volatile int g_device_ready;
static volatile int g_stream_on;
static volatile int g_inflight;
static volatile int g_paused;
static volatile int g_stop_requested;
static volatile uint32_t g_xfer_err;
static volatile int32_t g_last_xfer_result;
static volatile int32_t g_last_xfer_count;
static unsigned char g_xfer_buf[XFER_COUNT][XFER_BYTES] __attribute__((aligned(64)));
static unsigned char g_done_data[DONE_SLOTS][XFER_BYTES] __attribute__((aligned(64)));
static uint32_t g_done_bytes[DONE_SLOTS];
static volatile uint32_t g_done_ready[DONE_SLOTS];
static volatile uint32_t g_done_write;
static volatile uint32_t g_worker_ticks;
static uint32_t g_pid;
static uint32_t g_ring_addr;
static uint32_t g_control_addr;
static uint32_t g_ring_slots;
static RtlvControl g_ctrl;
static int g_stop_unregister;

/* Format and append one diagnostic line to the helper log. */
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

/* Copy a non-word-aligned byte buffer in 32-bit chunks plus a tail. */
static void copyBytes(void *dst, const void *src, uint32_t len)
{
    uint32_t *d = (uint32_t *)dst;
    const uint32_t *s = (const uint32_t *)src;
    uint32_t i;
    for (i = 0; i < len / 4u; i++)
        d[i] = s[i];
    for (i = (len & ~3u); i < len; i++)
        ((volatile unsigned char *)dst)[i] = ((const unsigned char *)src)[i];
}

/* Copy the helper status block, including telemetry, to the app control page. */
static int ctrlPush(void)
{
    void *dst = (void *)(g_control_addr + (uint32_t)offsetof(RtlvControl, status));
    g_ctrl.status.dbg_xfer_err = __atomic_load_n(&g_xfer_err, __ATOMIC_RELAXED);
    g_ctrl.status.dbg_inflight = (uint32_t)__atomic_load_n(&g_inflight, __ATOMIC_ACQUIRE);
    g_ctrl.status.dbg_last_result = g_last_xfer_result;
    g_ctrl.status.dbg_last_count = g_last_xfer_count;
    g_ctrl.status.dbg_done_write = __atomic_load_n(&g_done_write, __ATOMIC_ACQUIRE);
    g_ctrl.status.dbg_worker_ticks = __atomic_load_n(&g_worker_ticks, __ATOMIC_RELAXED);
    if (ksceKernelCopyToUserProc((SceUID)g_pid, dst,
                                 &g_ctrl.status, sizeof(g_ctrl.status)) < 0)
        return -1;
    return 0;
}

/* Perform one synchronous SceUsbd control transfer with callback completion. */
static int ctrlTransfer(uint8_t req_type, uint8_t req, uint16_t value,
                         uint16_t index, const unsigned char *out,
                         unsigned char *in, uint16_t len);

/* Write one RTL2832U register over the helper control pipe. */
static int rtlWriteReg(uint8_t block, uint16_t addr, uint16_t value, uint8_t len)
{
    unsigned char data[2];
    data[0] = (len == 1) ? (unsigned char)value : (unsigned char)(value >> 8);
    data[1] = (unsigned char)value;
    return ctrlTransfer(0x40, 0, addr, (uint16_t)((block << 8) | 0x10),
                         data, 0, len);
}

/* Write one RTL2832U demodulator register and its upstream-style readback. */
static int rtlDemodWriteReg(uint8_t page, uint16_t addr, uint16_t value, uint8_t len)
{
    unsigned char data[2];
    unsigned char dummy[2];
    int rc;
    data[0] = (len == 1) ? (unsigned char)value : (unsigned char)(value >> 8);
    data[1] = (unsigned char)value;
    rc = ctrlTransfer(0x40, 0, (uint16_t)((addr << 8) | 0x20),
                       (uint16_t)(0x10 | page), data, 0, len);
    if (rc < 0)
        return rc;
    (void)ctrlTransfer(0xC0, 0, 0x0120, 0x0a, 0, dummy, 1);
    return 0;
}

static volatile int g_ctrl_done;
static volatile int g_ctrl_result;
static volatile int g_ctrl_count;
static unsigned char g_ctrl_io[64] __attribute__((aligned(64)));

/* Record the completion result and byte count for ctrlTransfer. */
static void ctrlDoneCb(int32_t result, int32_t count, void *arg)
{
    (void)arg;
    g_ctrl_result = result;
    g_ctrl_count = count;
    g_ctrl_done = 1;
}

/* Perform one synchronous SceUsbd control transfer with callback completion. */
static int ctrlTransfer(uint8_t req_type, uint8_t req, uint16_t value,
                         uint16_t index, const unsigned char *out,
                         unsigned char *in, uint16_t len)
{
    SceUsbdDeviceRequest r;
    int rc, i, is_in;
    if (len > sizeof(g_ctrl_io))
        return -5;
    is_in = (req_type & 0x80u) != 0;
    if (!is_in && out) {
        for (i = 0; i < len; i++)
            g_ctrl_io[i] = out[i];
    }
    r.bmRequestType = req_type;
    r.bRequest = req;
    r.wValue = value;
    r.wIndex = index;
    r.wLength = len;
    g_ctrl_done = 0;
    g_ctrl_result = -1;
    g_ctrl_count = 0;
    rc = ksceUsbdControlTransfer(g_control_pipe, &r, len ? g_ctrl_io : 0,
                                 ctrlDoneCb, 0);
    if (rc < 0)
        return rc;
    for (i = 0; i < 1000 && !g_ctrl_done; i++)
        ksceKernelDelayThread(1000);
    if (!g_ctrl_done)
        return -2;
    if (g_ctrl_result != 0)
        return g_ctrl_result < 0 ? g_ctrl_result : -3;
    if (g_ctrl_count != len)
        return -4;
    if (is_in && in) {
        for (i = 0; i < len; i++)
            in[i] = g_ctrl_io[i];
    }
    return 0;
}

/* Return whether a device descriptor has an RTL-SDR VID/PID. */
static int isRtl2832(const SceUsbdDeviceDescriptor *d)
{
    return d && d->idVendor == RTL_VID &&
           (d->idProduct == 0x2832 || d->idProduct == 0x2838);
}

/* Accept only RTL2832/RTL2838 devices during SceUsbd probe. */
static int hostProbe(int device_id)
{
    const SceUsbdDeviceDescriptor *d;
    d = (const SceUsbdDeviceDescriptor *)ksceUsbdScanStaticDescriptor(
        (SceUID)device_id, 0, SCE_USBD_DESCRIPTOR_DEVICE);
    if (!d)
        return SCE_USBD_PROBE_FAILED;
    return isRtl2832(d) ? SCE_USBD_PROBE_SUCCEEDED : SCE_USBD_PROBE_FAILED;
}

static volatile int g_cfg_done;
static volatile int g_cfg_result;
static volatile int g_cfg_count;
/* Record the asynchronous set-configuration result. */
static void cfgDoneCb(int32_t result, int32_t count, void *arg)
{
    (void)arg;
    g_cfg_result = result;
    g_cfg_count = count;
    g_cfg_done = 1;
}

/* Open control and bulk pipes for a detected RTL-SDR and mark it ready. */
static int hostAttach(int device_id)
{
    const SceUsbdDeviceDescriptor *dd;
    const SceUsbdConfigurationDescriptor *cd;
    const SceUsbdEndpointDescriptor *ep, *next;
    const SceUsbdEndpointDescriptor *bulk_ep = 0;
    unsigned char speed = 0;
    int rc, i;
    SceUID ctrl_pipe;

    dd = (const SceUsbdDeviceDescriptor *)ksceUsbdScanStaticDescriptor(
        (SceUID)device_id, 0, SCE_USBD_DESCRIPTOR_DEVICE);
    if (!isRtl2832(dd))
        return SCE_USBD_ATTACH_FAILED;
    cd = (const SceUsbdConfigurationDescriptor *)ksceUsbdScanStaticDescriptor(
        (SceUID)device_id, 0, SCE_USBD_DESCRIPTOR_CONFIGURATION);
    if (!cd)
        return SCE_USBD_ATTACH_FAILED;
    (void)ksceUsbdGetDeviceSpeed((SceUID)device_id, &speed);
    klog("[bandwidth-bound] bound=high-speed link not-bound=bulk stream; device=%08X vid=%04X pid=%04X speed=%u",
         (unsigned)device_id, dd->idVendor, dd->idProduct, (unsigned)speed);
    if (speed != SCE_USBD_DEVICE_SPEED_HS)
        return SCE_USBD_ATTACH_FAILED;

    ep = 0;
    for (i = 0; i < 16; i++) {
        next = (const SceUsbdEndpointDescriptor *)ksceUsbdScanStaticDescriptor(
            (SceUID)device_id, (void *)ep, SCE_USBD_DESCRIPTOR_ENDPOINT);
        if (!next)
            break;
        ep = next;
        if (ep->bEndpointAddress == 0x81 && (ep->bmAttributes & 3u) == 2u)
            bulk_ep = ep;
    }
    if (!bulk_ep)
        return SCE_USBD_ATTACH_FAILED;

    ctrl_pipe = ksceUsbdOpenPipe(device_id, 0);
    if (ctrl_pipe < 0)
        return SCE_USBD_ATTACH_FAILED;
    g_cfg_done = 0;
    g_cfg_result = -1;
    g_cfg_count = 0;
    rc = ksceUsbdSetConfiguration(ctrl_pipe, cd->bConfigurationValue, cfgDoneCb, 0);
    for (i = 0; rc >= 0 && i < 2000 && !g_cfg_done; i++)
        ksceKernelDelayThread(1000);
    if (rc < 0 || !g_cfg_done || g_cfg_result != 0) {
        ksceUsbdClosePipe(ctrl_pipe);
        return SCE_USBD_ATTACH_FAILED;
    }

    g_control_pipe = ctrl_pipe;
    g_bulk_pipe = ksceUsbdOpenPipe(device_id, (SceUsbdEndpointDescriptor *)bulk_ep);
    if (g_bulk_pipe < 0) {
        ksceUsbdClosePipe(ctrl_pipe);
        g_control_pipe = -1;
        return SCE_USBD_ATTACH_FAILED;
    }
    klog("[bandwidth-bound] bound=descriptor/config/pipe only not-bound=bulk stream; bulk81 pipe=0x%08X bulkPkt=%u",
         (unsigned)g_bulk_pipe, (unsigned)bulk_ep->wMaxPacketSize);
    __atomic_store_n(&g_device_ready, 1, __ATOMIC_RELEASE);
    return SCE_USBD_ATTACH_SUCCEEDED;
}

/* Record detach, stop submitting bulk transfers and let the worker wait for reattach. */
static int hostDetach(int device_id)
{
    klog("[bandwidth-bound] bound=USB detach callback entry not-bound=stream; device=%08X stream_on=%d paused=%d inflight=%d",
         (unsigned)device_id,
         __atomic_load_n(&g_stream_on, __ATOMIC_ACQUIRE),
         __atomic_load_n(&g_paused, __ATOMIC_ACQUIRE),
         __atomic_load_n(&g_inflight, __ATOMIC_ACQUIRE));
    __atomic_store_n(&g_stream_on, 0, __ATOMIC_RELEASE);
    __atomic_store_n(&g_device_ready, 0, __ATOMIC_RELEASE);
    klog("[bandwidth-bound] bound=USB detach callback exit not-bound=stream; device=%08X",
         (unsigned)device_id);
    return SCE_USBD_DETACH_SUCCEEDED;
}

static const SceUsbdDriver g_driver = {
    .name = "rtlsdr_vita",
    .probe = hostProbe,
    .attach = hostAttach,
    .detach = hostDetach,
};

/* Copy one completed IQ buffer into the next ring slot and publish its sequence. */
static int publishSample(const unsigned char *data, uint32_t len, uint32_t seq)
{
    RtlvSlotHeader h;
    uint32_t idx, base;
    int rc;

    if (!g_ring_addr || !g_ring_slots)
        return -1;
    idx = (seq - 1u) % g_ring_slots;
    base = g_ring_addr + idx * (uint32_t)sizeof(RtlvRingSlot);
    h.seq = 0;
    h.bytes = 0;
    h.sample_rate_hz = STREAM_RATE_HZ;
    h.flags = 0;
    rc = ksceKernelCopyToUserProc((SceUID)g_pid, (void *)base, &h, sizeof(h));
    if (rc < 0)
        return -1;
    rc = ksceKernelCopyToUserProc((SceUID)g_pid, (void *)(base + sizeof(h)),
                                  data, len);
    if (rc < 0)
        return -1;
    h.seq = seq;
    h.bytes = len;
    h.flags = 1;
    rc = ksceKernelCopyToUserProc((SceUID)g_pid, (void *)base, &h, sizeof(h));
    if (rc < 0)
        return -1;
    g_ctrl.status.published_seq = seq;
    if (ctrlPush() < 0)
        return -1;
    return 0;
}

static int submitInitialBulk(void);

/* Mirror shared control and service one tuner RPC synchronously. */
static int pollRpc(void)
{
    RtlvControl snap;
    RtlvRpcReply rep;
    unsigned char inbuf[RTLV_RPC_DATA_MAX];
    unsigned char outbuf[RTLV_RPC_DATA_MAX];
    uint32_t req, i;
    int rc, is_in;

    if (ksceKernelCopyFromUserProc((SceUID)g_pid, &snap,
                                   (void *)g_control_addr, sizeof(snap)) < 0)
        return -1;
    g_ctrl.start_stream = snap.start_stream;
    req = snap.rpc.request_seq;
    if (req == 0u || req == g_ctrl.rpc.request_seq)
        return 0;
    for (i = 0; i < RTLV_RPC_DATA_MAX; i++)
        rep.data[i] = 0;
    if (snap.rpc.req_type == RTLV_RPC_SPECIAL) {
        rc = -2000;
        if (snap.rpc.req == RTLV_RPC_PAUSE_STREAM) {
            __atomic_store_n(&g_stream_on, 0, __ATOMIC_RELEASE);
            for (i = 0; i < 1000u &&
                 __atomic_load_n(&g_inflight, __ATOMIC_ACQUIRE) > 0; i++)
                ksceKernelDelayThread(1000);
            if (__atomic_load_n(&g_inflight, __ATOMIC_ACQUIRE) == 0) {
                __atomic_store_n(&g_paused, 1, __ATOMIC_RELEASE);
                rc = 0;
                klog("[bandwidth-bound] bound=control/stream serialization not-bound=concurrency; stream paused inflight=0");
            } else {
                rc = -2001;
                klog("[bandwidth-bound] bound=none not-bound=serialization; pause timeout inflight=%d",
                     __atomic_load_n(&g_inflight, __ATOMIC_ACQUIRE));
            }
        } else if (snap.rpc.req == RTLV_RPC_RESUME_STREAM) {
            if (__atomic_load_n(&g_paused, __ATOMIC_ACQUIRE)) {
                __atomic_store_n(&g_paused, 0, __ATOMIC_RELEASE);
                __atomic_store_n(&g_xfer_err, 0, __ATOMIC_RELAXED);
                __atomic_store_n(&g_stream_on, 1, __ATOMIC_RELEASE);
                rc = submitInitialBulk();
                if (rc >= 0)
                    rc = 0;
                klog("[bandwidth-bound] bound=control/stream serialization not-bound=concurrency; stream resumed rc=0x%08X",
                     (unsigned)rc);
            } else {
                rc = 0;
            }
        } else if (snap.rpc.req == RTLV_RPC_STOP_STREAM) {
            __atomic_store_n(&g_stream_on, 0, __ATOMIC_RELEASE);
            for (i = 0; i < 1000u &&
                 __atomic_load_n(&g_inflight, __ATOMIC_ACQUIRE) > 0; i++)
                ksceKernelDelayThread(1000);
            if (__atomic_load_n(&g_inflight, __ATOMIC_ACQUIRE) == 0) {
                __atomic_store_n(&g_stop_requested, 1, __ATOMIC_RELEASE);
                rc = 0;
                klog("[bandwidth-bound] bound=clean stream stop request not-bound=forced app exit; stream stopped inflight=0");
            } else {
                rc = -2001;
                klog("[bandwidth-bound] bound=none not-bound=clean stop; timeout inflight=%d",
                     __atomic_load_n(&g_inflight, __ATOMIC_ACQUIRE));
            }
        }
    } else if (snap.rpc.length > RTLV_RPC_DATA_MAX) {
        rc = -10;
    } else {
        is_in = (snap.rpc.req_type & 0x80u) != 0;
        for (i = 0; i < RTLV_RPC_DATA_MAX; i++) {
            outbuf[i] = (i < snap.rpc.length) ? snap.rpc.data[i] : 0;
            inbuf[i] = 0;
        }
        rc = ctrlTransfer((uint8_t)snap.rpc.req_type, (uint8_t)snap.rpc.req,
                           (uint16_t)snap.rpc.value, (uint16_t)snap.rpc.index,
                           is_in ? 0 : outbuf, is_in ? inbuf : 0,
                           (uint16_t)snap.rpc.length);
        for (i = 0; i < RTLV_RPC_DATA_MAX; i++)
            rep.data[i] = is_in ? inbuf[i] : 0;
        if (rc < 0)
            klog("[bandwidth-bound] bound=none not-bound=control transfer; rpc type=%02X req=%u value=%04X index=%04X len=%u rc=0x%08X",
                 (unsigned)snap.rpc.req_type, (unsigned)snap.rpc.req,
                 (unsigned)snap.rpc.value, (unsigned)snap.rpc.index,
                 (unsigned)snap.rpc.length, (unsigned)rc);
    }
    rep.ack_seq = req;
    rep.result = (rc < 0) ? rc :
                 (snap.rpc.req_type == RTLV_RPC_SPECIAL ? 0 : (int32_t)snap.rpc.length);
    rep.reserved = 0;
    (void)ksceKernelCopyToUserProc((SceUID)g_pid,
        (void *)(g_control_addr + (uint32_t)offsetof(RtlvControl, rpc) +
                 (uint32_t)offsetof(RtlvRpc, reply)), &rep, sizeof(rep));
    g_ctrl.rpc.request_seq = req;
    return 0;
}

/* Queue a completed bulk buffer and resubmit it while streaming. */
static void bulkDoneCb(int32_t result, int32_t count, void *arg)
{
    int slot = (int)(uintptr_t)arg;
    int rc;

    g_last_xfer_result = result;
    g_last_xfer_count = count;
    if (result == 0 && count > 0 && count <= (int)XFER_BYTES) {
        uint32_t pos = __atomic_add_fetch(&g_done_write, 1u, __ATOMIC_ACQ_REL) - 1u;
        uint32_t d = pos & (DONE_SLOTS - 1u);
        copyBytes(g_done_data[d], g_xfer_buf[slot], (uint32_t)count);
        g_done_bytes[d] = (uint32_t)count;
        __atomic_store_n(&g_done_ready[d], pos + 1u, __ATOMIC_RELEASE);
    } else {
        __atomic_add_fetch(&g_xfer_err, 1u, __ATOMIC_RELAXED);
    }

    if (__atomic_load_n(&g_stream_on, __ATOMIC_ACQUIRE) &&
        __atomic_load_n(&g_xfer_err, __ATOMIC_RELAXED) < 32u) {
        rc = ksceUsbdBulkTransfer(g_bulk_pipe, g_xfer_buf[slot], XFER_BYTES,
                                  bulkDoneCb, arg);
        if (rc >= 0)
            return;
        __atomic_add_fetch(&g_xfer_err, 1u, __ATOMIC_RELAXED);
    }
    __atomic_sub_fetch(&g_inflight, 1, __ATOMIC_ACQ_REL);
}

/* Submit the initial set of six 16 KiB bulk-IN requests. */
static int submitInitialBulk(void)
{
    int i, rc;
    for (i = 0; i < XFER_COUNT; i++) {
        __atomic_add_fetch(&g_inflight, 1, __ATOMIC_ACQ_REL);
        rc = ksceUsbdBulkTransfer(g_bulk_pipe, g_xfer_buf[i], XFER_BYTES,
                                  bulkDoneCb, (void *)(uintptr_t)i);
        if (rc < 0) {
            __atomic_sub_fetch(&g_inflight, 1, __ATOMIC_ACQ_REL);
            __atomic_add_fetch(&g_xfer_err, 1u, __ATOMIC_RELAXED);
            klog("[bandwidth-bound] bound=none not-bound=bulk stream; submit slot=%d rc=0x%08X",
                 i, (unsigned)rc);
            return rc;
        }
    }
    return 0;
}

/* Program the RTL2832U baseband, FIFO and test-mode registers before tuner init. */
static int basebandInit(void)
{
    static const unsigned char fir[20] = {
        0xca, 0xdc, 0xd7, 0xd8, 0xe0, 0xf2, 0x0e, 0x35, 0x06, 0x50,
        0x9c, 0x0d, 0x71, 0x11, 0x14, 0x71, 0x74, 0x19, 0x41, 0xa5
    };
    int rc = 0, i = 0;
#define W(block, addr, val, len) do { rc = rtlWriteReg((block), (addr), (val), (len)); if (rc < 0) goto fail; } while (0)
#define DW(page, addr, val, len) do { rc = rtlDemodWriteReg((page), (addr), (val), (len)); if (rc < 0) goto fail; } while (0)
    W(1, 0x2000, 0x09, 1);
    W(1, 0x2158, 0x0002, 2);
    W(1, 0x2148, 0x1002, 2);
    W(2, 0x300b, 0x22, 1);
    W(2, 0x3000, 0xe8, 1);
    DW(1, 0x01, 0x14, 1);
    DW(1, 0x01, 0x10, 1);
    DW(1, 0x15, 0x00, 1);
    DW(1, 0x16, 0x0000, 2);
    for (i = 0; i < 6; i++)
        DW(1, (uint16_t)(0x16 + i), 0x00, 1);
    for (i = 0; i < 20; i++)
        DW(1, (uint16_t)(0x1c + i), fir[i], 1);
    DW(0, 0x19, 0x05, 1);
    DW(1, 0x93, 0xf0, 1);
    DW(1, 0x94, 0x0f, 1);
    DW(1, 0x11, 0x00, 1);
    DW(1, 0x04, 0x00, 1);
    DW(0, 0x61, 0x60, 1);
    DW(0, 0x06, 0x80, 1);
    DW(1, 0xb1, 0x1b, 1);
    DW(0, 0x0d, 0x83, 1);
    DW(1, 0x9f, 0x0708, 2);
    DW(1, 0xa1, 0x0000, 2);
    DW(1, 0x3f, 0x00, 1);
    DW(1, 0x3e, 0x00, 1);
    DW(1, 0x01, 0x14, 1);
    DW(1, 0x01, 0x10, 1);
    DW(0, 0x19, 0x03, 1); /* RTL2832U test mode until tuner bring-up */
    W(1, 0x2148, 0x1002, 2);
    W(1, 0x2148, 0x0000, 2);
    return 0;
fail:
    klog("[bandwidth-bound] bound=none not-bound=stream; baseband init failed rc=0x%08X after step=%d",
         (unsigned)rc, i);
    return rc;
#undef W
#undef DW
}


/* Run the worker state machine: wait for attach, init, stream, detach and reattach. */
static void liveWorkerReconnect(void)
{
    uint32_t usb_session = 0;
    int failed;
    int leave;

    for (;;) {
        failed = 0;
        leave = 0;
        uint32_t consumed = 0;
        uint32_t rpc_tick = 0;
        uint32_t idle_ticks = 0;

        if (__atomic_load_n(&g_stop_requested, __ATOMIC_ACQUIRE))
            break;
        while (!__atomic_load_n(&g_device_ready, __ATOMIC_ACQUIRE)) {
            if (__atomic_load_n(&g_stop_requested, __ATOMIC_ACQUIRE))
                break;
            ksceKernelDelayThread(10000);
        }
        if (__atomic_load_n(&g_stop_requested, __ATOMIC_ACQUIRE))
            break;

        klog("[CPU-bound] bound=USB control init not-bound=bulk stream; live helper starting at 1.024 MS/s test mode session=%u",
             (unsigned)(usb_session + 1u));
        if (basebandInit() < 0) {
            g_ctrl.status.state = -1;
            (void)ctrlPush();
            return;
        }

        for (uint32_t i = 0; i < DONE_SLOTS; i++) {
            g_done_ready[i] = 0;
            g_done_bytes[i] = 0;
        }
        g_done_write = 0;
        g_inflight = 0;
        g_xfer_err = 0;
        g_last_xfer_result = 0;
        g_last_xfer_count = 0;
        {
            uint32_t zero = 0;
            g_ctrl.start_stream = 0;
            (void)ksceKernelCopyToUserProc((SceUID)g_pid,
                (void *)(g_control_addr + (uint32_t)offsetof(RtlvControl, start_stream)),
                &zero, sizeof(zero));
        }
        usb_session++;
        g_ctrl.status.state = 1;
        g_ctrl.status.sample_rate_hz = STREAM_RATE_HZ;
        g_ctrl.status.gain_tenth_db = -1;
        g_ctrl.status.applied_generation = g_ctrl.requested_generation;
        g_ctrl.status.usb_session = usb_session;
        if (ctrlPush() < 0) {
            klog("[RAM-bound] bound=none not-bound=live ring; initial control page copy failed");
            return;
        }

        __atomic_store_n(&g_stream_on, 0, __ATOMIC_RELEASE);
        __atomic_store_n(&g_paused, 1, __ATOMIC_RELEASE);
        klog("[bandwidth-bound] bound=USB helper armed paused not-bound=bulk stream; session=%u waiting for app start_stream flag after tuner init",
             (unsigned)usb_session);

        for (;;) {
            uint32_t w, processed = 0;
            __atomic_add_fetch(&g_worker_ticks, 1u, __ATOMIC_RELAXED);
            if (__atomic_load_n(&g_stop_requested, __ATOMIC_ACQUIRE)) {
                leave = 1;
                break;
            }
            if (!__atomic_load_n(&g_device_ready, __ATOMIC_ACQUIRE))
                break;
            if (__atomic_load_n(&g_paused, __ATOMIC_ACQUIRE)) {
                if (pollRpc() < 0) {
                    failed = 1;
                    break;
                }
                if (g_ctrl.start_stream && __atomic_load_n(&g_paused, __ATOMIC_ACQUIRE)) {
                    uint32_t zero = 0;
                    int src;
                    g_ctrl.start_stream = 0;
                    (void)ksceKernelCopyToUserProc((SceUID)g_pid,
                        (void *)(g_control_addr + (uint32_t)offsetof(RtlvControl, start_stream)),
                        &zero, sizeof(zero));
                    __atomic_store_n(&g_paused, 0, __ATOMIC_RELEASE);
                    __atomic_store_n(&g_xfer_err, 0, __ATOMIC_RELAXED);
                    __atomic_store_n(&g_stream_on, 1, __ATOMIC_RELEASE);
                    src = submitInitialBulk();
                    klog("[bandwidth-bound] bound=start_stream flag not-bound=pause/resume RPC; first bulk submit rc=0x%08X session=%u",
                         (unsigned)src, (unsigned)usb_session);
                    if (src < 0) {
                        failed = 1;
                        break;
                    }
                    continue;
                }
                if (__atomic_load_n(&g_paused, __ATOMIC_ACQUIRE)) {
                    ksceKernelDelayThread(500);
                    continue;
                }
                continue;
            }
            if (!__atomic_load_n(&g_stream_on, __ATOMIC_ACQUIRE))
                break;
            if ((rpc_tick++ & 15u) == 0u) {
                if (pollRpc() < 0) {
                    failed = 1;
                    break;
                }
                if (__atomic_load_n(&g_paused, __ATOMIC_ACQUIRE))
                    continue;
            }
            w = __atomic_load_n(&g_done_write, __ATOMIC_ACQUIRE);
            if (w - consumed > DONE_SLOTS)
                consumed = w - DONE_SLOTS;
            while (consumed < w && processed < 8u) {
                uint32_t d = consumed & (DONE_SLOTS - 1u);
                if (__atomic_load_n(&g_done_ready[d], __ATOMIC_ACQUIRE) != consumed + 1u)
                    break;
                if (publishSample(g_done_data[d], g_done_bytes[d], consumed + 1u) < 0) {
                    failed = 1;
                    break;
                }
                consumed++;
                processed++;
            }
            if (failed)
                break;
            if (processed > 0u) {
                idle_ticks = 0;
            } else {
                idle_ticks++;
                if ((idle_ticks & 0x7Fu) == 0u)
                    (void)ctrlPush();
                if (idle_ticks == 4000u) {
                    klog("[bandwidth-bound] bound=idle diagnostics not-bound=work; session=%u done_write=%u consumed=%u inflight=%d xfer_err=%u last_result=0x%08X last_count=%d stream_on=%d paused=%d",
                         (unsigned)usb_session,
                         (unsigned)__atomic_load_n(&g_done_write, __ATOMIC_ACQUIRE),
                         (unsigned)consumed,
                         __atomic_load_n(&g_inflight, __ATOMIC_ACQUIRE),
                         (unsigned)__atomic_load_n(&g_xfer_err, __ATOMIC_RELAXED),
                         (unsigned)g_last_xfer_result, g_last_xfer_count,
                         __atomic_load_n(&g_stream_on, __ATOMIC_ACQUIRE),
                         __atomic_load_n(&g_paused, __ATOMIC_ACQUIRE));
                }
            }
            if (processed == 0u)
                ksceKernelDelayThread(500);
        }

        if (leave || __atomic_load_n(&g_stop_requested, __ATOMIC_ACQUIRE))
            break;
        if (failed)
            break;

        /* Device detached. Keep this worker alive and wait for the next attach. */
        __atomic_store_n(&g_stream_on, 0, __ATOMIC_RELEASE);
        g_ctrl.status.state = 2;
        (void)ctrlPush();
        klog("[bandwidth-bound] bound=USB detached not-bound=stream; session=%u disconnected; waiting for reattach",
             (unsigned)usb_session);
        while (!__atomic_load_n(&g_device_ready, __ATOMIC_ACQUIRE) &&
               !__atomic_load_n(&g_stop_requested, __ATOMIC_ACQUIRE))
            ksceKernelDelayThread(10000);
        if (__atomic_load_n(&g_stop_requested, __ATOMIC_ACQUIRE))
            break;
        klog("[bandwidth-bound] bound=USB reattached not-bound=stream; session=%u reinitializing baseband",
             (unsigned)usb_session);
    }

    __atomic_store_n(&g_stream_on, 0, __ATOMIC_RELEASE);
    if (__atomic_load_n(&g_stop_requested, __ATOMIC_ACQUIRE) || failed) {
        int wait_i;
        for (wait_i = 0; wait_i < 500 &&
             __atomic_load_n(&g_inflight, __ATOMIC_ACQUIRE) > 0; wait_i++)
            ksceKernelDelayThread(1000);
    }
    if (failed) {
        klog("[RAM-bound] bound=none not-bound=live ring; user copy failed, app likely exited (copy_errors=%u)",
             (unsigned)__atomic_add_fetch(&g_ctrl.status.copy_errors, 1u, __ATOMIC_RELAXED));
    } else {
        klog("[bandwidth-bound] bound=none not-bound=live ring; live helper stopped");
    }
    g_ctrl.status.state = failed ? -4 : 0;
    (void)ctrlPush();
    /* Do not unregister the host driver or restore USB client mode here.
     * The helper and host-mode claim remain until a deliberate console reboot. */
}

/* Thread entry adapter that calls liveWorkerReconnect. */
static int workerEntry(SceSize args, void *argp)
{
    (void)args;
    (void)argp;
    liveWorkerReconnect();
    return 0;
}

int _start(SceSize args, void *argp) __attribute__((weak, alias("module_start")));

/* Validate shared arguments, register the SceUsbd host driver and start the worker. */
int module_start(SceSize args, void *argp)
{
    const RtlvModuleArgs *ma = (const RtlvModuleArgs *)argp;
    int rc, before, after;

    if (args < sizeof(*ma) || !ma || ma->magic != RTLV_ARGS_MAGIC ||
        ma->version != RTLV_SHARED_VERSION || !ma->ring_addr || !ma->ring_slots ||
        ma->ring_slots > RTLV_RING_SLOTS) {
        return SCE_KERNEL_START_FAILED;
    }
    g_pid = ma->pid;
    g_ring_addr = ma->ring_addr;
    g_control_addr = ma->control_addr;
    g_ring_slots = ma->ring_slots;

    g_log_fd = ksceIoOpen(KLOG_PATH, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0666);
    klog("[CPU-bound] bound=module start only not-bound=stream; pid=%u ring=%08X control=%08X slots=%u",
         (unsigned)g_pid, (unsigned)g_ring_addr, (unsigned)g_control_addr,
         (unsigned)g_ring_slots);
    if (!g_pid || g_control_addr == 0 || g_log_fd < 0)
        return SCE_KERNEL_START_FAILED;

    ksceKernelCopyFromUserProc((SceUID)g_pid, &g_ctrl, (void *)g_control_addr, sizeof(g_ctrl));
    if (g_ctrl.magic != RTLV_CONTROL_MAGIC || g_ctrl.version != RTLV_SHARED_VERSION) {
        klog("[RAM-bound] bound=none not-bound=live ring; invalid control page magic=%08X version=%u",
             (unsigned)g_ctrl.magic, (unsigned)g_ctrl.version);
        return SCE_KERNEL_START_FAILED;
    }
    g_ctrl.status.state = 0;
    g_ctrl.status.published_seq = 0;
    g_ctrl.status.copy_errors = 0;
    g_ctrl.status.sample_rate_hz = STREAM_RATE_HZ;
    if (ctrlPush() < 0)
        return SCE_KERNEL_START_FAILED;

    before = ksceUsbServMacGet(2);
    rc = ksceUsbServMacSelect(2, 0);
    after = ksceUsbServMacGet(2);
    klog("[bandwidth-bound] bound=USB host mode request not-bound=stream; macSelect(2,host)=0x%08X mode=%d->%d",
         (unsigned)rc, before, after);
    if (rc < 0)
        return SCE_KERNEL_START_FAILED;
    rc = ksceUsbdRegisterDriver(&g_driver);
    klog("[bandwidth-bound] bound=host driver registration not-bound=stream; register=0x%08X",
         (unsigned)rc);
    if (rc < 0)
        return SCE_KERNEL_START_FAILED;

    g_worker_thread = ksceKernelCreateThread("rtlsdr_host_worker", workerEntry,
                                             0x10000100, 0x8000, 0, 0, 0);
    klog("[CPU-bound] bound=thread creation not-bound=stream; worker=0x%08X",
         (unsigned)g_worker_thread);
    if (g_worker_thread < 0)
        return SCE_KERNEL_START_FAILED;
    ksceKernelStartThread(g_worker_thread, 0, 0);
    return SCE_KERNEL_START_SUCCESS;
}

/* Best-effort helper stop used only if the module manager unloads the module. */
int module_stop(SceSize args, void *argp)
{
    (void)args;
    (void)argp;
    g_stop_unregister = 1;
    __atomic_store_n(&g_stream_on, 0, __ATOMIC_RELEASE);
    ksceKernelDelayThread(50000);
    ksceUsbdUnregisterDriver(&g_driver);
    ksceUsbServMacSelect(2, 1);
    if (g_log_fd >= 0) {
        ksceIoClose(g_log_fd);
        g_log_fd = -1;
    }
    return SCE_KERNEL_STOP_SUCCESS;
}
