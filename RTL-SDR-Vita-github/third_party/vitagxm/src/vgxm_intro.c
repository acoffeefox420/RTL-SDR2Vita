/* SPDX-License-Identifier: MIT */
/*
 * VitaGXM Built-In Opt-In Splash Intro — WipEout / Designers Republic Minimalist Style (Pure MIT)
 * - Jet-black OLED stage with subtle architectural micro-dot grid
 * - Swiss hairline framing, corner registration crosshairs (+), Vermilion accent tabs & telemetry ticks
 * - Bottom-left 14-degree slanted "/// VITA [GXM]" + "NATIVE // SCEGXM" analytic-SDF wordmark
 * - Uses only VitaGXM's built-in 2D shaders; releases 100% of temporary GPU memory before returning
 */
#include <vitagxm/vitagxm.h>
#include <vitagxm/vitagxm_2d.h>
#include "vgxm_internal.h"

#include <psp2/ctrl.h>

#include <math.h>
#include <stdlib.h>
#include <string.h>

static float sd_seg(float px, float py, float ax, float ay, float bx, float by) {
    float pax = px - ax, pay = py - ay;
    float bax = bx - ax, bay = by - ay;
    float denom = bax * bax + bay * bay;
    float h = (denom > 1e-6f) ? ((pax * bax + pay * bay) / denom) : 0.0f;
    if (h < 0.0f) h = 0.0f;
    if (h > 1.0f) h = 1.0f;
    float dx = pax - bax * h;
    float dy = pay - bay * h;
    return sqrtf(dx * dx + dy * dy);
}

static float sd_box(float px, float py, float cx, float cy, float hx, float hy) {
    float dx = fabsf(px - cx) - hx;
    float dy = fabsf(py - cy) - hy;
    float ox = (dx > 0.0f) ? dx : 0.0f;
    float oy = (dy > 0.0f) ? dy : 0.0f;
    float outside = sqrtf(ox * ox + oy * oy);
    float inside = (dx > dy) ? dx : dy;
    return outside + ((inside < 0.0f) ? inside : 0.0f);
}

static float fmin2(float a, float b) { return (a < b) ? a : b; }
static float clamp01(float v) { return (v < 0.0f) ? 0.0f : (v > 1.0f ? 1.0f : v); }

static float ease_out_quint(float t) {
    float inv = 1.0f - clamp01(t);
    float inv2 = inv * inv;
    return 1.0f - inv2 * inv2 * inv;
}

static float sd_tdr_glyph(char ch, float x, float y) {
    float d = 100.0f;
    switch (ch) {
    case 'V':
        d = fmin2(d, sd_seg(x, y, 0.00f, 0.00f, 0.46f, 1.00f));
        d = fmin2(d, sd_seg(x, y, 0.46f, 1.00f, 0.56f, 1.00f));
        d = fmin2(d, sd_seg(x, y, 0.56f, 1.00f, 1.00f, 0.00f));
        break;
    case 'I':
        d = fmin2(d, sd_seg(x, y, 0.50f, 0.00f, 0.50f, 1.00f));
        break;
    case 'T':
        d = fmin2(d, sd_seg(x, y, 0.00f, 0.00f, 1.00f, 0.00f));
        d = fmin2(d, sd_seg(x, y, 0.50f, 0.00f, 0.50f, 1.00f));
        break;
    case 'A':
        d = fmin2(d, sd_seg(x, y, 0.00f, 1.00f, 0.24f, 0.00f));
        d = fmin2(d, sd_seg(x, y, 0.24f, 0.00f, 0.96f, 0.00f));
        d = fmin2(d, sd_seg(x, y, 0.96f, 0.00f, 1.00f, 1.00f));
        d = fmin2(d, sd_seg(x, y, 0.14f, 0.62f, 0.96f, 0.62f));
        break;
    case 'G':
        d = fmin2(d, sd_seg(x, y, 0.98f, 0.00f, 0.16f, 0.00f));
        d = fmin2(d, sd_seg(x, y, 0.16f, 0.00f, 0.00f, 0.22f));
        d = fmin2(d, sd_seg(x, y, 0.00f, 0.22f, 0.00f, 0.80f));
        d = fmin2(d, sd_seg(x, y, 0.00f, 0.80f, 0.16f, 1.00f));
        d = fmin2(d, sd_seg(x, y, 0.16f, 1.00f, 0.98f, 1.00f));
        d = fmin2(d, sd_seg(x, y, 0.98f, 1.00f, 0.98f, 0.50f));
        d = fmin2(d, sd_seg(x, y, 0.98f, 0.50f, 0.50f, 0.50f));
        break;
    case 'X':
        d = fmin2(d, sd_seg(x, y, 0.00f, 0.00f, 1.00f, 1.00f));
        d = fmin2(d, sd_seg(x, y, 1.00f, 0.00f, 0.00f, 1.00f));
        break;
    case 'M':
        d = fmin2(d, sd_seg(x, y, 0.00f, 1.00f, 0.00f, 0.00f));
        d = fmin2(d, sd_seg(x, y, 0.00f, 0.00f, 0.52f, 0.62f));
        d = fmin2(d, sd_seg(x, y, 0.52f, 0.62f, 1.04f, 0.00f));
        d = fmin2(d, sd_seg(x, y, 1.04f, 0.00f, 1.04f, 1.00f));
        break;
    case 'N':
        d = fmin2(d, sd_seg(x, y, 0.00f, 1.00f, 0.00f, 0.00f));
        d = fmin2(d, sd_seg(x, y, 0.00f, 0.00f, 1.00f, 1.00f));
        d = fmin2(d, sd_seg(x, y, 1.00f, 1.00f, 1.00f, 0.00f));
        break;
    case 'E':
        d = fmin2(d, sd_seg(x, y, 0.00f, 0.00f, 0.00f, 1.00f));
        d = fmin2(d, sd_seg(x, y, 0.00f, 0.00f, 0.95f, 0.00f));
        d = fmin2(d, sd_seg(x, y, 0.00f, 0.50f, 0.80f, 0.50f));
        d = fmin2(d, sd_seg(x, y, 0.00f, 1.00f, 0.95f, 1.00f));
        break;
    case 'S':
        d = fmin2(d, sd_seg(x, y, 0.95f, 0.00f, 0.14f, 0.00f));
        d = fmin2(d, sd_seg(x, y, 0.14f, 0.00f, 0.00f, 0.16f));
        d = fmin2(d, sd_seg(x, y, 0.00f, 0.16f, 0.00f, 0.44f));
        d = fmin2(d, sd_seg(x, y, 0.00f, 0.44f, 0.14f, 0.50f));
        d = fmin2(d, sd_seg(x, y, 0.14f, 0.50f, 0.86f, 0.50f));
        d = fmin2(d, sd_seg(x, y, 0.86f, 0.50f, 1.00f, 0.62f));
        d = fmin2(d, sd_seg(x, y, 1.00f, 0.62f, 1.00f, 0.86f));
        d = fmin2(d, sd_seg(x, y, 1.00f, 0.86f, 0.86f, 1.00f));
        d = fmin2(d, sd_seg(x, y, 0.86f, 1.00f, 0.02f, 1.00f));
        break;
    case 'C':
        d = fmin2(d, sd_seg(x, y, 0.96f, 0.00f, 0.16f, 0.00f));
        d = fmin2(d, sd_seg(x, y, 0.16f, 0.00f, 0.00f, 0.22f));
        d = fmin2(d, sd_seg(x, y, 0.00f, 0.22f, 0.00f, 0.78f));
        d = fmin2(d, sd_seg(x, y, 0.00f, 0.78f, 0.16f, 1.00f));
        d = fmin2(d, sd_seg(x, y, 0.16f, 1.00f, 0.96f, 1.00f));
        break;
    case '/':
        d = fmin2(d, sd_seg(x, y, 0.20f, 1.00f, 0.80f, 0.00f));
        break;
    default:
        break;
    }
    return d;
}

static VgxmTexture *create_wipeout_wordmark_dark(void) {
    /* 512x128 dark-stage Designers-Republic wordmark: /// VITA (White) + [GXM] (Vermilion) + NATIVE // SCEGXM */
    const uint32_t w = 512u, h = 128u;
    uint32_t *pix = (uint32_t *)calloc((size_t)w * h, sizeof(uint32_t));
    if (!pix) return NULL;

    const char *sub = "NATIVE // SCEGXM";
    const int sub_len = 16;

    for (uint32_t py = 0; py < h; ++py) {
        float y = (float)py + 0.5f;
        float sx_off = (y - 44.0f) * 0.24f;
        for (uint32_t px = 0; px < w; ++px) {
            float x = (float)px + 0.5f;
            float sx = x + sx_off;

            /* 3 sharp slanted Signal Vermilion speed-slash accents */
            float d_slash = 1e6f;
            for (int k = 0; k < 3; ++k) {
                float bx = 18.0f + (float)k * 11.0f;
                d_slash = fmin2(d_slash, sd_box(sx, y, bx, 44.0f, 2.2f, 24.0f));
            }
            float a_slash = clamp01(0.5f - d_slash * 0.9f);

            /* Slanted Signal Vermilion badge box behind "GXM" */
            float d_badge = sd_box(sx, y, 368.0f, 44.0f, 108.0f, 27.0f);
            float a_badge = clamp01(0.5f - d_badge * 0.9f);

            /* "VITA" wide angular display glyphs in pure crisp white */
            float d_vita = 1e6f;
            if (y >= 16.0f && y <= 74.0f && sx >= 48.0f && sx <= 258.0f) {
                const float gh = 36.0f, y0 = 26.0f;
                const char *vstr = "VITA";
                const float vx[4] = { 54.0f, 114.0f, 148.0f, 202.0f };
                const float vw[4] = { 46.0f,  20.0f,  42.0f,  46.0f };
                for (int i = 0; i < 4; ++i) {
                    float lx = (sx - vx[i]) / vw[i];
                    float ly = (y - y0) / gh;
                    if (lx >= -0.25f && lx <= 1.25f && ly >= -0.25f && ly <= 1.25f) {
                        float dg = sd_tdr_glyph(vstr[i], lx, ly) * ((vw[i] + gh) * 0.5f);
                        d_vita = fmin2(d_vita, dg);
                    }
                }
            }
            float a_vita = clamp01(0.5f + (4.2f - d_vita) * 0.85f);

            /* "GXM" knocked-out pure white inside the Signal Vermilion badge */
            float d_gxm = 1e6f;
            if (y >= 16.0f && y <= 74.0f && sx >= 262.0f && sx <= 474.0f) {
                const float gh = 34.0f, y0 = 27.0f;
                const char *gstr = "GXM";
                const float gx[3] = { 276.0f, 340.0f, 402.0f };
                const float gw[3] = {  48.0f,  46.0f,  52.0f };
                for (int i = 0; i < 3; ++i) {
                    float lx = (sx - gx[i]) / gw[i];
                    float ly = (y - y0) / gh;
                    if (lx >= -0.25f && lx <= 1.25f && ly >= -0.25f && ly <= 1.25f) {
                        float dg = sd_tdr_glyph(gstr[i], lx, ly) * ((gw[i] + gh) * 0.5f);
                        d_gxm = fmin2(d_gxm, dg);
                    }
                }
            }
            float a_gxm = clamp01(0.5f + (4.3f - d_gxm) * 0.85f);

            /* Left-aligned crisp technical rule + tracked "NATIVE // SCEGXM" micro-label */
            float rule_a = (fabsf(y - 82.0f) < 0.9f && x >= 16.0f && x <= 468.0f) ? 0.30f : 0.0f;
            float d_sub = 1e6f;
            if (y >= 90.0f && y <= 116.0f) {
                const float sw = 9.0f, sh = 11.5f, adv = 15.5f;
                const float x0 = 18.0f;
                for (int i = 0; i < sub_len; ++i) {
                    if (sub[i] == ' ') continue;
                    float lx = (x - (x0 + (float)i * adv)) / sw;
                    float ly = (y - 95.0f) / sh;
                    if (lx >= -0.35f && lx <= 1.35f && ly >= -0.35f && ly <= 1.35f) {
                        float dg = sd_tdr_glyph(sub[i], lx, ly) * ((sw + sh) * 0.5f);
                        d_sub = fmin2(d_sub, dg);
                    }
                }
            }
            float a_sub = clamp01(0.5f + (1.15f - d_sub) * 0.9f) * 0.82f;

            float r = 0.0f, g = 0.0f, b = 0.0f, a = 0.0f;

            if (a_slash > 0.001f) {
                r = 1.00f * a_slash; g = 0.21f * a_slash; b = 0.08f * a_slash; a = a_slash;
            }
            if (a_badge > 0.001f) {
                r = r * (1.0f - a_badge) + 1.00f * a_badge;
                g = g * (1.0f - a_badge) + 0.21f * a_badge;
                b = b * (1.0f - a_badge) + 0.08f * a_badge;
                a = fmaxf(a, a_badge);
            }
            if (a_gxm > 0.001f) {
                r = r * (1.0f - a_gxm) + 0.98f * a_gxm;
                g = g * (1.0f - a_gxm) + 0.99f * a_gxm;
                b = b * (1.0f - a_gxm) + 1.00f * a_gxm;
                a = fmaxf(a, a_gxm);
            }
            if (a_vita > 0.001f) {
                r = r * (1.0f - a_vita) + 0.97f * a_vita;
                g = g * (1.0f - a_vita) + 0.98f * a_vita;
                b = b * (1.0f - a_vita) + 1.00f * a_vita;
                a = fmaxf(a, a_vita);
            }
            if (rule_a > 0.001f) {
                r = r * (1.0f - rule_a) + 0.78f * rule_a;
                g = g * (1.0f - rule_a) + 0.82f * rule_a;
                b = b * (1.0f - rule_a) + 0.88f * rule_a;
                a = fmaxf(a, rule_a);
            }
            if (a_sub > 0.001f) {
                r = r * (1.0f - a_sub) + 0.68f * a_sub;
                g = g * (1.0f - a_sub) + 0.72f * a_sub;
                b = b * (1.0f - a_sub) + 0.79f * a_sub;
                a = fmaxf(a, a_sub);
            }

            if (a > 0.001f) {
                float inv = 1.0f / a;
                pix[py * w + px] = vgxm_rgba8(
                    (uint8_t)(clamp01(r * inv) * 255.0f),
                    (uint8_t)(clamp01(g * inv) * 255.0f),
                    (uint8_t)(clamp01(b * inv) * 255.0f),
                    (uint8_t)(clamp01(a) * 255.0f));
            }
        }
    }

    VgxmTextureDesc td;
    memset(&td, 0, sizeof(td));
    td.width = w; td.height = h;
    td.format = VGXM_TEX_RGBA8;
    td.domain = VGXM_MEM_CDRAM;
    td.swizzled = true;
    td.min_filter = VGXM_FILTER_LINEAR;
    td.mag_filter = VGXM_FILTER_LINEAR;
    td.wrap_u = VGXM_WRAP_CLAMP;
    td.wrap_v = VGXM_WRAP_CLAMP;
    td.initial_data = pix;
    VgxmTexture *tex = vgxm_texture_create(&td);
    free(pix);
    return tex;
}

static VgxmTexture *create_oled_backdrop(void) {
    /* Pure jet-black OLED stage with ultra-subtle dark technical dot-grid */
    const uint32_t w = 256u, h = 128u;
    uint32_t *pix = (uint32_t *)malloc((size_t)w * h * sizeof(uint32_t));
    if (!pix) return NULL;
    for (uint32_t y = 0; y < h; ++y) {
        for (uint32_t x = 0; x < w; ++x) {
            bool dot = ((x & 15u) == 0u) && ((y & 15u) == 0u);
            uint8_t v = dot ? 26u : 3u;
            pix[y * w + x] = vgxm_rgba8(v, v, (uint8_t)(v + (dot ? 4u : 1u)), 255u);
        }
    }
    VgxmTextureDesc td;
    memset(&td, 0, sizeof(td));
    td.width = w; td.height = h;
    td.format = VGXM_TEX_RGBA8;
    td.domain = VGXM_MEM_CDRAM;
    td.swizzled = true;
    td.min_filter = VGXM_FILTER_LINEAR;
    td.mag_filter = VGXM_FILTER_LINEAR;
    td.wrap_u = VGXM_WRAP_CLAMP;
    td.wrap_v = VGXM_WRAP_CLAMP;
    td.initial_data = pix;
    VgxmTexture *tex = vgxm_texture_create(&td);
    free(pix);
    return tex;
}

static void draw_crosshair(float cx, float cy, uint32_t col) {
    vgxm_2d_rect(cx - 7.0f, cy, 15.0f, 1.0f, col);
    vgxm_2d_rect(cx, cy - 7.0f, 1.0f, 15.0f, col);
}

void vgxm_intro_desc_defaults(VgxmIntroDesc *desc) {
    if (!desc) return;
    memset(desc, 0, sizeof(*desc));
    desc->duration_sec = 2.4f;
    desc->skippable = true;
    desc->subtitle = NULL;
    desc->capture_bmp_path = NULL;
}

VgxmResult vgxm_play_intro(const VgxmIntroDesc *desc) {
    if (!g_vgxm.initialized || g_vgxm.in_frame) {
        vgxm_report_error(VGXM_ERR_VALIDATION, "vgxm_play_intro",
                          "must be called after vgxm_init() and outside vgxm_begin_frame()");
        return VGXM_ERR_NOT_INIT;
    }

    VgxmIntroDesc d;
    if (desc) d = *desc; else vgxm_intro_desc_defaults(&d);
    if (d.duration_sec < 0.5f) d.duration_sec = 2.4f;

    const bool had_2d = vgxm_2d_is_initialized();
    if (!had_2d && vgxm_2d_init() != VGXM_OK) return VGXM_ERR_SHADER;

    VgxmTexture *backdrop_tex = create_oled_backdrop();
    VgxmTexture *wordmark_tex = create_wipeout_wordmark_dark();

    const uint32_t total_frames  = (uint32_t)(d.duration_sec * 60.0f);
    const uint32_t capture_frame = (total_frames * 60u) / 100u;
    bool captured = false;

    const uint32_t skip_mask = SCE_CTRL_CROSS | SCE_CTRL_CIRCLE | SCE_CTRL_START;

    if (backdrop_tex && wordmark_tex) {
        for (uint32_t f = 0; f < total_frames; ++f) {
            if (d.skippable && f > 12u) {
                SceCtrlData ctrl;
                memset(&ctrl, 0, sizeof(ctrl));
                if (sceCtrlPeekBufferPositive(0, &ctrl, 1) > 0 && (ctrl.buttons & skip_mask)) {
                    break;
                }
            }

            float p = (float)f / (float)(total_frames > 1u ? (total_frames - 1u) : 1u);
            float e_frame = ease_out_quint(p / 0.34f);
            float e_title = ease_out_quint((p - 0.12f) / 0.32f);

            float fade_alpha = 0.0f;
            if (p < 0.08f)      fade_alpha = 1.0f - (p / 0.08f);
            else if (p > 0.85f) fade_alpha = (p - 0.85f) / 0.15f;

            vgxm_begin_frame();
            VgxmClear clr = { true, 0.012f, 0.012f, 0.016f, 1.0f, false, 1.0f, false, 0 };
            vgxm_begin_pass(NULL, &clr);

            vgxm_2d_begin();

            /* 1. Pure Jet-Black OLED Stage with Subtle Architectural Dot-Grid */
            vgxm_2d_sprite(backdrop_tex, 0.0f, 0.0f,
                           (float)VGXM_DISPLAY_WIDTH, (float)VGXM_DISPLAY_HEIGHT,
                           0.0f, 0.0f, 1.0f, 1.0f, 0xFFFFFFFFu);

            uint32_t line_col   = vgxm_rgba8(235u, 240u, 248u, (uint8_t)(52.0f * e_frame));
            uint32_t mark_col   = vgxm_rgba8(240u, 244u, 250u, (uint8_t)(165.0f * e_frame));
            uint32_t orange_col = vgxm_rgba8(255u,  54u,  20u, (uint8_t)(245.0f * e_frame));

            /* 2. Swiss Hairline Framing Rules & 4 Corner Registration Crosshairs */
            float fw = 904.0f * e_frame;
            vgxm_2d_rect(28.0f, 24.0f, fw, 1.0f, line_col);
            vgxm_2d_rect(932.0f - fw, 520.0f, fw, 1.0f, line_col);
            draw_crosshair(28.0f,  24.0f,  mark_col);
            draw_crosshair(932.0f, 24.0f,  mark_col);
            draw_crosshair(28.0f,  520.0f, mark_col);
            draw_crosshair(932.0f, 520.0f, mark_col);

            if (e_frame > 0.05f) {
                /* Top-left Vermilion + white technical registration block */
                vgxm_2d_rect(46.0f, 38.0f, 14.0f, 14.0f, orange_col);
                vgxm_2d_rect(66.0f, 38.0f,  4.0f, 14.0f, mark_col);
                vgxm_2d_rect(74.0f, 38.0f,  2.0f, 14.0f, line_col);

                /* Top-right minimal technical hairline bars */
                vgxm_2d_rect(868.0f, 44.0f, 46.0f, 2.0f, line_col);
                vgxm_2d_rect(900.0f, 38.0f, 14.0f, 3.0f, orange_col);

                /* Bottom-right sequentially lit 6-bar telemetry meter */
                for (int t = 0; t < 6; ++t) {
                    float tp = clamp01((p - (0.16f + (float)t * 0.035f)) / 0.08f);
                    if (tp > 0.02f) {
                        uint32_t col = (t == 5)
                            ? vgxm_rgba8(255u,  54u,  20u, (uint8_t)(245.0f * tp))
                            : vgxm_rgba8(230u, 236u, 245u, (uint8_t)((60.0f + (float)t * 16.0f) * tp));
                        vgxm_2d_rect(856.0f + (float)t * 10.0f, 500.0f, 5.0f, 9.0f, col);
                    }
                }
            }

            /* 3. Bottom-Left Slanted Designers-Republic "/// VITA [GXM]" Wordmark */
            if (e_title > 0.005f) {
                uint8_t wa = (uint8_t)(255.0f * clamp01(e_title));
                float slide_x = (1.0f - e_title) * 28.0f;
                const float wm_w = 436.0f;
                const float wm_h = 109.0f;
                vgxm_2d_sprite(wordmark_tex,
                               44.0f - slide_x,
                               394.0f,
                               wm_w, wm_h,
                               0.0f, 0.0f, 1.0f, 1.0f,
                               vgxm_rgba8(255u, 255u, 255u, wa));
            }

            if (fade_alpha > 0.005f) {
                uint8_t fa = (uint8_t)(255.0f * clamp01(fade_alpha));
                vgxm_2d_rect(0.0f, 0.0f, (float)VGXM_DISPLAY_WIDTH, (float)VGXM_DISPLAY_HEIGHT,
                             vgxm_rgba8(0u, 0u, 0u, fa));
            }

            vgxm_2d_end();
            vgxm_end_pass();
            vgxm_end_frame();

            if (d.capture_bmp_path && !captured && f >= capture_frame) {
                vgxm_save_screenshot_bmp(d.capture_bmp_path);
                captured = true;
            }
        }
    }

    vgxm_wait_idle();
    if (wordmark_tex) vgxm_texture_destroy(wordmark_tex);
    if (backdrop_tex) vgxm_texture_destroy(backdrop_tex);
    if (!had_2d) vgxm_2d_shutdown();
    vgxm_defer_flush_all();
    return VGXM_OK;
}
