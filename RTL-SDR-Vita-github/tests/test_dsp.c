#include "dsp.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

/* Compute the FFT column index for a positive test-tone frequency. */
static float angleForColumn(int col)
{
    return (float)((col + 0.5) / (double)DSP_PLOT_COLS) - 0.5f;
}

/* Run the host-side DSP assertions and print the pass message. */
int main(void)
{
    static uint8_t iq[DSP_FFT_SIZE * 2];
    static DspSpectrum s;
    int i, frame;
    int failures = 0;

    dspInit();
    dspDemoIq(iq, 0);
    dspResetSmoothing();
    dspIqToSpectrum(iq, &s);
    printf("demo peak_db=%.2f mean_db=%.2f\n", s.peak_db, s.mean_db);
    if (!(s.peak_db > -40.0f && s.peak_db < 0.0f)) {
        puts("FAIL demo peak range");
        failures++;
    }
    if (!(s.mean_db > -120.0f && s.mean_db < s.peak_db)) {
        puts("FAIL demo mean range");
        failures++;
    }
    {
        int best = 0;
        for (i = 1; i < (int)DSP_PLOT_COLS; i++)
            if (s.column_db[i] > s.column_db[best])
                best = i;
        printf("demo strongest col=%d normalized_freq=%.4f (expected +0.173)\n",
               best, angleForColumn(best));
        if (fabsf(angleForColumn(best) - 0.173f) > 0.01f) {
            puts("FAIL demo peak frequency");
            failures++;
        }
    }

    /* Pure complex tone at bin 400, amplitude 0.5 full-scale => -6.02 dBFS. */
    for (i = 0; i < (int)DSP_FFT_SIZE; i++) {
        float p = 2.0f * 3.14159265358979323846f * 400.0f * (float)i /
                  (float)DSP_FFT_SIZE;
        iq[2 * i] = (uint8_t)(127.5f + 0.5f * 127.5f * cosf(p) + 0.5f);
        iq[2 * i + 1] = (uint8_t)(127.5f + 0.5f * 127.5f * sinf(p) + 0.5f);
    }
    dspResetSmoothing();
    dspIqToSpectrum(iq, &s);
    printf("tone peak_db=%.2f (expected -6.02 dBFS) mean_db=%.2f\n",
           s.peak_db, s.mean_db);
    if (fabsf(s.peak_db + 6.02f) > 0.25f) {
        puts("FAIL tone amplitude calibration");
        failures++;
    }
    {
        int best = 0;
        for (i = 1; i < (int)DSP_PLOT_COLS; i++)
            if (s.column_db[i] > s.column_db[best])
                best = i;
        float expected = 400.0f / (float)DSP_FFT_SIZE;
        printf("tone strongest col=%d normalized_freq=%.4f (expected %.4f)\n",
               best, angleForColumn(best), expected);
        if (fabsf(angleForColumn(best) - expected) > 0.003f) {
            puts("FAIL tone frequency placement");
            failures++;
        }
    }

    /* Repeated execution must be deterministic and finite. */
    for (frame = 1; frame <= 30; frame++) {
        dspDemoIq(iq, (uint32_t)frame);
        dspIqToSpectrum(iq, &s);
        for (i = 0; i < (int)DSP_PLOT_COLS; i++) {
            if (!isfinite(s.column_db[i])) {
                puts("FAIL non-finite column");
                failures++;
                break;
            }
        }
    }
    puts(failures ? "DSP HOST TESTS FAILED" : "DSP HOST TESTS PASSED");
    return failures ? 1 : 0;
}
