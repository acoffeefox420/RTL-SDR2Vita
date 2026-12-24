#include "dsp.h"

#include <math.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

static float s_window[DSP_FFT_SIZE];
static float s_cos[DSP_FFT_SIZE / 2];
static float s_sin[DSP_FFT_SIZE / 2];
static uint16_t s_bitrev[DSP_FFT_SIZE];
static float s_re[DSP_FFT_SIZE];
static float s_im[DSP_FFT_SIZE];
static float s_window_sum;
static int s_ready;
static float s_smooth_db[DSP_PLOT_COLS];
static int s_smooth_ready;
static uint32_t s_rng = 0x7A5B1D39u;

/* Advance the xorshift32 PRNG used by the synthetic demo IQ generator. */
static uint32_t nextRand(void)
{
    uint32_t x = s_rng;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    s_rng = x;
    return x;
}

/* Return the next PRNG value as a float in the range -1 to 1. */
static float randUnit(void)
{
    return ((float)(nextRand() >> 8) / 16777215.0f) * 2.0f - 1.0f;
}

/* Return the base-2 logarithm of a power-of-two unsigned integer. */
static int log2U32(uint32_t n)
{
    int bits = 0;
    while (n > 1u) {
        n >>= 1;
        bits++;
    }
    return bits;
}

/* Precompute the Hann window, bit-reversal table and FFT twiddle tables once. */
void dspInit(void)
{
    int i, bits;

    if (s_ready)
        return;
    bits = log2U32(DSP_FFT_SIZE);
    for (i = 0; i < (int)DSP_FFT_SIZE; i++) {
        s_window[i] = 0.5f - 0.5f * cosf((2.0f * (float)M_PI * (float)i) /
                                        (float)(DSP_FFT_SIZE - 1u));
        s_bitrev[i] = 0;
        for (int b = 0; b < bits; b++) {
            if (i & (1 << b))
                s_bitrev[i] |= (uint16_t)(1u << (bits - 1 - b));
        }
    }
    s_window_sum = 0.0f;
    for (i = 0; i < (int)DSP_FFT_SIZE; i++)
        s_window_sum += s_window[i];
    for (i = 0; i < (int)(DSP_FFT_SIZE / 2u); i++) {
        float a = -2.0f * (float)M_PI * (float)i / (float)DSP_FFT_SIZE;
        s_cos[i] = cosf(a);
        s_sin[i] = sinf(a);
    }
    s_ready = 1;
}

/* Invalidate the per-column temporal smoothing state. */
void dspResetSmoothing(void)
{
    s_smooth_ready = 0;
}

/* Run an in-place radix-2 FFT over the precomputed windowed complex buffer. */
static void fftRadix2Inplace(void)
{
    int i, j, len;

    for (i = 0; i < (int)DSP_FFT_SIZE; i++) {
        j = s_bitrev[i];
        if (i < j) {
            float tr = s_re[i], ti = s_im[i];
            s_re[i] = s_re[j];
            s_im[i] = s_im[j];
            s_re[j] = tr;
            s_im[j] = ti;
        }
    }
    for (len = 2; len <= (int)DSP_FFT_SIZE; len <<= 1) {
        int half = len >> 1;
        int step = (int)DSP_FFT_SIZE / len;
        for (i = 0; i < (int)DSP_FFT_SIZE; i += len) {
            for (j = 0; j < half; j++) {
                float wr = s_cos[j * step];
                float wi = s_sin[j * step];
                int a = i + j;
                int b = a + half;
                float vr = s_re[b] * wr - s_im[b] * wi;
                float vi = s_re[b] * wi + s_im[b] * wr;
                s_re[b] = s_re[a] - vr;
                s_im[b] = s_im[a] - vi;
                s_re[a] += vr;
                s_im[a] += vi;
            }
        }
    }
}

/* Convert interleaved unsigned 8-bit IQ into the smoothed 432-column spectrum. */
void dspIqToSpectrum(const uint8_t *iq_bytes, DspSpectrum *out)
{
    int i;
    float mean_i = 0.0f, mean_q = 0.0f;
    float scale = 1.0f / (s_window_sum * s_window_sum);
    float peak_power = 0.0f;
    double sum_db = 0.0;
    int cols = (int)DSP_PLOT_COLS;
    float col_power[DSP_PLOT_COLS];
    int col_count[DSP_PLOT_COLS];

    if (!s_ready)
        dspInit();
    for (i = 0; i < (int)DSP_FFT_SIZE; i++) {
        mean_i += (float)iq_bytes[2 * i];
        mean_q += (float)iq_bytes[2 * i + 1];
    }
    mean_i /= (float)DSP_FFT_SIZE;
    mean_q /= (float)DSP_FFT_SIZE;
    for (i = 0; i < (int)DSP_FFT_SIZE; i++) {
        float x = ((float)iq_bytes[2 * i] - mean_i) / 127.5f;
        float y = ((float)iq_bytes[2 * i + 1] - mean_q) / 127.5f;
        s_re[i] = x * s_window[i];
        s_im[i] = y * s_window[i];
    }
    fftRadix2Inplace();

    for (i = 0; i < cols; i++) {
        col_power[i] = 0.0f;
        col_count[i] = 0;
    }

    for (i = 0; i < (int)DSP_FFT_SIZE; i++) {
        /* Put -fs/2 at the left edge and +fs/2 at the right edge. */
        int src = (i + (int)DSP_FFT_SIZE / 2) & ((int)DSP_FFT_SIZE - 1);
        float p = s_re[src] * s_re[src] + s_im[src] * s_im[src];
        float db = 10.0f * log10f(p * scale + 1.0e-14f);
        int col = (i * cols) / (int)DSP_FFT_SIZE;
        col_power[col] += p;
        col_count[col]++;
        if (p > peak_power)
            peak_power = p;
        sum_db += (double)db;
    }

    /* Each display column averages the power of its 4–5 FFT bins. Taking a
     * single strongest bin (the old behaviour) made Gaussian noise jump by
     * 10+ dB every frame. Then apply a short asymmetric time average: rise
     * quickly on a new carrier, fall slowly so a signal does not vanish on
     * the next noisy update. */
    for (i = 0; i < cols; i++) {
        float avg = col_power[i] / (float)(col_count[i] > 0 ? col_count[i] : 1);
        float db = 10.0f * log10f(avg * scale + 1.0e-14f);
        if (!s_smooth_ready) {
            s_smooth_db[i] = db;
        } else {
            float alpha = db > s_smooth_db[i] ? 0.35f : 0.10f;
            s_smooth_db[i] += (db - s_smooth_db[i]) * alpha;
        }
        out->column_db[i] = s_smooth_db[i];
    }
    s_smooth_ready = 1;

    /* Raw peak/mean remain uncalibrated diagnostics for the tests and UI
     * squelch threshold; the displayed columns are the smoothed values. */
    out->peak_db = 10.0f * log10f(peak_power * scale + 1.0e-14f);
    out->mean_db = (float)(sum_db / (double)DSP_FFT_SIZE);
}

/* Generate deterministic synthetic IQ with tones and noise for demo mode. */
void dspDemoIq(uint8_t *iq_bytes, uint32_t frame)
{
    int i;
    /* Three stable tones plus deterministic broadband noise. Frequencies are
     * cycles/sample: +0.173 (strong), -0.287 (medium), +0.061 (weak). */
    const float f1 = 0.173f, f2 = -0.287f, f3 = 0.061f;
    float pbase = (float)(frame & 127u) * (2.0f * (float)M_PI / 128.0f);

    for (i = 0; i < (int)DSP_FFT_SIZE; i++) {
        float re = 0.37f * cosf(pbase + 2.0f * (float)M_PI * f1 * (float)i) +
                   0.19f * cosf(pbase + 2.0f * (float)M_PI * f2 * (float)i) +
                   0.09f * cosf(pbase + 2.0f * (float)M_PI * f3 * (float)i);
        float im = 0.37f * sinf(pbase + 2.0f * (float)M_PI * f1 * (float)i) +
                   0.19f * sinf(pbase + 2.0f * (float)M_PI * f2 * (float)i) +
                   0.09f * sinf(pbase + 2.0f * (float)M_PI * f3 * (float)i);
        re += 0.030f * (randUnit() + randUnit());
        im += 0.030f * (randUnit() + randUnit());
        {
            int vi = (int)(127.5f + re * 127.5f + 0.5f);
            int vq = (int)(127.5f + im * 127.5f + 0.5f);
            if (vi < 0) vi = 0;
            if (vi > 255) vi = 255;
            if (vq < 0) vq = 0;
            if (vq > 255) vq = 255;
            iq_bytes[2 * i] = (uint8_t)vi;
            iq_bytes[2 * i + 1] = (uint8_t)vq;
        }
    }
}
