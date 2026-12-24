/*
 * RTL-SDR Vita audio demodulator / SceAudioOut worker.
 *
 * IQ source: the newest-user ring in rtlv_shared.h. This worker consumes every
 * new 16 KiB slot sequentially (the render thread only reads the newest slot
 * for the FFT). 1.024 MS/s -> 128 kS/s polyphase FIR -> FM discriminator or
 * AM envelope detector -> 48 kHz SceAudioOut (mono duplicated to stereo).
 */

#include "audio.h"

#include <psp2/audioout.h>
#include <psp2/kernel/threadmgr.h>

#include <math.h>
#include <stdint.h>
#include <string.h>

#define AUDIO_RATE 48000u
#define AUDIO_BLOCK 1024u
#define IQ_DECIM 8u
#define IQ_RATE (1024000u / IQ_DECIM)
#define FIR_TAPS 31u
#define STAGE_CAP (AUDIO_BLOCK * 8u)
#define PI_F 3.14159265358979323846f

static RtlvRingSlot *s_ring;
static uint32_t s_slots;
static volatile RtlvStatus *s_status;
static volatile int s_mode;
static volatile int s_quit;
static SceUID s_thread = -1;
static int s_port = -1;
static int s_ready;
static int s_last_output_rc;
static volatile uint32_t s_blocks_sent;
static volatile uint32_t s_last_rms;
static volatile uint32_t s_last_peak;
static float s_fir[FIR_TAPS];
static float s_am_b0, s_am_b1, s_am_b2, s_am_a1, s_am_a2;

static int16_t s_stage[STAGE_CAP];
static uint32_t s_stage_count;
static int16_t s_stereo[AUDIO_BLOCK * 2u];
static uint8_t s_slot_buf[RTLV_SAMPLE_BYTES];

typedef struct {
    float hi[FIR_TAPS], hq[FIR_TAPS];
    int hpos;
    unsigned phase;
    float prev_i, prev_q;
    int have_prev;
    float deemph_prev, dc_prev, dc_out;
    float box[4];
    int box_pos;
    float box_sum;
    uint32_t rphase;
    float ami1, ami2, amyi1, amyi2;
    float amq1, amq2, amyq1, amyq2;
    float env_lp, env_prev, env_hp;
    float am_audio;
} DemodState;

static DemodState s_demod;

/* Drop queued PCM after an audio mode or USB session change. */
static void stageClear(void)
{
    s_stage_count = 0;
}

/* Clamp one demodulated float and append it to the int16 audio staging queue. */
static void stagePush(float v)
{
    int32_t x;
    if (v > 1.0f)
        v = 1.0f;
    if (v < -1.0f)
        v = -1.0f;
    x = (int32_t)(v * 30000.0f);
    if (s_stage_count < STAGE_CAP)
        s_stage[s_stage_count++] = (int16_t)x;
}

/* Build normalized Hamming-windowed sinc taps for channel low-pass decimation. */
static void makeFir(float *h, unsigned n, float cutoff_per_sample)
{
    double sum = 0.0;
    int mid = (int)n / 2;
    unsigned i;
    for (i = 0; i < n; i++) {
        int k = (int)i - mid;
        double s;
        double w;
        if (k == 0)
            s = 2.0 * cutoff_per_sample;
        else
            s = sin(2.0 * 3.141592653589793 * cutoff_per_sample * k) /
                (3.141592653589793 * k);
        w = 0.54 - 0.46 * cos(2.0 * 3.141592653589793 * i / (double)(n - 1));
        h[i] = (float)(s * w);
        sum += h[i];
    }
    for (i = 0; i < n; i++)
        h[i] = (float)(h[i] / sum);
}

/* Compute the 6 kHz biquad coefficients used by the AM I/Q channel filter. */
static void makeAmBiquad(void)
{
    const double fs = (double)IQ_RATE;
    const double fc = 6000.0;
    const double q = 0.7071067811865475;
    double w0 = 2.0 * 3.141592653589793 * fc / fs;
    double alpha = sin(w0) / (2.0 * q);
    double a0 = 1.0 + alpha;
    s_am_b0 = (float)((1.0 - cos(w0)) * 0.5 / a0);
    s_am_b1 = (float)((1.0 - cos(w0)) / a0);
    s_am_b2 = s_am_b0;
    s_am_a1 = (float)(-2.0 * cos(w0) / a0);
    s_am_a2 = (float)((1.0 - alpha) / a0);
}

/* Clear filter, discriminator, envelope and resampler state. */
static void demodReset(void)
{
    memset(&s_demod, 0, sizeof(s_demod));
    stageClear();
}

/* Copy the next sequential ring slot after last_seq if its header stays valid. */
static int findSlot(uint32_t last_seq, uint32_t *out_seq)
{
    uint32_t i, best = 0, best_seq = 0xFFFFFFFFu;
    for (i = 0; i < s_slots; i++) {
        uint32_t s = __atomic_load_n(&s_ring[i].header.seq, __ATOMIC_ACQUIRE);
        if (s != 0u && s > last_seq && s < best_seq) {
            best_seq = s;
            best = i;
        }
    }
    if (best_seq == 0xFFFFFFFFu)
        return 0;
    {
        uint32_t a = __atomic_load_n(&s_ring[best].header.seq, __ATOMIC_ACQUIRE);
        RtlvSlotHeader h;
        memcpy(&h, (const void *)&s_ring[best].header, sizeof(h));
        if (a == 0u || h.seq != a || h.bytes != RTLV_SAMPLE_BYTES)
            return 0;
        memcpy(s_slot_buf, s_ring[best].data, RTLV_SAMPLE_BYTES);
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
        if (__atomic_load_n(&s_ring[best].header.seq, __ATOMIC_ACQUIRE) != a)
            return 0;
        *out_seq = a;
        return 1;
    }
}

/* Demodulate and rate-convert one 128 kS/s complex sample to 48 kHz audio. */
static void processDecimated(float i, float q, int mode)
{
    if (mode == RTLV_AUDIO_FM) {
        if (s_demod.have_prev) {
            float dot = i * s_demod.prev_i + q * s_demod.prev_q;
            float cross = q * s_demod.prev_i - i * s_demod.prev_q;
            float mag2 = i * i + q * q + 1.0e-12f;
            float angle = (mag2 > 1.0e-10f) ? atan2f(cross, dot) : 0.0f;
            float x = angle / PI_F;
            float hp, filtered;
            if (x > 1.0f) x = 1.0f;
            if (x < -1.0f) x = -1.0f;
            s_demod.deemph_prev += 0.0943f * (x - s_demod.deemph_prev);
            hp = s_demod.deemph_prev - s_demod.dc_prev + 0.999f * s_demod.dc_out;
            s_demod.dc_prev = s_demod.deemph_prev;
            s_demod.dc_out = hp;
            s_demod.box_sum -= s_demod.box[s_demod.box_pos];
            s_demod.box[s_demod.box_pos] = hp;
            s_demod.box_sum += hp;
            s_demod.box_pos = (s_demod.box_pos + 1) & 3;
            filtered = s_demod.box_sum * 0.25f;
            s_demod.rphase += AUDIO_RATE;
            while (s_demod.rphase >= IQ_RATE) {
                s_demod.rphase -= IQ_RATE;
                stagePush(filtered * 0.8f);
            }
        }
        s_demod.prev_i = i;
        s_demod.prev_q = q;
        s_demod.have_prev = 1;
    } else if (mode == RTLV_AUDIO_AM) {
        float yi = s_am_b0 * i + s_am_b1 * s_demod.ami1 + s_am_b2 * s_demod.ami2
                   - s_am_a1 * s_demod.amyi1 - s_am_a2 * s_demod.amyi2;
        float yq = s_am_b0 * q + s_am_b1 * s_demod.amq1 + s_am_b2 * s_demod.amq2
                   - s_am_a1 * s_demod.amyq1 - s_am_a2 * s_demod.amyq2;
        float mag;
        s_demod.ami2 = s_demod.ami1;
        s_demod.ami1 = i;
        s_demod.amq2 = s_demod.amq1;
        s_demod.amq1 = q;
        s_demod.amyi2 = s_demod.amyi1;
        s_demod.amyi1 = yi;
        s_demod.amyq2 = s_demod.amyq1;
        s_demod.amyq1 = yq;
        mag = sqrtf(yi * yi + yq * yq);
        s_demod.env_lp += 0.12f * (mag - s_demod.env_lp);
        {
            float hp = s_demod.env_lp - s_demod.env_prev + 0.997f * s_demod.env_hp;
            s_demod.env_prev = s_demod.env_lp;
            s_demod.env_hp = hp;
            s_demod.am_audio += 0.16f * (hp - s_demod.am_audio);
        }
        s_demod.rphase += AUDIO_RATE;
        while (s_demod.rphase >= IQ_RATE) {
            s_demod.rphase -= IQ_RATE;
            stagePush(s_demod.am_audio * 5.0f);
        }
    }
}

/* Convert one full IQ slot and run the polyphase channel filter into decimated samples. */
static void processSlot(const uint8_t *buf, int mode)
{
    unsigned n;
    for (n = 0; n < RTLV_SAMPLE_BYTES / 2u; n++) {
        float x = ((float)buf[2u * n] - 127.5f) / 127.5f;
        float y = ((float)buf[2u * n + 1u] - 127.5f) / 127.5f;
        float yi = 0.0f, yq = 0.0f;
        s_demod.hi[s_demod.hpos] = x;
        s_demod.hq[s_demod.hpos] = y;
        s_demod.hpos++;
        if (s_demod.hpos >= (int)FIR_TAPS)
            s_demod.hpos = 0;
        s_demod.phase++;
        if (s_demod.phase < IQ_DECIM)
            continue;
        s_demod.phase = 0;
        for (unsigned k = 0; k < FIR_TAPS; k++) {
            int idx = s_demod.hpos - 1 - (int)k;
            if (idx < 0)
                idx += (int)FIR_TAPS;
            yi += s_fir[k] * s_demod.hi[idx];
            yq += s_fir[k] * s_demod.hq[idx];
        }
        processDecimated(yi, yq, mode);
    }
}

/* Consume new ring slots, stage PCM and block on the sceAudioOut port at 48 kHz. */
static int audioThread(SceSize args, void *argp)
{
    uint32_t last_session = 0xFFFFFFFFu;
    uint32_t last_seq = 0;
    int cur_mode = RTLV_AUDIO_OFF;
    (void)args;
    (void)argp;

    for (;;) {
        int mode;
        uint32_t session;
        if (__atomic_load_n(&s_quit, __ATOMIC_ACQUIRE))
            break;
        mode = __atomic_load_n(&s_mode, __ATOMIC_ACQUIRE);
        if (mode == RTLV_AUDIO_OFF) {
            cur_mode = mode;
            sceKernelDelayThread(5000);
            continue;
        }
        if (!s_ready || !s_ring || !s_status) {
            sceKernelDelayThread(5000);
            continue;
        }
        session = __atomic_load_n(&s_status->usb_session, __ATOMIC_ACQUIRE);
        if (mode != cur_mode || session != last_session) {
            cur_mode = mode;
            last_session = session;
            last_seq = 0;
            demodReset();
        }

        if (s_stage_count >= AUDIO_BLOCK) {
            unsigned i;
            uint64_t sum = 0;
            uint32_t peak = 0;
            for (i = 0; i < AUDIO_BLOCK; i++) {
                int16_t v = s_stage[i];
                int32_t av = v < 0 ? -(int32_t)v : (int32_t)v;
                sum += (uint64_t)av * (uint64_t)av;
                if ((uint32_t)av > peak)
                    peak = (uint32_t)av;
                s_stereo[2u * i] = v;
                s_stereo[2u * i + 1u] = v;
            }
            s_last_output_rc = sceAudioOutOutput(s_port, s_stereo);
            if (s_last_output_rc < 0) {
                sceKernelDelayThread(5000);
                continue;
            }
            s_last_rms = (uint32_t)sqrtf((float)sum / (float)AUDIO_BLOCK);
            s_last_peak = peak;
            __atomic_add_fetch(&s_blocks_sent, 1u, __ATOMIC_RELAXED);
            memmove(s_stage, s_stage + AUDIO_BLOCK,
                    (s_stage_count - AUDIO_BLOCK) * sizeof(int16_t));
            s_stage_count -= AUDIO_BLOCK;
            continue;
        }

        {
            uint32_t seq;
            if (findSlot(last_seq, &seq)) {
                processSlot(s_slot_buf, mode);
                last_seq = seq;
            } else {
                sceKernelDelayThread(1000);
            }
        }
    }
    return 0;
}

/* Open the stereo 48 kHz audio port and start the demodulator worker thread. */
int audioInit(RtlvRingSlot *ring, uint32_t slots, volatile RtlvStatus *status)
{
    int rc;
    s_ring = ring;
    s_slots = slots;
    s_status = status;
    s_mode = RTLV_AUDIO_OFF;
    s_quit = 0;
    s_ready = 0;
    s_blocks_sent = 0;
    s_last_output_rc = 0;
    s_last_rms = 0;
    s_last_peak = 0;
    makeFir(s_fir, FIR_TAPS, 50000.0f / 1024000.0f);
    makeAmBiquad();
    demodReset();
    s_port = sceAudioOutOpenPort(SCE_AUDIO_OUT_PORT_TYPE_MAIN,
                                 AUDIO_BLOCK, AUDIO_RATE,
                                 SCE_AUDIO_OUT_MODE_STEREO);
    if (s_port < 0)
        return s_port;
    s_thread = sceKernelCreateThread("rtlsdr_audio", audioThread,
                                     0x10000100, 0x10000, 0, 0, 0);
    if (s_thread < 0) {
        sceAudioOutReleasePort(s_port);
        s_port = -1;
        return (int)s_thread;
    }
    rc = sceKernelStartThread(s_thread, 0, 0);
    if (rc < 0) {
        s_thread = -1;
        return rc;
    }
    s_ready = 1;
    return s_port;
}

/* Signal the audio worker, join it and release the audio port. */
void audioShutdown(void)
{
    if (s_thread >= 0) {
        __atomic_store_n(&s_quit, 1, __ATOMIC_RELEASE);
        sceKernelWaitThreadEnd(s_thread, 0, 0);
        s_thread = -1;
    }
    if (s_port >= 0) {
        sceAudioOutReleasePort(s_port);
        s_port = -1;
    }
    s_ready = 0;
    s_mode = RTLV_AUDIO_OFF;
}

/* Set audio off, FM discriminator or AM envelope mode. */
int audioSetMode(int mode)
{
    if (mode < RTLV_AUDIO_OFF || mode > RTLV_AUDIO_AM)
        return -1;
    if (!s_ready)
        return -2;
    __atomic_store_n(&s_mode, mode, __ATOMIC_RELEASE);
    return 0;
}

/* Return the currently applied audio demodulation mode. */
int audioGetMode(void)
{
    return __atomic_load_n(&s_mode, __ATOMIC_ACQUIRE);
}

/* Return the short status label for an audio mode. */
const char *audioModeName(int mode)
{
    if (mode == RTLV_AUDIO_FM)
        return "FM";
    if (mode == RTLV_AUDIO_AM)
        return "AM";
    return "OFF";
}

/* Select FM for 88-108 MHz and AM for all other tuned frequencies. */
int audioModeForCenter(uint32_t center_hz)
{
    return (center_hz >= 88000000u && center_hz <= 108000000u) ?
           RTLV_AUDIO_FM : RTLV_AUDIO_AM;
}

/* Return the nominal tuned channel bandwidth for an audio mode. */
uint32_t audioBandwidthHz(int mode)
{
    if (mode == RTLV_AUDIO_FM)
        return 200000u;
    if (mode == RTLV_AUDIO_AM)
        return 12000u;
    return 0u;
}

/* Read block, result, RMS and peak diagnostics for the UI log. */
void audioGetStats(uint32_t *blocks_sent, int32_t *last_output_rc,
                     uint32_t *rms, uint32_t *peak)
{
    if (blocks_sent)
        *blocks_sent = __atomic_load_n(&s_blocks_sent, __ATOMIC_RELAXED);
    if (last_output_rc)
        *last_output_rc = s_last_output_rc;
    if (rms)
        *rms = s_last_rms;
    if (peak)
        *peak = s_last_peak;
}
