#include "ui.h"

#include <psp2/ctrl.h>
#include <stdio.h>
#include <string.h>

#include <vitagxm/vitagxm_2d.h>

static const int s_rates[] = {1024000, 1500000, 2048000, 2400000};
static const int s_gains_tenth_db[] = {
    0, 9, 14, 27, 37, 77, 87, 125, 144, 157, 166, 197, 207, 229, 254,
    280, 297, 328, 338, 364, 372, 386, 402, 421, 434, 439, 445, 480, 496
};
#define RATE_COUNT ((int)(sizeof(s_rates) / sizeof(s_rates[0])))
#define GAIN_COUNT ((int)(sizeof(s_gains_tenth_db) / sizeof(s_gains_tenth_db[0])))

static uint32_t s_prev_buttons;
static int s_repeat_dir;
static float s_repeat_wait_ms;
static int s_squelch_open;
static int s_freq_edit_active;
static int s_freq_edit_pos;
static uint8_t s_freq_edit_digits[7];
static uint32_t s_freq_edit_prev_buttons;

/* Return the live sample rate stored in the settings. */
uint32_t uiCurrentSampleRate(const AppSettings *s)
{
    return s->sample_rate_hz;
}

/* Convert the UI gain index to the R820T tenth-dB table value or -1 for auto. */
int uiGainTenthDb(int gain_index)
{
    if (gain_index < 0 || gain_index >= GAIN_COUNT)
        return -1;
    return s_gains_tenth_db[gain_index];
}

/* Initialize the UI settings with safe 100 MHz / 1.024 MS/s defaults. */
void uiSettingsDefaults(AppSettings *s)
{
    memset(s, 0, sizeof(*s));
    s->center_hz = 100000000u;
    s->sample_rate_hz = 1024000u;
    s->gain_index = -1;
    s->graph_offset_db = 0;
    s->squelch_db = -45;
    s->ppm = 0;
    s->selected = CTRL_CENTER;
}

/* Clamp an integer to the inclusive low and high bounds. */
static int clampInt(int v, int lo, int hi)
{
    if (v < lo)
        return lo;
    if (v > hi)
        return hi;
    return v;
}

/* Apply one D-pad adjustment to the selected field and return its changed mask. */
static uint32_t applyAdjust(AppSettings *s, int dir)
{
    uint32_t changed = 0;

    switch (s->selected) {
    case CTRL_CENTER: {
        int64_t v = (int64_t)s->center_hz + (int64_t)dir * 100000;
        if (v < 25000000)
            v = 25000000;
        if (v > 1750000000)
            v = 1750000000;
        if ((uint32_t)v != s->center_hz) {
            s->center_hz = (uint32_t)v;
            changed |= 1u << CTRL_CENTER;
        }
        break;
    }
    case CTRL_BANDWIDTH: {
        int i, cur = 0;
        for (i = 0; i < RATE_COUNT; i++)
            if (s_rates[i] == (int)s->sample_rate_hz)
                cur = i;
        cur = clampInt(cur + dir, 0, RATE_COUNT - 1);
        if ((uint32_t)s_rates[cur] != s->sample_rate_hz) {
            s->sample_rate_hz = (uint32_t)s_rates[cur];
            changed |= 1u << CTRL_BANDWIDTH;
        }
        break;
    }
    case CTRL_GAIN: {
        int next = clampInt(s->gain_index + dir, -1, GAIN_COUNT - 1);
        if (next != s->gain_index) {
            s->gain_index = next;
            changed |= 1u << CTRL_GAIN;
        }
        break;
    }
    case CTRL_OFFSET: {
        int next = clampInt(s->graph_offset_db + dir, -40, 40);
        if (next != s->graph_offset_db) {
            s->graph_offset_db = next;
            changed |= 1u << CTRL_OFFSET;
        }
        break;
    }
    case CTRL_SQUELCH: {
        int next = clampInt(s->squelch_db + dir * 2, -110, -10);
        if (next != s->squelch_db) {
            s->squelch_db = next;
            changed |= 1u << CTRL_SQUELCH;
        }
        break;
    }
    case CTRL_PPM: {
        int next = clampInt(s->ppm + dir, -50, 50);
        if (next != s->ppm) {
            s->ppm = next;
            changed |= 1u << CTRL_PPM;
        }
        break;
    }
    default:
        break;
    }
    return changed;
}

/* Rebuild the kHz frequency from the seven numeric-entry digits. */
static uint32_t freqEditValue(void)
{
    uint32_t v = 0;
    int i;
    for (i = 0; i < 7; i++)
        v = v * 10u + s_freq_edit_digits[i];
    return v;
}

/* Return whether the numeric frequency editor owns the buttons. */
int uiFrequencyEditorActive(void)
{
    return s_freq_edit_active;
}

/* Handle the TRIANGLE frequency editor button edges and commit or cancel state. */
int uiFrequencyEditorUpdate(uint32_t buttons, AppSettings *s,
                               uint32_t *changed_total)
{
    uint32_t pressed = buttons & ~s_freq_edit_prev_buttons;
    s_freq_edit_prev_buttons = buttons;

    if (!s_freq_edit_active) {
        if (pressed & SCE_CTRL_TRIANGLE) {
            uint32_t k = s->center_hz / 1000u;
            int i;
            if (k < 25000u)
                k = 25000u;
            if (k > 1750000u)
                k = 1750000u;
            for (i = 6; i >= 0; i--) {
                s_freq_edit_digits[i] = (uint8_t)(k % 10u);
                k /= 10u;
            }
            s_freq_edit_pos = 0;
            s_freq_edit_active = 1;
            s_prev_buttons = buttons;
            s_repeat_dir = 0;
            return 1;
        }
        return 0;
    }

    if (pressed & SCE_CTRL_LEFT)
        s_freq_edit_pos = (s_freq_edit_pos + 6) % 7;
    if (pressed & SCE_CTRL_RIGHT)
        s_freq_edit_pos = (s_freq_edit_pos + 1) % 7;
    if (pressed & SCE_CTRL_UP)
        s_freq_edit_digits[s_freq_edit_pos] =
            (uint8_t)((s_freq_edit_digits[s_freq_edit_pos] + 1u) % 10u);
    if (pressed & SCE_CTRL_DOWN)
        s_freq_edit_digits[s_freq_edit_pos] =
            (uint8_t)((s_freq_edit_digits[s_freq_edit_pos] + 9u) % 10u);

    if (pressed & SCE_CTRL_CROSS) {
        uint32_t k = freqEditValue();
        if (k < 25000u)
            k = 25000u;
        if (k > 1750000u)
            k = 1750000u;
        s->center_hz = k * 1000u;
        if (changed_total)
            *changed_total |= 1u << CTRL_CENTER;
        s_freq_edit_active = 0;
        s_prev_buttons = buttons;
        s_repeat_dir = 0;
        return 0;
    }
    if (pressed & SCE_CTRL_CIRCLE) {
        s_freq_edit_active = 0;
        s_prev_buttons = buttons;
        s_repeat_dir = 0;
        return 0;
    }
    return 1;
}

/* Process field navigation and accepted D-pad adjustments for normal UI mode. */
uint32_t uiHandleButtons(AppSettings *s, uint32_t buttons, float dt_ms,
                           uint32_t *changed_total)
{
    uint32_t pressed = buttons & ~s_prev_buttons;
    uint32_t changed = 0;
    int dir;

    s_prev_buttons = buttons;
    if (pressed & SCE_CTRL_UP) {
        s->selected = (s->selected + CTRL_COUNT - 1) % CTRL_COUNT;
        s_repeat_dir = 0;
    }
    if (pressed & SCE_CTRL_DOWN) {
        s->selected = (s->selected + 1) % CTRL_COUNT;
        s_repeat_dir = 0;
    }

    dir = (buttons & SCE_CTRL_RIGHT) ? 1 : (buttons & SCE_CTRL_LEFT) ? -1 : 0;
    if (dir != 0) {
        if ((pressed & (SCE_CTRL_LEFT | SCE_CTRL_RIGHT)) || s_repeat_dir != dir) {
            changed |= applyAdjust(s, dir);
            s_repeat_dir = dir;
            s_repeat_wait_ms = 320.0f;
        } else if (s->selected != CTRL_CENTER) {
            /* CENTER is edge-triggered only. Holding RIGHT used to sweep the
             * frequency every 80 ms while each retune blocks for ~95 ms,
             * making the whole spectrum slide out of view. */
            s_repeat_wait_ms -= dt_ms;
            while (s_repeat_wait_ms <= 0.0f) {
                changed |= applyAdjust(s, dir);
                s_repeat_wait_ms += 80.0f;
            }
        }
    } else {
        s_repeat_dir = 0;
    }

    if (changed_total)
        *changed_total |= changed;
    return changed;
}

/* Return the screen background color. */
static uint32_t colBg(void) { return vgxm_rgba8(7, 12, 22, 255); }
/* Return the spectrum panel background color. */
static uint32_t colPanel(void) { return vgxm_rgba8(11, 20, 33, 242); }
/* Return the settings tile background color. */
static uint32_t colTile(void) { return vgxm_rgba8(15, 27, 43, 246); }
/* Return the normal panel border color. */
static uint32_t colBorder(void) { return vgxm_rgba8(38, 65, 88, 255); }
/* Return the spectrum grid color. */
static uint32_t colGrid(void) { return vgxm_rgba8(30, 55, 77, 255); }
/* Return the frequency and dB axis label color. */
static uint32_t colAxis(void) { return vgxm_rgba8(126, 159, 183, 255); }
/* Return the primary text color. */
static uint32_t colText(void) { return vgxm_rgba8(222, 235, 245, 255); }
/* Return the secondary/dim text color. */
static uint32_t colDim(void) { return vgxm_rgba8(100, 128, 151, 255); }
/* Return the mint accent color. */
static uint32_t colAccent(void) { return vgxm_rgba8(94, 232, 192, 255); }
/* Return the legacy signal-blue color. */
static uint32_t colSignal(void) { return vgxm_rgba8(79, 184, 244, 245); }
/* Return the warm highlight color. */
static uint32_t colHot(void) { return vgxm_rgba8(255, 184, 76, 255); }

/* Linearly blend two RGB colors for the spectrum gradient. */
static uint32_t blendColor(unsigned r0, unsigned g0, unsigned b0,
                           unsigned r1, unsigned g1, unsigned b1, float t)
{
    if (t < 0.0f)
        t = 0.0f;
    if (t > 1.0f)
        t = 1.0f;
    return vgxm_rgba8((int)(r0 + (r1 - r0) * t),
                      (int)(g0 + (g1 - g0) * t),
                      (int)(b0 + (b1 - b0) * t), 255);
}

/* Map a normalized strength through deep blue, cyan, yellow, orange and red. */
static uint32_t gradientColor(float t)
{
    if (t < 0.0f)
        t = 0.0f;
    if (t > 1.0f)
        t = 1.0f;
    if (t < 0.28f)
        return blendColor(18, 45, 150, 28, 155, 255, t / 0.28f);
    if (t < 0.54f)
        return blendColor(28, 155, 255, 80, 235, 215, (t - 0.28f) / 0.26f);
    if (t < 0.74f)
        return blendColor(80, 235, 215, 255, 230, 60, (t - 0.54f) / 0.20f);
    if (t < 0.88f)
        return blendColor(255, 230, 60, 255, 125, 40, (t - 0.74f) / 0.14f);
    return blendColor(255, 125, 40, 255, 45, 60, (t - 0.88f) / 0.12f);
}

/* Map a dB value relative to the spectrum mean onto the strength gradient. */
static uint32_t strengthColor(float db, float mean_db)
{
    return gradientColor((db - mean_db - 3.0f) / 26.0f);
}

/* Draw an unframed rectangle on the 2D layer. */
static void panelRect(float x, float y, float w, float h, uint32_t color)
{
    vgxm_2d_rect(x, y, w, h, color);
}

/* Draw a filled panel with the supplied border and thickness. */
static void framedPanel(float x, float y, float w, float h, uint32_t fill,
                         uint32_t border, int thick)
{
    vgxm_2d_rect(x, y, w, h, border);
    vgxm_2d_rect(x + thick, y + thick, w - 2.0f * thick, h - 2.0f * thick, fill);
}

/* Draw one selectable settings tile with label, value and selection accent. */
static void drawControl(const AppSettings *s, int index,
                         float x, float y, const char *label, const char *value)
{
    const int is_sel = s->selected == index;
    framedPanel(x, y, 304.0f, 68.0f, colTile(), is_sel ? colAccent() : colBorder(),
                 is_sel ? 2 : 1);
    if (is_sel)
        vgxm_2d_rect(x + 8.0f, y + 8.0f, 3.0f, 52.0f, colAccent());
    vgxm_2d_printf(x + 14.0f, y + 8.0f, 1.0f, is_sel ? colAccent() : colDim(), "%s", label);
    vgxm_2d_printf(x + 14.0f, y + 31.0f, 2.0f, colText(), "%s", value);
}

/* Draw the header, gradient spectrum, bandwidth rails and six settings tiles. */
void uiDraw(const DspSpectrum *spectrum, const AppSettings *s,
             const char *mode, const char *status,
             float fps, float work_ms, uint32_t channel_bw_hz)
{
    const float panel_x = 12.0f, panel_y = 64.0f, panel_w = 936.0f, panel_h = 304.0f;
    const float plot_x = 60.0f, plot_y = 84.0f, plot_w = 864.0f, plot_bottom = 340.0f;
    const float plot_h = plot_bottom - plot_y;
    char buf[80];
    int i;

    /* Header */
    vgxm_2d_printf(14.0f, 8.0f, 2.0f, colAccent(), "RTL-SDR VITA");
    snprintf(buf, sizeof(buf), "%u.%03u MHZ", (unsigned)(s->center_hz / 1000000u),
             (unsigned)((s->center_hz / 1000u) % 1000u));
    vgxm_2d_printf(14.0f, 33.0f, 2.0f, colText(), "%s", buf);
    snprintf(buf, sizeof(buf), "SPAN %u.%03u MHZ  /  FFT 2048",
             (unsigned)(s->sample_rate_hz / 1000000u),
             (unsigned)((s->sample_rate_hz / 1000u) % 1000u));
    vgxm_2d_printf(206.0f, 39.0f, 1.0f, colDim(), "%s", buf);
    vgxm_2d_rect(824.0f, 10.0f, 124.0f, 26.0f, vgxm_rgba8(41, 42, 29, 255));
    vgxm_2d_printf(839.0f, 17.0f, 1.5f, colHot(), "%s", mode);
    vgxm_2d_printf(816.0f, 43.0f, 1.0f, colDim(), "%.1f FPS  %.2f MS", fps, work_ms);
    vgxm_2d_printf(206.0f, 51.0f, 1.0f, colDim(), "%s", status);

    /* Plot panel */
    framedPanel(panel_x, panel_y, panel_w, panel_h, colPanel(), colBorder(), 1);
    vgxm_2d_printf(68.0f, 67.0f, 1.0f, colDim(),
                   "RELATIVE DBFS  +  GRAPH OFFSET %+d DB  (UNCALIBRATED)", s->graph_offset_db);
    for (i = 0; i < 30; i++) {
        float t = (float)i / 29.0f;
        vgxm_2d_rect(586.0f + (float)i * 2.0f, 70.0f, 2.0f, 6.0f, gradientColor(t));
    }
    vgxm_2d_printf(650.0f, 67.0f, 1.0f, colDim(), "SIGNAL");

    /* Grid and frequency labels. */
    for (i = 0; i < 5; i++) {
        float gy = plot_y + plot_h * (float)i / 4.0f;
        vgxm_2d_rect(plot_x, gy, plot_w, 1.0f, colGrid());
        snprintf(buf, sizeof(buf), "%d", -30 * i);
        vgxm_2d_printf(25.0f, gy - 5.0f, 1.0f, colAxis(), "%s", buf);
    }
    for (i = 0; i <= 4; i++) {
        int64_t tick_hz = (int64_t)s->center_hz - (int64_t)s->sample_rate_hz / 2 +
                          (int64_t)s->sample_rate_hz * i / 4;
        float tx = plot_x + plot_w * (float)i / 4.0f;
        uint32_t thz = tick_hz > 0 ? (uint32_t)tick_hz : 0u;
        if (i > 0 && i < 4)
            vgxm_2d_rect(tx, plot_y, 1.0f, plot_h, colGrid());
        snprintf(buf, sizeof(buf), "%u.%03u", (unsigned)(thz / 1000000u),
                 (unsigned)((thz / 1000u) % 1000u));
        if (i == 4)
            vgxm_2d_printf(tx - 42.0f, plot_bottom + 6.0f, 1.0f, colAxis(), "%s", buf);
        else if (i == 0)
            vgxm_2d_printf(tx, plot_bottom + 6.0f, 1.0f, colAxis(), "%s", buf);
        else
            vgxm_2d_printf(tx - 21.0f, plot_bottom + 6.0f, 1.0f, colAxis(), "%s", buf);
    }
    vgxm_2d_rect(plot_x + plot_w * 0.5f, plot_y, 1.0f, plot_h, vgxm_rgba8(37, 70, 89, 255));

    float visual_peak_db = DSP_DB_MIN;
    /* Spectrum: 432 averaged/smoothed columns, each exactly 2 pixels wide. */
    for (i = 0; i < (int)DSP_PLOT_COLS; i++) {
        float disp = spectrum->column_db[i] + (float)s->graph_offset_db;
        float y;
        uint32_t color;
        if (disp < DSP_DB_MIN)
            disp = DSP_DB_MIN;
        if (disp > DSP_DB_MAX)
            disp = DSP_DB_MAX;
        y = plot_bottom - (disp - DSP_DB_MIN) * plot_h / (DSP_DB_MAX - DSP_DB_MIN);
        if (y > plot_bottom - 1.0f)
            y = plot_bottom - 1.0f;
        color = strengthColor(spectrum->column_db[i], spectrum->mean_db);
        vgxm_2d_rect(plot_x + (float)i * 2.0f, y, 2.0f, plot_bottom - y, color);
        if (spectrum->column_db[i] > visual_peak_db)
            visual_peak_db = spectrum->column_db[i];
    }
    /* Squelch line follows the same vertical offset as the trace. */
    {
        float sq = (float)(s->squelch_db + s->graph_offset_db);
        if (sq >= DSP_DB_MIN && sq <= DSP_DB_MAX) {
            float y = plot_bottom - (sq - DSP_DB_MIN) * plot_h / (DSP_DB_MAX - DSP_DB_MIN);
            vgxm_2d_rect(plot_x, y, plot_w, 1.0f, vgxm_rgba8(255, 184, 76, 175));
        }
    }
    /* Twin rails show the tuned channel bandwidth around the center frequency. */
    if (channel_bw_hz > 0u && s->sample_rate_hz > 0u) {
        float center_x = plot_x + plot_w * 0.5f;
        float half_w = plot_w * ((float)channel_bw_hz / (float)s->sample_rate_hz) * 0.5f;
        float left_x = center_x - half_w;
        float right_x = center_x + half_w;
        uint32_t rail = vgxm_rgba8(225, 247, 255, 225);
        if (left_x < plot_x)
            left_x = plot_x;
        if (right_x > plot_x + plot_w)
            right_x = plot_x + plot_w;
        vgxm_2d_rect(left_x, plot_y, 2.0f, plot_h, rail);
        vgxm_2d_rect(right_x - 1.0f, plot_y, 2.0f, plot_h, rail);
        vgxm_2d_rect(left_x, plot_y, right_x - left_x, 1.0f, rail);
        vgxm_2d_rect(left_x, plot_bottom - 1.0f, right_x - left_x, 1.0f, rail);
        snprintf(buf, sizeof(buf), "DEMOD %s  %u kHz",
                 channel_bw_hz >= 100000u ? "FM" : "AM",
                 (unsigned)(channel_bw_hz / 1000u));
        vgxm_2d_printf(center_x - 52.0f, plot_y + 8.0f, 1.0f, colAccent(), "%s", buf);
    }
    /* 2 dB hysteresis stops the squelch indicator toggling on noise while a
     * genuinely strong carrier still opens it. */
    if (s_squelch_open) {
        if (visual_peak_db < (float)s->squelch_db - 2.0f)
            s_squelch_open = 0;
    } else if (visual_peak_db >= (float)s->squelch_db + 2.0f) {
        s_squelch_open = 1;
    }
    if (s_squelch_open)
        vgxm_2d_printf(790.0f, 67.0f, 1.0f, colHot(), "SQUELCH OPEN");
    else
        vgxm_2d_printf(790.0f, 67.0f, 1.0f, colDim(), "SQUELCH CLOSED");

    /* Controls: two rows of three, no extra navigation page. */
    snprintf(buf, sizeof(buf), "%u.%03u MHZ", (unsigned)(s->center_hz / 1000000u),
             (unsigned)((s->center_hz / 1000u) % 1000u));
    drawControl(s, CTRL_CENTER, 12.0f, 378.0f, "CENTER FREQUENCY", buf);

    snprintf(buf, sizeof(buf), "%u.%03u MSPS", (unsigned)(s->sample_rate_hz / 1000000u),
             (unsigned)((s->sample_rate_hz / 1000u) % 1000u));
    drawControl(s, CTRL_BANDWIDTH, 328.0f, 378.0f, "INSTANTANEOUS BANDWIDTH", buf);

    if (s->gain_index < 0)
        snprintf(buf, sizeof(buf), "AUTO");
    else
        snprintf(buf, sizeof(buf), "%d.%d DB", s_gains_tenth_db[s->gain_index] / 10,
                 s_gains_tenth_db[s->gain_index] % 10);
    drawControl(s, CTRL_GAIN, 644.0f, 378.0f, "TUNER GAIN (R820T2)", buf);

    snprintf(buf, sizeof(buf), "%+d DB", s->graph_offset_db);
    drawControl(s, CTRL_OFFSET, 12.0f, 454.0f, "SPECTRUM GRAPH OFFSET", buf);

    snprintf(buf, sizeof(buf), "%d DBFS", s->squelch_db);
    drawControl(s, CTRL_SQUELCH, 328.0f, 454.0f, "SQUELCH THRESHOLD", buf);

    snprintf(buf, sizeof(buf), "%+d PPM", s->ppm);
    drawControl(s, CTRL_PPM, 644.0f, 454.0f, "FREQUENCY CORRECTION", buf);

    if (strcmp(mode, "DEMO") == 0) {
        vgxm_2d_printf(228.0f, 528.0f, 1.0f, colDim(),
                       "UP/DOWN: SELECT FIELD    LEFT/RIGHT: ADJUST    START: EXIT");
    } else {
        vgxm_2d_printf(120.0f, 528.0f, 1.0f, colDim(),
                       "D-PAD: SELECT/ADJUST    TRIANGLE: TYPE FREQ    SQUARE: AUDIO ON/OFF    PS BUTTON: EXIT");
    }
}

/* Draw the modal seven-digit frequency editor and its instructions. */
void uiFrequencyEditorDraw(const AppSettings *s)
{
    int i;
    float x = 266.0f;
    const float y = 230.0f;
    (void)s;
    if (!s_freq_edit_active)
        return;
    framedPanel(214.0f, 150.0f, 532.0f, 224.0f, colPanel(), colAccent(), 2);
    vgxm_2d_printf(244.0f, 166.0f, 2.0f, colAccent(), "FREQUENCY ENTRY");
    vgxm_2d_printf(244.0f, 200.0f, 1.0f, colDim(),
                   "LEFT/RIGHT: DIGIT    UP/DOWN: CHANGE    X: APPLY    O: CANCEL");
    for (i = 0; i < 7; i++) {
        if (i == 4) {
            vgxm_2d_printf(x + 4.0f, y, 2.0f, colText(), ".");
            x += 20.0f;
        }
        vgxm_2d_rect(x, y - 2.0f, 21.0f, 30.0f,
                     (i == s_freq_edit_pos) ? colAccent() : colTile());
        vgxm_2d_printf(x + 3.0f, y + 1.0f, 2.0f,
                       (i == s_freq_edit_pos) ? colBg() : colText(),
                       "%u", (unsigned)s_freq_edit_digits[i]);
        x += 26.0f;
    }
    vgxm_2d_printf(244.0f, 274.0f, 1.0f, colDim(),
                   "MHz  (25.000 - 1750.000)     100 kHz steps remain on D-pad");
    vgxm_2d_printf(244.0f, 300.0f, 1.0f, colText(),
                   "Target: %u.%03u MHz",
                   (unsigned)(freqEditValue() / 1000u),
                   (unsigned)(freqEditValue() % 1000u));
}
