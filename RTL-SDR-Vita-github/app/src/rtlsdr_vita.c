/*
 * Thin Vita adaptation of the osmocom rtl-sdr 2.0.3 control path.
 *
 * Upstream's R820T/R828D tuner driver (GPL-2.0-or-later) is used unmodified;
 * this file supplies the RTL2832U register layer and routes every control
 * transfer through the shared-memory helper RPC. Sample data never crosses
 * this RPC path; it arrives in the ring described by rtlv_shared.h.
 */

#include "rtlsdr_vita.h"

#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>

#include <math.h>
#include <stdint.h>
#include <string.h>

#include "rtlsdr/rtlsdr_i2c.h"
#include "rtlsdr/tuner_r82xx.h"

#define RTL_XTAL_HZ 28800000.0
#define RTL_XTAL_HZ_U 28800000u
#define RTL_RPC_TIMEOUT_US 1500000u

enum {
    BLK_DEMOD = 0,
    BLK_USB = 1,
    BLK_SYS = 2,
    BLK_TUNER = 3,
    BLK_ROM = 4,
    BLK_IR = 5,
    BLK_IIC = 6
};

static RtlvControl *g_control;
static uint32_t g_rpc_seq;
static int g_rf_ready;
static int g_ppm;
static uint32_t g_center_hz;
static struct r82xx_config g_tuner_cfg;
static struct r82xx_priv g_tuner;

/* Submit one helper RPC and wait for its matching reply or timeout. */
static int rpcControl(uint8_t req_type, uint8_t req, uint16_t value,
                       uint16_t index, uint8_t *data, uint16_t length)
{
    RtlvRpc *rpc;
    uint32_t seq, i;
    uint64_t start;

    if (!g_control || length > RTLV_RPC_DATA_MAX)
        return -1000;
    rpc = &g_control->rpc;
    rpc->req_type = req_type;
    rpc->req = req;
    rpc->value = value;
    rpc->index = index;
    rpc->length = length;
    for (i = 0; i < RTLV_RPC_DATA_MAX; i++)
        rpc->data[i] = (i < length && data) ? data[i] : 0;
    __atomic_thread_fence(__ATOMIC_RELEASE);
    seq = ++g_rpc_seq;
    __atomic_store_n(&rpc->request_seq, seq, __ATOMIC_RELEASE);

    start = sceKernelGetProcessTimeWide();
    while (__atomic_load_n(&rpc->reply.ack_seq, __ATOMIC_ACQUIRE) != seq) {
        if ((sceKernelGetProcessTimeWide() - start) > RTL_RPC_TIMEOUT_US)
            return -1001;
        sceKernelDelayThread(500);
    }
    if ((req_type & 0x80u) != 0 && data && rpc->reply.result >= 0) {
        for (i = 0; i < length; i++)
            data[i] = rpc->reply.data[i];
    }
    return rpc->reply.result;
}

/* Issue an RTL2832U block read through the helper RPC bridge. */
static int rtlReadArray(uint8_t block, uint16_t addr, uint8_t *data, uint8_t len)
{
    return rpcControl(0xC0, 0, addr, (uint16_t)(block << 8), data, len);
}

/* Issue an RTL2832U block write through the helper RPC bridge. */
static int rtlWriteArray(uint8_t block, uint16_t addr, uint8_t *data, uint8_t len)
{
    return rpcControl(0x40, 0, addr, (uint16_t)((block << 8) | 0x10), data, len);
}

/* Write one RTL2832U register through the helper RPC bridge. */
static int rtlWriteReg(uint8_t block, uint16_t addr, uint16_t value, uint8_t len)
{
    uint8_t data[2];
    data[0] = (len == 1) ? (uint8_t)value : (uint8_t)(value >> 8);
    data[1] = (uint8_t)value;
    return rtlWriteArray(block, addr, data, len);
}

/* Read one RTL2832U demodulator register. */
static int rtlDemodReadReg(uint8_t page, uint16_t addr, uint8_t len)
{
    uint8_t data[2] = {0, 0};
    int rc = rpcControl(0xC0, 0, (uint16_t)((addr << 8) | 0x20),
                         page, data, len);
    if (rc < 0)
        return rc;
    return data[0] | ((len > 1 ? data[1] : 0) << 8);
}

/* Write one demodulator register and preserve the upstream post-write readback. */
static int rtlDemodWriteReg(uint8_t page, uint16_t addr, uint16_t value, uint8_t len)
{
    uint8_t data[2];
    int rc;
    data[0] = (len == 1) ? (uint8_t)value : (uint8_t)(value >> 8);
    data[1] = (uint8_t)value;
    rc = rpcControl(0x40, 0, (uint16_t)((addr << 8) | 0x20),
                     (uint16_t)(0x10 | page), data, len);
    if (rc < 0)
        return rc;
    /* Match upstream's post-write read of demod page 0x0a register 0x01. */
    (void)rtlDemodReadReg(0x0a, 0x01, 1);
    return rc;
}

/* Write one register through the RTL2832U I2C repeater bridge. */
static int i2cWriteReg(uint8_t i2c_addr, uint8_t reg, uint8_t val)
{
    uint8_t data[2] = {reg, val};
    return rtlWriteArray(BLK_IIC, i2c_addr, data, 2);
}

/* Read one register through the RTL2832U I2C repeater bridge. */
static int i2cReadReg(uint8_t i2c_addr, uint8_t reg)
{
    uint8_t data = 0;
    int rc;
    rc = rtlWriteArray(BLK_IIC, i2c_addr, &reg, 1);
    if (rc < 0)
        return rc;
    rc = rtlReadArray(BLK_IIC, i2c_addr, &data, 1);
    if (rc < 0)
        return rc;
    return data;
}

/* Symbols expected by upstream tuner_r82xx.c. */
int rtlsdr_i2c_write_fn(void *dev, uint8_t addr, uint8_t *buf, int len)
{
    (void)dev;
    return rtlWriteArray(BLK_IIC, addr, buf, (uint8_t)len);
}

/* Upstream tuner callback that performs one RTL2832U I2C read. */
int rtlsdr_i2c_read_fn(void *dev, uint8_t addr, uint8_t *buf, int len)
{
    (void)dev;
    return rtlReadArray(BLK_IIC, addr, buf, (uint8_t)len);
}

/* Upstream tuner callback that accepts the current model without another check. */
int rtlsdr_check_dongle_model(void *dev, char *manufact_check, char *product_check)
{
    (void)dev;
    (void)manufact_check;
    (void)product_check;
    return 0;
}

/* Upstream tuner callback that returns the PPM-corrected crystal frequency. */
uint32_t rtlsdrGetTunerClock(void *dev)
{
    (void)dev;
    return (uint32_t)llround(RTL_XTAL_HZ * (1.0 + (double)g_ppm / 1000000.0));
}

/* Upstream tuner callback that accepts the no-op bias-tee GPIO request. */
int rtlsdr_set_bias_tee_gpio(void *dev, int gpio, int on)
{
    (void)dev;
    (void)gpio;
    (void)on;
    return 0;
}

/* Switch the RTL2832U I2C repeater on or off. */
static void setI2cRepeater(int on)
{
    (void)rtlDemodWriteReg(1, 0x01, on ? 0x18 : 0x10, 1);
}

/* Program the RTL2832U intermediate-frequency offset for the tuner. */
static int setIfFreq(uint32_t freq)
{
    uint32_t xtal = rtlsdrGetTunerClock(0);
    int32_t if_freq = (int32_t)(-((double)freq * 4194304.0 / (double)xtal));
    int rc;
    rc = rtlDemodWriteReg(1, 0x19, (uint16_t)((if_freq >> 16) & 0x3f), 1);
    rc |= rtlDemodWriteReg(1, 0x1a, (uint16_t)((if_freq >> 8) & 0xff), 1);
    rc |= rtlDemodWriteReg(1, 0x1b, (uint16_t)(if_freq & 0xff), 1);
    return rc;
}

/* Write the sample-rate/PPM correction through the helper. */
static int setSampleFreqCorrection(int ppm)
{
    int16_t offs = (int16_t)((double)ppm * (-1.0) * 16777216.0 / 1000000.0);
    int rc;
    rc = rtlDemodWriteReg(1, 0x3f, (uint16_t)(offs & 0xff), 1);
    rc |= rtlDemodWriteReg(1, 0x3e, (uint16_t)((offs >> 8) & 0x3f), 1);
    return rc;
}

/* Send the special pause-stream RPC used before tuner register RPCs. */
static int streamPause(void)
{
    return rpcControl(RTLV_RPC_SPECIAL, RTLV_RPC_PAUSE_STREAM, 0, 0, 0, 0);
}

/* Raise the shared start_stream flag that makes the helper submit bulk transfers. */
static int streamRequestStart(void)
{
    if (!g_control)
        return -1;
    __atomic_store_n(&g_control->start_stream, 1u, __ATOMIC_RELEASE);
    return 0;
}

/* Bind the app shared control page and reset its RPC sequence. */
int sdrVitaAttach(RtlvControl *control)
{
    g_control = control;
    g_rpc_seq = 0;
    return 0;
}

/* Poll the helper status until it reports ready, error or timeout. */
int sdrVitaWaitReady(uint32_t timeout_ms)
{
    uint64_t start = sceKernelGetProcessTimeWide();
    uint64_t limit = (uint64_t)timeout_ms * 1000u;
    for (;;) {
        int state = __atomic_load_n(&g_control->status.state, __ATOMIC_ACQUIRE);
        if (state == 1)
            return 0;
        if (state < 0)
            return state;
        if ((sceKernelGetProcessTimeWide() - start) > limit)
            return -1001;
        sceKernelDelayThread(1000);
    }
}

/* Initialize the upstream r82xx configuration for this RTL2832U. */
static int tunerWriteConfig(int ppm)
{
    memset(&g_tuner_cfg, 0, sizeof(g_tuner_cfg));
    g_tuner_cfg.i2c_addr = R820T_I2C_ADDR;
    g_tuner_cfg.xtal = (uint32_t)llround(RTL_XTAL_HZ * (1.0 + (double)ppm / 1000000.0));
    g_tuner_cfg.rafael_chip = CHIP_R820T;
    g_tuner_cfg.max_i2c_msg_len = 8;
    g_tuner_cfg.use_predetect = 0;
    memset(&g_tuner, 0, sizeof(g_tuner));
    g_tuner.cfg = &g_tuner_cfg;
    g_tuner.xtal_cap_sel = XTAL_HIGH_CAP_0P;
    g_tuner.rtl_dev = 0;
    return 0;
}

/* Pause the stream, initialize I2C/baseband/tuner and start at the requested frequency. */
int sdrVitaInitRf(uint32_t center_hz, int gain_tenth_db, int ppm)
{
    int rc, rrc;
    int paused = 0;

    rc = streamPause();
    if (rc < 0)
        return rc;
    paused = 1;
    g_ppm = ppm;
    tunerWriteConfig(ppm);
    setI2cRepeater(1);
    rc = i2cReadReg(R820T_I2C_ADDR, R82XX_CHECK_ADDR);
    if (rc != R82XX_CHECK_VAL) {
        rc = rc < 0 ? rc : -2000;
        goto out;
    }

    rc = rtlDemodWriteReg(1, 0xb1, 0x1a, 1);
    if (rc < 0)
        goto out;
    rc = rtlDemodWriteReg(0, 0x08, 0x4d, 1);
    if (rc < 0)
        goto out;
    rc = setIfFreq(R82XX_IF_FREQ);
    if (rc < 0)
        goto out;
    rc = rtlDemodWriteReg(1, 0x15, 0x01, 1);
    if (rc < 0)
        goto out;
    rc = r82xx_init(&g_tuner);
    if (rc < 0)
        goto out;
    rc = r82xx_set_gain(&g_tuner, gain_tenth_db >= 0, gain_tenth_db >= 0 ? gain_tenth_db : 0);
    if (rc < 0)
        goto out;
    rc = r82xx_set_freq(&g_tuner, center_hz);
    if (rc < 0)
        goto out;
    rc = rtlDemodWriteReg(0, 0x19, 0x05, 1); /* leave test mode */
    if (rc < 0)
        goto out;
    rc = setSampleFreqCorrection(ppm);
    if (rc < 0)
        goto out;
    rc = 0;
    g_center_hz = center_hz;
    g_rf_ready = 1;
out:
    setI2cRepeater(0);
    if (paused) {
        /* Do not use the pause/resume RPC transition: ask the helper to
         * perform its bulk submit from a plain shared flag. */
        rrc = streamRequestStart();
        if (rc >= 0)
            rc = rrc;
    }
    if (rc < 0)
        g_rf_ready = 0;
    return rc;
}

/* Pause, retune the R820T2 and restart through the shared start flag. */
int sdrVitaTune(uint32_t center_hz)
{
    int rc, rrc;
    if (!g_rf_ready)
        return -1;
    rc = streamPause();
    if (rc < 0)
        return rc;
    setI2cRepeater(1);
    rc = r82xx_set_freq(&g_tuner, center_hz);
    setI2cRepeater(0);
    rrc = streamRequestStart();
    if (rc >= 0)
        rc = rrc;
    if (rc == 0)
        g_center_hz = center_hz;
    return rc;
}

/* Set manual R820T gain in tenths of a dB or automatic gain for negative values. */
int sdrVitaSetGain(int gain_tenth_db)
{
    int rc, rrc;
    if (!g_rf_ready)
        return -1;
    rc = streamPause();
    if (rc < 0)
        return rc;
    setI2cRepeater(1);
    rc = r82xx_set_gain(&g_tuner, gain_tenth_db >= 0,
                        gain_tenth_db >= 0 ? gain_tenth_db : 0);
    setI2cRepeater(0);
    rrc = streamRequestStart();
    if (rc >= 0)
        rc = rrc;
    return rc;
}

/* Apply crystal PPM correction and retune to the stored center frequency. */
int sdrVitaSetPpm(int ppm)
{
    int rc, rrc;
    rc = streamPause();
    if (rc < 0)
        return rc;
    g_ppm = ppm;
    /* Preserve the live tuner shadow registers; only the crystal reference
     * changes for PPM correction (upstream does the same in
     * rtlsdr_set_freq_correction). */
    g_tuner_cfg.xtal = (uint32_t)llround(RTL_XTAL_HZ * (1.0 + (double)ppm / 1000000.0));
    g_tuner.cfg = &g_tuner_cfg;
    rc = setSampleFreqCorrection(ppm);
    if (rc >= 0 && g_rf_ready) {
        setI2cRepeater(1);
        rc = r82xx_set_freq(&g_tuner, g_center_hz);
        setI2cRepeater(0);
    }
    rrc = streamRequestStart();
    if (rc >= 0)
        rc = rrc;
    return rc;
}

/* Ask the helper to stop the stream through the special stop RPC. */
int sdrVitaStopStream(void)
{
    if (!g_control)
        return 0;
    return rpcControl(RTLV_RPC_SPECIAL, RTLV_RPC_STOP_STREAM, 0, 0, 0, 0);
}

/* Return whether the last tuner initialization succeeded. */
int sdrVitaRfReady(void) { return g_rf_ready; }
/* Return the frequency known to be programmed into the tuner. */
uint32_t sdrVitaCenterHz(void) { return g_center_hz; }
