/*
 * RTL-SDR Vita - native sceGxm spectrum-analyzer skeleton.
 *
 * Current build: synthetic-IQ demonstration of the final 30 FPS UI and DSP
 * path. The next integration step replaces dspDemoIq() with the live
 * kernel-to-user USB transport. It installs no plugin and writes no EEPROM.
 */

#include <psp2/ctrl.h>
#include <psp2/display.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/modulemgr.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/power.h>
#include <psp2/types.h>
#include <taihen.h>

#include <stdint.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include <vitagxm/vitagxm.h>
#include <vitagxm/vitagxm_2d.h>

#include "dsp.h"
#include "audio.h"
#include "rtlsdr_vita.h"
#include "rtlv_shared.h"
#include "ui.h"

#define APP_DIR "ux0:data/rtlsdr-vita"
#define APP_LOG APP_DIR "/app.log"
#define HOST_HELPER_DATA "ux0:data/rtlsdr-vita/rtlsdr_host.skprx"
#define HOST_HELPER_APP "ux0:app/RTLV00002/rtlsdr_host.skprx"

#define RTLV_TEST_PATTERN_BASELINE 0

static FILE *g_log;
static uint8_t g_iq[DSP_FFT_SIZE * 2u] __attribute__((aligned(64)));
static DspSpectrum g_spectrum;
static SceUID g_shared_uid = -1;
static SceUID g_host_module = -1;
static RtlvControl *g_ctrl;
static RtlvRingSlot *g_ring;
static int g_live_mode;
static uint32_t g_last_sample_seq;
static uint32_t g_live_reads;
static uint32_t g_live_rate;
static int g_rf_live;

/* Write one diagnostic line to the app log on the memory card. */
static void logLine(const char *category, const char *fmt, ...)
{
    char body[320];
    char line[360];
    va_list ap;

    va_start(ap, fmt);
    vsnprintf(body, sizeof(body), fmt, ap);
    va_end(ap);
    snprintf(line, sizeof(line), "%s %s", category, body);
    if (g_log) {
        fputs(line, g_log);
        fputc('\n', g_log);
        fflush(g_log);
    }
}

/* Log VGXM memory statistics with a caller-supplied phase label. */
static void logMemory(const VgxmStats *st, const char *when)
{
    SceKernelFreeMemorySizeInfo fm;
    int rc;

    memset(&fm, 0, sizeof(fm));
    fm.size = sizeof(fm);
    rc = sceKernelGetFreeMemorySize(&fm);
    logLine("[RAM-bound]",
             "bound=%s not-bound=outside-app/peak; free_user=%d free_cdram=%d free_phycont=%d free_rc=0x%08X pool_cdram=%u/%u pool_lpddr=%u/%u",
             when, fm.size_user, fm.size_cdram, fm.size_phycont, (unsigned)rc,
             (unsigned)st->cdram_used_bytes, (unsigned)st->cdram_total_bytes,
             (unsigned)st->lpddr_used_bytes, (unsigned)st->lpddr_total_bytes);
}

/* Read and log the four CPU/GPU/bus/XBAR clock frequencies. */
static void requestClocks(void)
{
    logLine("[CPU-bound]",
             "bound=clock readback only not-bound=not-under-load; arm=%d gpu=%d bus=%d xbar=%d",
             scePowerGetArmClockFrequency(), scePowerGetGpuClockFrequency(),
             scePowerGetBusClockFrequency(), scePowerGetGpuXbarClockFrequency());
    /* Do not call scePowerSet* from this process. Explicit GPU/BUS clock calls
     * preceded a console crash during safety testing. Clocks stay under the
     * system/PSVshell profile control; this app only reports their state. */
}

/* Load the on-demand helper, allocate the shared pages and bind the control ABI. */
static int liveStart(const AppSettings *settings)
{
    RtlvModuleArgs args;
    void *base = 0;
    int rc;

    g_shared_uid = sceKernelAllocMemBlock("rtlv_shared",
                                          SCE_KERNEL_MEMBLOCK_TYPE_USER_MAIN_RW,
                                          RTLV_SHARED_BYTES, 0);
    if (g_shared_uid < 0) {
        logLine("[RAM-bound]",
                 "bound=none not-bound=live ring; shared memblock alloc rc=0x%08X",
                 (unsigned)g_shared_uid);
        return -1;
    }
    rc = sceKernelGetMemBlockBase(g_shared_uid, &base);
    if (rc < 0 || !base) {
        logLine("[RAM-bound]",
                 "bound=none not-bound=live ring; shared memblock base rc=0x%08X", (unsigned)rc);
        return -1;
    }
    memset(base, 0, RTLV_SHARED_BYTES);
    g_ctrl = (RtlvControl *)base;
    g_ring = (RtlvRingSlot *)((uint8_t *)base + RTLV_RING_OFFSET);
    g_ctrl->magic = RTLV_CONTROL_MAGIC;
    g_ctrl->version = RTLV_SHARED_VERSION;
    g_ctrl->requested_generation = 1u;
    g_ctrl->desired_sample_rate_hz = settings->sample_rate_hz;
    g_ctrl->desired_center_hz = settings->center_hz;
    g_ctrl->desired_gain_tenth_db = -1;
    g_ctrl->desired_ppm = settings->ppm;

    memset(&args, 0, sizeof(args));
    args.magic = RTLV_ARGS_MAGIC;
    args.version = RTLV_SHARED_VERSION;
    args.pid = (uint32_t)sceKernelGetCurrentProcess();
    args.ring_addr = (uint32_t)(uintptr_t)g_ring;
    args.control_addr = (uint32_t)(uintptr_t)g_ctrl;
    args.ring_slots = RTLV_RING_SLOTS;

    g_host_module = taiLoadStartKernelModule(HOST_HELPER_DATA, sizeof(args), &args, 0);
    if (g_host_module < 0)
        g_host_module = taiLoadStartKernelModule(HOST_HELPER_APP, sizeof(args), &args, 0);
    logLine("[bandwidth-bound]",
             "bound=host helper load only not-bound=bulk stream; taiLoadStartKernelModule rc=0x%08X ring=%08X control=%08X",
             (unsigned)g_host_module, (unsigned)args.ring_addr, (unsigned)args.control_addr);
    if (g_host_module < 0) {
        logLine("[bandwidth-bound]",
                 "bound=none not-bound=USB stream; live helper unavailable, using synthetic IQ");
        return -1;
    }
    g_live_mode = 1;
    return 0;
}

/* Copy the newest validated sample slot into the FFT capture buffer. */
static int liveReadLatest(void)
{
    uint32_t best_seq = g_last_sample_seq;
    int best = -1, i;
    uint32_t seq0, seq1;
    RtlvSlotHeader h;
    const uint32_t need = DSP_FFT_SIZE * 2u;

    for (i = 0; i < (int)RTLV_RING_SLOTS; i++) {
        uint32_t s = __atomic_load_n(&g_ring[i].header.seq, __ATOMIC_ACQUIRE);
        if (s > best_seq) {
            best_seq = s;
            best = i;
        }
    }
    if (best < 0)
        return 0;
    seq0 = __atomic_load_n(&g_ring[best].header.seq, __ATOMIC_ACQUIRE);
    memcpy(&h, (const void *)&g_ring[best].header, sizeof(h));
    if (seq0 == 0u || h.seq != seq0 || h.bytes < need || h.bytes > RTLV_SAMPLE_BYTES)
        return 0;
    memcpy(g_iq, g_ring[best].data + (h.bytes - need), need);
    __atomic_thread_fence(__ATOMIC_ACQUIRE);
    seq1 = __atomic_load_n(&g_ring[best].header.seq, __ATOMIC_ACQUIRE);
    if (seq1 != seq0)
        return 0;
    g_last_sample_seq = seq0;
    g_live_reads++;
    g_live_rate = h.sample_rate_hz;
    return 1;
}

/* Run app startup, the 30 FPS live/demo UI loop and orderly shutdown. */
int main(int argc, char **argv)
{
    VgxmDesc desc;
    VgxmClear clear;
    VgxmStats stats;
    AppSettings settings;
    SceCtrlData pad;
    SceKernelSystemSwVersion ver;
    int model;
    uint32_t changed = 0;
    uint32_t pending_hw = 0;
    uint64_t pending_hw_since = 0;
    uint32_t hw_applies = 0;
    uint32_t live_seq = 0;
    uint32_t live_bw = 0;
    int have_live = 0;
    uint32_t last_usb_session = 0;
    int last_helper_state = -1;
    uint32_t prev_buttons_all = 0;
    int audio_ok = 0;
    int audio_on = 1;
    int audio_mode_applied = -1;
    uint32_t frame = 0;
    uint64_t prev_us;
    double dt_accum = 0.0;
    double work_accum = 0.0;
    double dt_cost_accum = 0.0;
    uint32_t window_frames = 0;
    float fps = 0.0f, work_ms = 0.0f;
    int rc, running = 1;
    int exit_code = 0;
    int start_warned = 0;

    (void)argc;
    (void)argv;
    sceIoMkdir(APP_DIR, 0777);
    g_log = fopen(APP_LOG, "w");
    logLine("[CPU-bound]",
             "bound=app startup not-bound=USB/live RF; native-GXM spectrum app");

    memset(&ver, 0, sizeof(ver));
    ver.size = sizeof(ver);
    if (sceKernelGetSystemSwVersion(&ver) == 0)
        logLine("[CPU-bound]",
                 "bound=boot info only not-bound=USB/live RF; fw=%s raw=0x%08X",
                 ver.versionString, (unsigned)ver.version);
    model = sceKernelGetModel();
    logLine("[CPU-bound]",
             "bound=boot info only not-bound=USB/live RF; model=0x%08X", (unsigned)model);
    requestClocks();

    dspInit();
    uiSettingsDefaults(&settings);
    if (liveStart(&settings) == 0)
        logLine("[bandwidth-bound]",
                 "bound=USB helper loaded not-bound=RF/tuner; live ring ready, waiting for first buffer");
    else
        logLine("[CPU-bound]",
                 "bound=synthetic demo not-bound=USB/live RF; live helper unavailable");
    if (g_live_mode) {
#if RTLV_TEST_PATTERN_BASELINE
        logLine("[bandwidth-bound]",
                 "bound=reliable test-pattern baseline not-bound=R820T2 tuning; tuner init skipped to validate SceUsbd ring");
#else
        int trc;
        sdrVitaAttach(g_ctrl);
        trc = sdrVitaWaitReady(2500);
        if (trc == 0) {
            trc = sdrVitaInitRf(settings.center_hz, -1, settings.ppm);
            if (trc == 0)
                g_rf_live = 1;
            logLine("[bandwidth-bound]",
                     "bound=R820T2 I2C/IF/calibration/tune not-bound=RF quality; init rc=0x%08X center=%u ppm=%d",
                     (unsigned)trc, (unsigned)settings.center_hz, settings.ppm);
        } else {
            logLine("[bandwidth-bound]",
                     "bound=none not-bound=R820T2 tuning; live helper did not report ready rc=0x%08X",
                     (unsigned)trc);
        }
#endif
    }
    if (g_live_mode && g_ctrl) {
        last_usb_session = __atomic_load_n(&g_ctrl->status.usb_session, __ATOMIC_ACQUIRE);
        last_helper_state = __atomic_load_n(&g_ctrl->status.state, __ATOMIC_ACQUIRE);
    }
    if (g_live_mode && g_ring) {
        rc = audioInit(g_ring, RTLV_RING_SLOTS, &g_ctrl->status);
        audio_ok = (rc >= 0);
        logLine("[CPU-bound]",
                 "bound=audio output init not-bound=FFT; sceAudioOut port/thread rc=%d (SQUARE toggles audio; FM 88-108 MHz, AM elsewhere)",
                 rc);
    }
    rc = sceCtrlSetSamplingMode(SCE_CTRL_MODE_DIGITAL);
    if (rc < 0) {
        logLine("[CPU-bound]",
                 "bound=none not-bound=input; ctrl sampling rc=0x%08X", (unsigned)rc);
    }

    vgxm_desc_defaults(&desc);
    desc.cdram_pool_bytes = 24u * 1024u * 1024u;
    desc.lpddr_pool_bytes = 8u * 1024u * 1024u;
    desc.param_buffer_bytes = 2u * 1024u * 1024u;
    desc.transient_bytes_per_slot = 1024u * 1024u;
    desc.vertex_ring_bytes = 1024u * 1024u;
    desc.fragment_ring_bytes = 512u * 1024u;
    desc.patcher_buffer_bytes = 512u * 1024u;
    desc.scenes_per_frame = 1u;
    desc.msaa = SCE_GXM_MULTISAMPLE_NONE;
    desc.vsync = false; /* main loop enforces the 30 FPS cap with two vblanks */
    rc = (int)vgxm_init(&desc);
    logLine("[GPU-bound]",
             "bound=native GXM 2D only not-bound=GPU throughput/other apps; vgxm_init=%d cdram_pool=24MiB lpddr_pool=8MiB",
             rc);
    if (rc != VGXM_OK) {
        exit_code = 1;
        goto out;
    }
    rc = (int)vgxm_2d_init();
    logLine("[GPU-bound]",
             "bound=prebaked 2D GXP shaders not-bound=GPU throughput; vgxm_2d_init=%d (no runtime libshacccg)",
             rc);
    if (rc != VGXM_OK) {
        exit_code = 1;
        goto out_gxm;
    }
    vgxm_get_stats(&stats);
    logMemory(&stats, "after-init");

    prev_us = sceKernelGetProcessTimeWide();
    while (running) {
        uint64_t t0, t1, t2;
        float dt_ms;
        int pre_gain_index, pre_ppm;

        if (frame > 0u) {
            /* Two vblanks at 59.94 Hz give a locked 29.97 FPS, reported as 30. */
            sceDisplayWaitVblankStartMulti(2);
        }
        t0 = sceKernelGetProcessTimeWide();
        dt_ms = (float)(t0 - prev_us) * 0.001f;
        prev_us = t0;
        if (dt_ms < 0.0f)
            dt_ms = 0.0f;
        if (dt_ms > 250.0f)
            dt_ms = 250.0f;
        if (g_live_mode && g_ctrl) {
            uint32_t sess = __atomic_load_n(&g_ctrl->status.usb_session, __ATOMIC_ACQUIRE);
            int hs = __atomic_load_n(&g_ctrl->status.state, __ATOMIC_ACQUIRE);
            if (hs != last_helper_state) {
                last_helper_state = hs;
                logLine("[bandwidth-bound]",
                         "bound=helper state change not-bound=render; state=%d usb_session=%u",
                         hs, (unsigned)sess);
            }
            if (sess != 0u && sess != last_usb_session) {
                int trc;
                last_usb_session = sess;
                g_last_sample_seq = 0;
                pending_hw = 0;
                g_rf_live = 0;
                logLine("[bandwidth-bound]",
                         "bound=USB reattach detected not-bound=render; session=%u, reinitializing R820T2",
                         (unsigned)sess);
                trc = sdrVitaWaitReady(2500);
                if (trc == 0)
                    trc = sdrVitaInitRf(settings.center_hz, -1, settings.ppm);
                if (trc == 0)
                    g_rf_live = 1;
                logLine("[bandwidth-bound]",
                         "bound=reconnect tuner init not-bound=render; session=%u rc=0x%08X center=%u ppm=%d",
                         (unsigned)sess, (unsigned)trc,
                         (unsigned)settings.center_hz, settings.ppm);
            }
        }

        memset(&pad, 0, sizeof(pad));
        sceCtrlPeekBufferPositive(0, &pad, 1);
        {
            uint32_t pressed_all = pad.buttons & ~prev_buttons_all;
            prev_buttons_all = pad.buttons;
            if (g_rf_live && audio_ok && !uiFrequencyEditorActive() &&
                (pressed_all & SCE_CTRL_SQUARE)) {
                audio_on = !audio_on;
                logLine("[CPU-bound]",
                         "bound=audio toggle button not-bound=render; enabled=%d center=%u",
                         audio_on, (unsigned)settings.center_hz);
            }
        }
        if (pad.buttons & SCE_CTRL_START) {
            if (!g_live_mode) {
                running = 0;
                break;
            }
            if (!start_warned) {
                start_warned = 1;
                logLine("[RAM-bound]",
                         "bound=START exit disabled in live mode not-bound=system exit; use the PS button to exit the app");
            }
        }
        pre_gain_index = settings.gain_index;
        pre_ppm = settings.ppm;
        changed = 0;
        if (!uiFrequencyEditorUpdate(pad.buttons, &settings, &changed))
            uiHandleButtons(&settings, pad.buttons, dt_ms, &changed);
        if (g_live_mode) {
            settings.sample_rate_hz = g_live_rate ? g_live_rate : 1024000u;
            /* Manual gain stays UI-locked. Center and PPM use the verified
             * start_stream handshake. */
            settings.gain_index = pre_gain_index;
        }
        if (g_live_mode && (changed & (1u << CTRL_CENTER))) {
            logLine("[CPU-bound]",
                     "bound=input edge not-bound=hardware tune; buttons=0x%08X changed=0x%08X center=%u",
                     (unsigned)pad.buttons, (unsigned)changed,
                     (unsigned)settings.center_hz);
        }
        if (g_rf_live && changed) {
            uint32_t hwmask = changed & ((1u << CTRL_CENTER) |
                                         (1u << CTRL_PPM));
            if (hwmask) {
                pending_hw |= hwmask;
                pending_hw_since = sceKernelGetProcessTimeWide();
            }
        }
        if (g_rf_live && pending_hw &&
            (sceKernelGetProcessTimeWide() - pending_hw_since) >= 250000u) {
            int hrc = 0;
            uint64_t hstart = sceKernelGetProcessTimeWide();
            if (pending_hw & (1u << CTRL_PPM)) {
                int prc = sdrVitaSetPpm(settings.ppm);
                hrc |= prc;
                if (prc < 0)
                    settings.ppm = pre_ppm;
            }
            if (pending_hw & (1u << CTRL_CENTER))
                hrc |= sdrVitaTune(settings.center_hz);
            logLine("[bandwidth-bound]",
                     "bound=serialized tuning RPC not-bound=steady streaming; mask=0x%X rc=0x%08X ms=%llu center=%u ppm=%d",
                     (unsigned)pending_hw, (unsigned)hrc,
                     (unsigned long long)((sceKernelGetProcessTimeWide() - hstart) / 1000u),
                     (unsigned)settings.center_hz, settings.ppm);
            if (hrc != 0)
                settings.center_hz = sdrVitaCenterHz();
            pending_hw = 0;
            hw_applies++;
        }
        if (audio_ok) {
            int wanted_mode = (g_rf_live && audio_on) ?
                              audioModeForCenter(settings.center_hz) : RTLV_AUDIO_OFF;
            if (wanted_mode != audio_mode_applied) {
                int arc = audioSetMode(wanted_mode);
                logLine("[CPU-bound]",
                         "bound=audio auto demod not-bound=render; mode=%s center=%u rc=0x%08X",
                         audioModeName(wanted_mode),
                         (unsigned)settings.center_hz, (unsigned)arc);
                if (arc == 0)
                    audio_mode_applied = wanted_mode;
            }
        }

        have_live = 0;
        if (g_live_mode) {
            live_seq = __atomic_load_n(&g_ctrl->status.published_seq, __ATOMIC_ACQUIRE);
            have_live = liveReadLatest();
        }
        if (have_live) {
            dspIqToSpectrum(g_iq, &g_spectrum);
        } else if (!g_live_mode) {
            dspDemoIq(g_iq, frame);
            dspIqToSpectrum(g_iq, &g_spectrum);
        } else {
            /* Never draw the synthetic multi-tone demo behind a LIVE label.
             * With no live slot, show a flat floor. */
            memset(g_iq, 0, sizeof(g_iq));
            dspIqToSpectrum(g_iq, &g_spectrum);
        }

        vgxm_begin_frame();
        memset(&clear, 0, sizeof(clear));
        clear.clear_color = true;
        clear.r = 0.027f;
        clear.g = 0.047f;
        clear.b = 0.086f;
        clear.a = 1.0f;
        vgxm_begin_pass(0, &clear);
        vgxm_2d_begin();
        live_bw = g_rf_live ? audioBandwidthHz(audioModeForCenter(settings.center_hz)) : 0u;
        if (have_live && g_rf_live) {
            static char live_status[80];
            snprintf(live_status, sizeof(live_status),
                     "R820T2 %u.%03u MHZ - RF LIVE | AUDIO %s",
                     (unsigned)(settings.center_hz / 1000000u),
                     (unsigned)((settings.center_hz / 1000u) % 1000u),
                     audioModeName(audioGetMode()));
            uiDraw(&g_spectrum, &settings, "LIVE", live_status, fps, work_ms, live_bw);
        } else if (have_live) {
            static char live_status[64];
            snprintf(live_status, sizeof(live_status),
                     "USB HS - TEST PATTERN %u.%03u MSPS",
                     (unsigned)(g_live_rate / 1000000u),
                     (unsigned)((g_live_rate / 1000u) % 1000u));
            uiDraw(&g_spectrum, &settings, "LIVE", live_status, fps, work_ms, 0u);
        }
        else if (g_live_mode) {
            int hs = __atomic_load_n(&g_ctrl->status.state, __ATOMIC_ACQUIRE);
            if (hs == 2)
                uiDraw(&g_spectrum, &settings, "LIVE", "USB DISCONNECTED - WAITING FOR REATTACH", fps, work_ms, 0u);
            else
                uiDraw(&g_spectrum, &settings, "LIVE", "USB WAITING FOR RING", fps, work_ms, 0u);
        }
        else
            uiDraw(&g_spectrum, &settings, "DEMO", "NO USB - SYNTHETIC IQ", fps, work_ms, 0u);
        uiFrequencyEditorDraw(&settings);
        vgxm_2d_end();
        vgxm_end_pass();
        vgxm_end_frame();
        vgxm_get_stats(&stats);

        t1 = sceKernelGetProcessTimeWide();
        t2 = sceKernelGetProcessTimeWide();
        dt_cost_accum += (double)(t2 - t1);
        dt_accum += (double)dt_ms;
        work_accum += (double)stats.frame_cpu_ms;
        window_frames++;
        if (window_frames >= 30u) {
            double avg_dt = dt_accum / (double)window_frames;
            double avg_work = work_accum / (double)window_frames;
            if (avg_dt > 0.001)
                fps = (float)(1000.0 / avg_dt);
            work_ms = (float)avg_work;
            logLine("[CPU-bound]",
                     "bound=GXM/FFT submission not-bound=GPU completion/bandwidth; fps=%.2f work_ms=%.2f frames=%u",
                     fps, work_ms, window_frames);
            logLine("[GPU-bound]",
                     "bound=GXM scenes not-bound=GPU throughput/profile; draws=%u vertices=%u end_scene_ms=%.2f display_errors=%u",
                     (unsigned)stats.draws, (unsigned)stats.vertices,
                     stats.end_scene_ms, (unsigned)stats.display_errors);
            logMemory(&stats, "periodic");
            logLine("[CPU-bound]",
                     "bound=time readback not-bound=timers/physics; delta_time_avg_us=%.3f (budget negligible)",
                     dt_cost_accum / (double)window_frames);
            if (g_live_mode) {
                logLine("[bandwidth-bound]",
                         "bound=USB ring not-bound=RF quality; rf_live=%d published_seq=%u samples_seen=%u actual_rate_hz=%u live_reads=%u hw_applies=%u helper_ticks=%u xfer_err=%u inflight=%u last_rc=0x%08X last_count=%d done_write=%u",
                         g_rf_live,
                         (unsigned)live_seq, (unsigned)g_last_sample_seq,
                         (unsigned)g_live_rate, (unsigned)g_live_reads,
                         (unsigned)hw_applies,
                         (unsigned)g_ctrl->status.dbg_worker_ticks,
                         (unsigned)g_ctrl->status.dbg_xfer_err,
                         (unsigned)g_ctrl->status.dbg_inflight,
                         (unsigned)g_ctrl->status.dbg_last_result,
                         g_ctrl->status.dbg_last_count,
                         (unsigned)g_ctrl->status.dbg_done_write);
                if (audio_ok) {
                    uint32_t ab = 0;
                    int32_t arc = 0;
                    uint32_t rms = 0, peak = 0;
                    audioGetStats(&ab, &arc, &rms, &peak);
                    logLine("[CPU-bound]",
                             "bound=audio worker not-bound=render; mode=%s blocks_sent=%u last_output_rc=0x%08X rms=%u peak=%u",
                             audioModeName(audioGetMode()),
                             (unsigned)ab, (unsigned)arc,
                             (unsigned)rms, (unsigned)peak);
                }
            }
            dt_accum = 0.0;
            work_accum = 0.0;
            dt_cost_accum = 0.0;
            window_frames = 0;
            vgxm_get_stats(&stats);
        }
        frame++;
    }

    vgxm_get_stats(&stats);
    logMemory(&stats, "exit");
    logLine("[CPU-bound]",
             "bound=clean exit not-bound=GPU/other; frames=%u", (unsigned)frame);

    vgxm_wait_idle();
    vgxm_2d_shutdown();
out_gxm:
    vgxm_shutdown();
out:
    audioShutdown();
    if (g_live_mode) {
        int stop_rc = sdrVitaStopStream();
        logLine("[bandwidth-bound]",
                 "bound=clean stop request not-bound=forced exit; rc=0x%08X (stream stopped; helper remains resident until reboot)",
                 (unsigned)stop_rc);
        sceKernelDelayThread(100000);
    }
    if (g_log)
        fclose(g_log);
    sceKernelExitProcess((SceUInt)exit_code);
    return exit_code;
}
