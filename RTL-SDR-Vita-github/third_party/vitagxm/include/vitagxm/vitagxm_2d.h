/* SPDX-License-Identifier: MIT */
#ifndef VITAGXM_2D_H
#define VITAGXM_2D_H

#include "vitagxm.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Pack R, G, B, A bytes (0..255) into VitaGXM's ABGR8 color format used by 2D helpers. */
static inline uint32_t vgxm_rgba8(uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    return ((uint32_t)a << 24) | ((uint32_t)b << 16) | ((uint32_t)g << 8) | (uint32_t)r;
}

/**
 * Initialize the built-in 2D sprite, rectangle, and 8x8 bitmap debug font batcher.
 * Uses embedded pure-MIT precompiled shaders (zero external dependencies).
 * Must be called after vgxm_init().
 */
VgxmResult vgxm_2d_init(void);

/** Release 2D batcher resources (safe to call before vgxm_shutdown()). */
void vgxm_2d_shutdown(void);

/** Begin a 2D overlay batch inside an active render pass (coordinates in top-left pixels). */
void vgxm_2d_begin(void);

/** Queue a solid RGBA rectangle in screen pixels. */
void vgxm_2d_rect(float x, float y, float w, float h, uint32_t abgr);

/** Queue a textured quad (pass NULL for solid white). */
void vgxm_2d_sprite(const VgxmTexture *tex,
                    float x, float y, float w, float h,
                    float u0, float v0, float u1, float v1,
                    uint32_t abgr);

/** Draw crisp ASCII text using the built-in 8x8 monochrome bitmap font. */
void vgxm_2d_text(float x, float y, float scale, uint32_t abgr, const char *text);

/** Formatted printf-style helper for vgxm_2d_text(). */
void vgxm_2d_printf(float x, float y, float scale, uint32_t abgr, const char *fmt, ...)
#if defined(__GNUC__) || defined(__clang__)
    __attribute__((format(printf, 5, 6)))
#endif
;

/** Flush queued 2D quads immediately via VitaGXM's transient ring. */
void vgxm_2d_flush(void);

/** Flush and finish the 2D overlay batch. */
void vgxm_2d_end(void);

/**
 * Access VitaGXM's embedded pure-MIT 2D batch shader bytecode (.gxp).
 * Useful for custom 2D/UI renderers (such as backends/imgui_impl_vitagxm.cpp)
 * without requiring external shader files or runtime Cg compilation.
 */
void vgxm_builtin_2d_shaders(const void **out_vs_gxp, size_t *out_vs_size,
                             const void **out_fs_gxp, size_t *out_fs_size);

#ifdef __cplusplus
}
#endif

#endif /* VITAGXM_2D_H */
