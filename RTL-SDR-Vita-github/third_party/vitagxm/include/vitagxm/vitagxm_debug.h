/* SPDX-License-Identifier: MIT */
#ifndef VITAGXM_DEBUG_H
#define VITAGXM_DEBUG_H

#include "vitagxm.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Screen corner placement for VitaGXM's 1-line profiler HUD. */
typedef enum {
    VGXM_DEBUG_TOP_LEFT     = 0,
    VGXM_DEBUG_TOP_RIGHT    = 1,
    VGXM_DEBUG_BOTTOM_LEFT  = 2,
    VGXM_DEBUG_BOTTOM_RIGHT = 3
} VgxmDebugCorner;

/**
 * Draw a compact pure-MIT performance & memory telemetry HUD (FPS, frame CPU ms,
 * active resolution, draw/vertex counts, CDRAM/LPDDR pool bars, transient peak, and
 * validation error status) directly inside any active render pass.
 *
 * Lazily initializes vgxm_2d if not already initialized, and works both standalone
 * (before vgxm_end_pass()) or inside an existing vgxm_2d_begin()/vgxm_2d_end() batch.
 * Dead-code strips to 0 bytes in builds that never call it.
 */
void vgxm_debug_draw_hud(VgxmDebugCorner corner);

#ifdef __cplusplus
}
#endif

#endif /* VITAGXM_DEBUG_H */
