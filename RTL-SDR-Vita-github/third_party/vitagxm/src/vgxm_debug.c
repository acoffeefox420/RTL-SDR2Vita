/* SPDX-License-Identifier: MIT */
#include <vitagxm/vitagxm_debug.h>
#include <vitagxm/vitagxm_2d.h>
#include "vgxm_internal.h"

#include <stdio.h>

typedef struct {
    uint64_t last_frame_index;
    uint64_t last_time_us;
    float    dt_ms_ema;
} VgxmDebugState;

static VgxmDebugState g_dbg;

static float clamp01f(float v) {
    if (v < 0.0f) return 0.0f;
    if (v > 1.0f) return 1.0f;
    return v;
}

void vgxm_debug_draw_hud(VgxmDebugCorner corner) {
    if (!g_vgxm.initialized || !g_vgxm.in_pass) return;
    if (!vgxm_2d_is_initialized()) {
        if (vgxm_2d_init() != VGXM_OK) return;
    }

    VgxmStats st;
    vgxm_get_stats(&st);

    uint64_t now_us = sceKernelGetProcessTimeWide();
    if (g_dbg.last_time_us != 0u && st.frame_index != g_dbg.last_frame_index) {
        uint64_t df = st.frame_index - g_dbg.last_frame_index;
        uint64_t dt_us = now_us - g_dbg.last_time_us;
        if (df == 1u && dt_us > 1000u && dt_us < 2000000u) {
            float dt_ms = (float)dt_us * 0.001f;
            if (g_dbg.dt_ms_ema <= 0.1f) g_dbg.dt_ms_ema = dt_ms;
            else g_dbg.dt_ms_ema = g_dbg.dt_ms_ema * 0.80f + dt_ms * 0.20f;
        }
        g_dbg.last_time_us = now_us;
        g_dbg.last_frame_index = st.frame_index;
    } else if (g_dbg.last_time_us == 0u) {
        g_dbg.last_time_us = now_us;
        g_dbg.last_frame_index = st.frame_index;
    }

    const float pass_w = (float)g_vgxm.pass_w;
    const float pass_h = (float)g_vgxm.pass_h;
    const float panel_w = 276.0f;
    const float panel_h = 96.0f;
    const float margin = 12.0f;

    float x = margin;
    float y = margin;
    if (corner == VGXM_DEBUG_TOP_RIGHT || corner == VGXM_DEBUG_BOTTOM_RIGHT) {
        x = pass_w - panel_w - margin;
    }
    if (corner == VGXM_DEBUG_BOTTOM_LEFT || corner == VGXM_DEBUG_BOTTOM_RIGHT) {
        y = pass_h - panel_h - margin;
    }
    if (x < 0.0f) x = 0.0f;
    if (y < 0.0f) y = 0.0f;

    const bool already_in_batch = vgxm_2d_in_batch();
    if (!already_in_batch) {
        vgxm_2d_begin();
    }

    const uint32_t col_bg       = vgxm_rgba8(10, 12, 16, 212);
    const uint32_t col_border   = vgxm_rgba8(54, 62, 76, 220);
    const uint32_t col_accent   = vgxm_rgba8(255, 54, 20, 255); /* Signal Vermilion */
    const uint32_t col_text     = vgxm_rgba8(236, 240, 246, 255);
    const uint32_t col_dim      = vgxm_rgba8(154, 166, 184, 255);
    const uint32_t col_bar_bg   = vgxm_rgba8(30, 36, 46, 230);
    const uint32_t col_bar_cd   = vgxm_rgba8(72, 186, 255, 255);
    const uint32_t col_bar_lp   = vgxm_rgba8(126, 224, 138, 255);
    const uint32_t col_warn     = vgxm_rgba8(255, 82, 54, 255);

    /* Card backdrop + hairline frame + vermilion left telemetry bar */
    vgxm_2d_rect(x, y, panel_w, panel_h, col_bg);
    vgxm_2d_rect(x, y, panel_w, 1.0f, col_border);
    vgxm_2d_rect(x, y + panel_h - 1.0f, panel_w, 1.0f, col_border);
    vgxm_2d_rect(x + panel_w - 1.0f, y, 1.0f, panel_h, col_border);
    vgxm_2d_rect(x, y, 3.0f, panel_h, col_accent);

    uint32_t rw = VGXM_DISPLAY_WIDTH, rh = VGXM_DISPLAY_HEIGHT;
    vgxm_get_render_resolution(&rw, &rh);

    float tx = x + 10.0f;
    float ty = y + 8.0f;
    const float sc = 1.0f;

    /* Row 1: Title + Resolution */
    if (rw != VGXM_DISPLAY_WIDTH || rh != VGXM_DISPLAY_HEIGHT) {
        vgxm_2d_printf(tx, ty, sc, col_accent, "VITAGXM");
        vgxm_2d_printf(tx + 64.0f, ty, sc, col_dim, "%ux%u->960x544", rw, rh);
    } else {
        vgxm_2d_printf(tx, ty, sc, col_accent, "VITAGXM");
        vgxm_2d_printf(tx + 64.0f, ty, sc, col_dim, "960x544 NATIVE");
    }
    ty += 14.0f;

    /* Row 2: FPS + CPU ms */
    float dt_ms = (g_dbg.dt_ms_ema > 0.1f) ? g_dbg.dt_ms_ema : st.frame_cpu_ms;
    float fps = (dt_ms > 0.05f) ? (1000.0f / dt_ms) : 0.0f;
    vgxm_2d_printf(tx, ty, sc, col_text, "FPS %5.1f  CPU %5.2fMS", fps, st.frame_cpu_ms);
    ty += 14.0f;

    /* Row 3: Draws + Vertices */
    vgxm_2d_printf(tx, ty, sc, col_text, "DRW %5u  VTX %7u", st.draws, st.vertices);
    ty += 14.0f;

    /* Row 4: CDRAM pool bar */
    float cd_used_mb = (float)st.cdram_used_bytes / (1024.0f * 1024.0f);
    float cd_tot_mb  = (float)st.cdram_total_bytes / (1024.0f * 1024.0f);
    float cd_frac    = (st.cdram_total_bytes > 0u)
                       ? clamp01f((float)st.cdram_used_bytes / (float)st.cdram_total_bytes)
                       : 0.0f;
    vgxm_2d_printf(tx, ty, sc, col_dim, "CDRAM %4.1f/%4.1fM", cd_used_mb, cd_tot_mb);
    vgxm_2d_rect(tx + 146.0f, ty + 1.0f, 110.0f, 6.0f, col_bar_bg);
    vgxm_2d_rect(tx + 146.0f, ty + 1.0f, 110.0f * cd_frac, 6.0f, col_bar_cd);
    ty += 14.0f;

    /* Row 5: LPDDR pool bar */
    float lp_used_mb = (float)st.lpddr_used_bytes / (1024.0f * 1024.0f);
    float lp_tot_mb  = (float)st.lpddr_total_bytes / (1024.0f * 1024.0f);
    float lp_frac    = (st.lpddr_total_bytes > 0u)
                       ? clamp01f((float)st.lpddr_used_bytes / (float)st.lpddr_total_bytes)
                       : 0.0f;
    vgxm_2d_printf(tx, ty, sc, col_dim, "LPDDR %4.1f/%4.1fM", lp_used_mb, lp_tot_mb);
    vgxm_2d_rect(tx + 146.0f, ty + 1.0f, 110.0f, 6.0f, col_bar_bg);
    vgxm_2d_rect(tx + 146.0f, ty + 1.0f, 110.0f * lp_frac, 6.0f, col_bar_lp);
    ty += 14.0f;

    /* Row 6: Transient ring + validation errors */
    float tr_kb = (float)st.transient_peak_bytes / 1024.0f;
    vgxm_2d_printf(tx, ty, sc, col_dim, "RING %6.1fK", tr_kb);
    if (st.validation_errors > 0u) {
        vgxm_2d_printf(tx + 112.0f, ty, sc, col_warn, "VAL_ERR:%u", st.validation_errors);
    } else {
        vgxm_2d_printf(tx + 112.0f, ty, sc, col_dim, "SKIP:%u", st.redundant_skips);
    }

    if (!already_in_batch) {
        vgxm_2d_end();
    }
}
