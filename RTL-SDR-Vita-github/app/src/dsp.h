#ifndef RTLV_DSP_H
#define RTLV_DSP_H

#include <stdint.h>

#define DSP_FFT_SIZE 2048u
#define DSP_PLOT_COLS 432u
#define DSP_DB_MIN (-120.0f)
#define DSP_DB_MAX (0.0f)

typedef struct {
    float column_db[DSP_PLOT_COLS];
    float peak_db;
    float mean_db;
} DspSpectrum;

void dspInit(void);
void dspResetSmoothing(void);

/* Convert one block of interleaved unsigned 8-bit IQ to a peak-held display
 * spectrum. iq_bytes must contain DSP_FFT_SIZE*2 bytes. */
void dspIqToSpectrum(const uint8_t *iq_bytes, DspSpectrum *out);

/* Deterministic synthetic IQ for UI and DSP bring-up when no dongle is used. */
void dspDemoIq(uint8_t *iq_bytes, uint32_t frame);

#endif
