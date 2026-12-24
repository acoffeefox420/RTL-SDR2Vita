#ifndef RTLV_UI_H
#define RTLV_UI_H

#include <stdint.h>

#include "dsp.h"

enum {
    CTRL_CENTER = 0,
    CTRL_BANDWIDTH,
    CTRL_GAIN,
    CTRL_OFFSET,
    CTRL_SQUELCH,
    CTRL_PPM,
    CTRL_COUNT
};

typedef struct {
    uint32_t center_hz;
    uint32_t sample_rate_hz;
    int gain_index;          /* -1 = automatic, otherwise index in the R820T list */
    int graph_offset_db;     /* vertical graph position; positive moves trace up */
    int squelch_db;
    int ppm;
    int selected;
} AppSettings;

uint32_t uiCurrentSampleRate(const AppSettings *s);
int uiGainTenthDb(int gain_index);
void uiSettingsDefaults(AppSettings *s);

/* Process the currently held buttons. Returns a mask of CTRL_* values whose
 * value changed this call; changed may point to a variable to accumulate. */
uint32_t uiHandleButtons(AppSettings *s, uint32_t buttons, float dt_ms,
                           uint32_t *changed_total);

/* Numeric frequency entry (TRIANGLE opens; LEFT/RIGHT select digit, UP/DOWN
 * change it, CROSS applies, CIRCLE cancels). Returns 1 while the editor owns
 * the buttons, 0 when normal UI handling should run. */
int uiFrequencyEditorUpdate(uint32_t buttons, AppSettings *s,
                               uint32_t *changed_total);
int uiFrequencyEditorActive(void);
void uiFrequencyEditorDraw(const AppSettings *s);

void uiDraw(const DspSpectrum *spectrum, const AppSettings *s,
             const char *mode, const char *status,
             float fps, float work_ms, uint32_t channel_bw_hz);

#endif
