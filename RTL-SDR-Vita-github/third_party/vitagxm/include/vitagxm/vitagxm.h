/* SPDX-License-Identifier: MIT */
#ifndef VITAGXM_H
#define VITAGXM_H

#include "vitagxm_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/* =========================================================================
 * Lifecycle, Validation & Frame Management
 * ========================================================================= */

/** Register an optional error/validation callback (safe to call before vgxm_init()). */
void vgxm_set_error_callback(VgxmErrorCallback cb);

/** Populate a VgxmDesc with balanced Vita defaults (16 MiB PB, 48 MiB CDRAM pool, VSync on). */
void vgxm_desc_defaults(VgxmDesc *desc);

/** Initialize SceGxm, triple-buffered 960x544 swapchain, shader patcher, and O(1) memory pools. */
VgxmResult vgxm_init(const VgxmDesc *desc);

/** Wait for GPU idle, release all pools and swapchain memory, and terminate SceGxm cleanly. */
void vgxm_shutdown(void);

/** Begin a frame (rotates transient ring slot and retires completed deferred frees). */
VgxmResult vgxm_begin_frame(void);

/** Present the active swapchain backbuffer via SceDisplay and update frame telemetry. */
VgxmResult vgxm_end_frame(void);

/** Block until all submitted GPU work completes. */
void vgxm_wait_idle(void);

/** Enable or disable VSync on display queue presentation. */
void vgxm_set_vsync(bool enabled);

/**
 * Configure hardware YUV color-space conversion profile for CSC slot `csc_index` (0 or 1).
 * VitaGXM defaults CSC0 to BT.601 Standard and CSC1 to BT.709 Standard during vgxm_init().
 */
VgxmResult vgxm_set_yuv_profile(uint32_t csc_index, SceGxmYuvProfile profile);

/**
 * Change internal render resolution dynamically (must be called outside vgxm_begin_frame()).
 * Pass (0, 0) or (960, 544) to restore native 960x544 rendering with zero extra FBO overhead.
 * When scaled (e.g. 720x408), vgxm_begin_pass(NULL, ...) renders to the scaled target and
 * vgxm_end_frame() automatically bilinearly upscales to 960x544 unless vgxm_begin_native_pass() was used.
 */
VgxmResult vgxm_set_render_resolution(uint32_t width, uint32_t height);

/** Query the active internal render resolution (returns 960x544 when unscaled). */
void vgxm_get_render_resolution(uint32_t *out_w, uint32_t *out_h);

/** Copy the latest frame telemetry and GPU pool usage statistics. */
void vgxm_get_stats(VgxmStats *out_stats);

/**
 * Save the most recently presented 960x544 swapchain framebuffer to a 24-bit BMP file.
 * Waits for GPU idle first so the capture is tear-free and safe during live rendering.
 */
VgxmResult vgxm_save_screenshot_bmp(const char *path);

/** Populate VgxmIntroDesc with defaults (2.4s duration, skippable). */
void vgxm_intro_desc_defaults(VgxmIntroDesc *desc);

/**
 * Play VitaGXM's optional built-in minimalist splash animation.
 * Uses embedded pure-MIT 2D shaders and releases 100% of its temporary GPU memory before returning.
 * Pass NULL for default settings. Call after vgxm_init() and outside vgxm_begin_frame().
 */
VgxmResult vgxm_play_intro(const VgxmIntroDesc *desc);

/* =========================================================================
 * Render Targets (Offscreen FBOs) & Render Passes
 * ========================================================================= */

/** Populate a VgxmTargetDesc with balanced defaults (RGBA8 + depth in CDRAM, 4 scenes/frame). */
void vgxm_target_desc_defaults(VgxmTargetDesc *desc, uint32_t width, uint32_t height);

/** Create an offscreen render target usable as both a pass destination and a texture. */
VgxmTarget *vgxm_target_create(const VgxmTargetDesc *desc);

/** Destroy an offscreen render target (safely deferred until GPU frames retire). */
void vgxm_target_destroy(VgxmTarget *target);

/** Borrow the sampleable VgxmTexture backing a target's color surface (NULL if depth_only). */
const VgxmTexture *vgxm_target_texture(const VgxmTarget *target);

/** Borrow the sampleable depth texture for a depth_sampleable target (NULL otherwise). */
const VgxmTexture *vgxm_target_depth_texture(const VgxmTarget *target);

/** Query offscreen target dimensions (NULL returns 960x544 swapchain dimensions). */
void vgxm_target_size(const VgxmTarget *target, uint32_t *out_w, uint32_t *out_h);

/** Query offscreen target color format (NULL returns VGXM_COLOR_RGBA8). */
VgxmColorFormat vgxm_target_color_format(const VgxmTarget *target);

/**
 * Begin a render pass targeting `target`, or pass NULL for the active main render resolution
 * (native 960x544 by default, or the scaled internal target when render_width/render_height are set).
 * Depth/stencil clears use SGX543 tile background clear when clear_depth/clear_stencil is set;
 * color clears use the built-in pure-MIT fullscreen clear pipeline.
 */
VgxmResult vgxm_begin_pass(VgxmTarget *target, const VgxmClear *clear);

/**
 * Begin a native 960x544 swapchain pass explicitly (e.g. for crisp native-resolution HUD/UI
 * on top of a scaled 3D scene). When `blit_scaled` is true and internal resolution scaling is
 * active, automatically blits the scaled scene fullscreen before returning so you can draw
 * crisp 960x544 2D/ImGui/debug overlays right on top, then call vgxm_end_pass().
 */
VgxmResult vgxm_begin_native_pass(bool blit_scaled);

/**
 * Issue a mid-pass color, depth, and/or stencil clear respecting the active scissor rectangle.
 * Useful for GameCube/PS2 scissored EFB clears or multi-layer UI passes.
 */
void vgxm_clear(const VgxmClear *clear);

/** End the active render pass (issues sceGxmEndScene). */
VgxmResult vgxm_end_pass(void);

/**
 * Optional: override the built-in fullscreen clear shaders with custom vertex & fragment shaders.
 * Vertex shader: `float2 a_pos, uniform float u_depth, out float4 o_pos : POSITION`
 * Fragment shader: `uniform float4 u_color : COLOR`
 */
VgxmResult vgxm_set_clear_shaders(const VgxmShader *vert, const VgxmShader *frag);

/* =========================================================================
 * Static Buffers & Per-Frame Transient Ring
 * ========================================================================= */

/** Allocate a resident GPU buffer (static VBO or IBO) in CDRAM or LPDDR. */
VgxmBuffer *vgxm_buffer_create(const VgxmBufferDesc *desc);

/** Copy bytes into a resident GPU buffer (uses hardware DMAC for large transfers >= 16 KiB). */
VgxmResult vgxm_buffer_update(VgxmBuffer *buf, size_t offset, const void *data, size_t bytes);

/** Return CPU-writable GPU-mapped pointer to a static buffer. */
void *vgxm_buffer_ptr(const VgxmBuffer *buf);

/** Return buffer size in bytes. */
size_t vgxm_buffer_size(const VgxmBuffer *buf);

/** Destroy a resident GPU buffer (safely deferred until in-flight GPU frames finish). */
void vgxm_buffer_destroy(VgxmBuffer *buf);

/**
 * Allocate temporary vertex/index/UBO bytes from the current frame's triple-buffered LPDDR ring.
 * Valid until vgxm_end_frame() for the current frame. Returns NULL on overflow.
 */
void *vgxm_alloc_transient(size_t bytes, size_t align);

/* =========================================================================
 * Textures
 * ========================================================================= */

/** Create a GPU texture in CDRAM or LPDDR (auto Morton-swizzles if swizzled && !pre_swizzled). */
VgxmTexture *vgxm_texture_create(const VgxmTextureDesc *desc);

/** Upload/replace mip level `mip` (0 = base level). Auto Morton-swizzles linear input if swizzled && !pre_swizzled. */
VgxmResult vgxm_texture_update(VgxmTexture *tex, uint32_t mip, const void *pixels, size_t bytes);

/**
 * Update a rectangular sub-region of mip 0 of an uncompressed texture (linear or swizzled).
 * `src_row_pitch_bytes == 0` assumes tightly packed rows (`w * bpp`).
 */
VgxmResult vgxm_texture_update_rect(VgxmTexture *tex, uint32_t x, uint32_t y,
                                    uint32_t w, uint32_t h,
                                    const void *pixels, uint32_t src_row_pitch_bytes);

/** Replace the 256-entry RGBA8 palette on a VGXM_TEX_P8_RGBA paletted texture. */
VgxmResult vgxm_texture_set_palette(VgxmTexture *tex, const uint32_t *palette_rgba);

/**
 * Generate and upload a full 2x2 box-filtered mipmap chain from linear RGBA8 level-0 pixels
 * into a VGXM_TEX_RGBA8 texture created with `mip_levels > 1`.
 */
VgxmResult vgxm_texture_generate_mipmaps(VgxmTexture *tex, const void *base_rgba8);

/** Configure texture filtering and wrap modes. */
void vgxm_texture_set_sampler(VgxmTexture *tex, VgxmFilter min_f, VgxmFilter mag_f,
                              VgxmWrap wrap_u, VgxmWrap wrap_v);

/**
 * Configure hardware mipmap filtering and LOD bias (0..63; 31 = neutral 0.0 bias on SGX543,
 * < 31 sharper / negative bias, > 31 softer / positive bias).
 */
void vgxm_texture_set_mip_filter(VgxmTexture *tex, VgxmMipFilter mip_filter, uint32_t lod_bias);

/** Query the current raw SceGxm LOD bias register value (0..63). */
uint32_t vgxm_texture_get_lod_bias(const VgxmTexture *tex);

/** Create a 6-face swizzled cubemap texture (+X, -X, +Y, -Y, +Z, -Z) for samplerCUBE. */
VgxmTexture *vgxm_texture_create_cube(const VgxmCubeTextureDesc *desc);

/** Upload/replace mip level `mip` of cubemap face `face` (auto Morton-swizzles unless pre_swizzled). */
VgxmResult vgxm_texture_update_cube_face(VgxmTexture *tex, VgxmCubeFace face, uint32_t mip,
                                         const void *pixels, size_t bytes);

/**
 * Wrap an externally owned GPU-mapped buffer (such as SceAvPlayer YUV420P2 video frames)
 * as a zero-copy VgxmTexture. Destroy with vgxm_texture_destroy() (does not free `gpu_ptr`).
 */
VgxmTexture *vgxm_texture_wrap_external(const VgxmTextureDesc *desc, void *gpu_ptr);

/** Repoint an externally wrapped VgxmTexture to a new GPU-mapped frame buffer with zero copies. */
VgxmResult vgxm_texture_set_external_data(VgxmTexture *tex, void *gpu_ptr);

/** Destroy a texture (safely deferred until in-flight GPU frames finish). */
void vgxm_texture_destroy(VgxmTexture *tex);

/** Access the underlying SceGxmTexture for advanced raw interop. */
const SceGxmTexture *vgxm_texture_raw(const VgxmTexture *tex);

/** Query texture dimensions. */
void vgxm_texture_size(const VgxmTexture *tex, uint32_t *out_w, uint32_t *out_h);

/* =========================================================================
 * Shaders & Precompiled Shader Banks (.gxb)
 * ========================================================================= */

/** Load a binary shader bank produced by tools/vgxm_pack_bank.py (e.g. "app0:shaders.gxb"). */
VgxmBank *vgxm_bank_load_file(const char *path);

/** Load a binary shader bank from an existing memory buffer (copied internally). */
VgxmBank *vgxm_bank_load_mem(const void *data, size_t bytes);

/** Destroy a loaded shader bank (previously created VgxmShaders remain valid). */
void vgxm_bank_destroy(VgxmBank *bank);

/** Look up a precompiled .gxp shader by stem name in `bank` and register it with SceGxm. */
VgxmShader *vgxm_bank_get_shader(const VgxmBank *bank, const char *name, VgxmShaderStage stage);

/** Create a shader directly from raw precompiled .gxp bytes (copied internally). */
VgxmShader *vgxm_shader_from_gxp(const void *gxp_bytes, size_t gxp_size, VgxmShaderStage stage);

/**
 * Compile a Cg shader at runtime via vitaShaRK / SceShaccCg.
 * Requires VITAGXM_ENABLE_RUNTIME_CG=ON and desc.enable_runtime_cg=true.
 * If `cache_path` is non-NULL, loads cached .gxp bytes if present or saves compiled bytes there.
 */
VgxmShader *vgxm_shader_from_cg(const char *cg_source, size_t cg_len,
                                VgxmShaderStage stage, const char *cache_path);

/**
 * Hash-keyed automatic disk-cached variant of vgxm_shader_from_cg().
 * Creates `cache_dir` if needed and stores compiled `.gxp` under `<cache_dir>/<v|f>_<hash16>.gxp`.
 */
VgxmShader *vgxm_shader_from_cg_cached(const char *cache_dir, const char *cg_source, size_t cg_len,
                                       VgxmShaderStage stage);

/** Destroy a shader and unregister it from SceGxmShaderPatcher. */
void vgxm_shader_destroy(VgxmShader *shader);

/** Look up a raw SceGxmProgramParameter by name (returns NULL if absent). */
const SceGxmProgramParameter *vgxm_shader_param(const VgxmShader *shader, const char *name);

/** Resolve a fast VgxmUniform handle once for zero-overhead uniform writes. */
VgxmUniform vgxm_shader_uniform(const VgxmShader *shader, const char *name);

/* =========================================================================
 * Pipelines, Dynamic State, Uniforms & Drawing
 * ========================================================================= */

/** Populate a VgxmPipelineDesc with sensible defaults (LEQUAL depth, no cull, UCHAR4 output, RGBA mask). */
void vgxm_pipeline_desc_defaults(VgxmPipelineDesc *desc);

/** Build a custom SceGxmBlendInfo using VitaGXM's VgxmColorMask flags. */
SceGxmBlendInfo vgxm_make_blend_info(SceGxmBlendFunc color_func,
                                     SceGxmBlendFactor color_src,
                                     SceGxmBlendFactor color_dst,
                                     SceGxmBlendFunc alpha_func,
                                     SceGxmBlendFactor alpha_src,
                                     SceGxmBlendFactor alpha_dst,
                                     uint8_t color_mask);

/** Create a patched vertex+fragment pipeline (all shader patching happens up front here). */
VgxmPipeline *vgxm_pipeline_create(const VgxmPipelineDesc *desc);

/** Destroy a pipeline (safely deferred). */
void vgxm_pipeline_destroy(VgxmPipeline *pipe);

/** Bind a pipeline (state-shadowed: only changed hardware registers are emitted). */
void vgxm_bind_pipeline(const VgxmPipeline *pipe);

/** Invalidate VitaGXM's state shadow cache (call after mixing raw sceGxmSet* calls). */
void vgxm_flush_state_cache(void);

/** Cheap per-draw dynamic register state overrides (state-shadowed, zero shader repatching). */
void vgxm_set_cull(VgxmCullMode cull);
void vgxm_set_depth_state(bool depth_test, bool depth_write, VgxmDepthFunc func);
void vgxm_set_depth_bias(int32_t factor, int32_t units);
void vgxm_set_stencil_state(const VgxmStencilDesc *stencil);
void vgxm_set_stencil_ref(uint8_t front_ref, uint8_t back_ref);
void vgxm_set_polygon_mode(VgxmPolygonMode mode);
void vgxm_set_line_width(uint32_t width);

/** Set viewport in top-left pixel coordinates (handles Vita NDC Y-flip automatically). */
void vgxm_set_viewport(float x, float y, float w, float h, float zmin, float zmax);

/** Set scissor clip rectangle in top-left pixel coordinates. */
void vgxm_set_scissor(uint32_t x, uint32_t y, uint32_t w, uint32_t h);

/** Bind a GPU-mapped vertex stream pointer (from vgxm_buffer_ptr() or vgxm_alloc_transient()). */
void vgxm_bind_vertex_stream(uint32_t stream_index, const void *ptr);

/** Bind a texture to a fragment texture unit (0..15). */
void vgxm_bind_texture(uint32_t unit, const VgxmTexture *tex);

/** Bind a texture to a vertex texture unit (0..15, for vertex fetch / displacement). */
void vgxm_bind_vertex_texture(uint32_t unit, const VgxmTexture *tex);

/**
 * Bind an explicit Uniform Buffer Object (Cg `BUFFER[buffer_index]`, 0..13) backed by
 * GPU-mapped memory (e.g. vgxm_alloc_transient() or vgxm_buffer_ptr()).
 */
void vgxm_bind_vertex_ubo(uint32_t buffer_index, const void *gpu_ptr);
void vgxm_bind_fragment_ubo(uint32_t buffer_index, const void *gpu_ptr);

/**
 * Reserve a fresh default uniform buffer for the currently bound vertex or fragment program.
 * Note (native SceGxm semantics): each reserve allocates a new uninitialized block in the ring,
 * so write all active uniforms for that stage after reserving; if uniforms did not change on the
 * same bound pipeline, skip reserving to reuse the previous uniform block.
 */
void *vgxm_reserve_vertex_uniforms(void);
void *vgxm_reserve_fragment_uniforms(void);

/** Write float values into a reserved uniform buffer for `param` (safe no-op if param == NULL). */
void vgxm_uniform_set_floats(void *uniform_buf, const SceGxmProgramParameter *param,
                             const float *values, uint32_t float_count);

/**
 * Fast direct uniform write using a pre-resolved VgxmUniform handle.
 * Writes directly into the reserved float buffer for F32 parameters (skipping driver reflection),
 * falling back to sceGxmSetUniformDataF for non-F32 parameter types.
 */
void vgxm_uniform_write_fast(void *uniform_buf, VgxmUniform uniform,
                             const float *values, uint32_t float_count);

/** Issue an indexed draw call using a GPU-mapped index pointer (static or transient). */
void vgxm_draw_indexed(VgxmPrimitive prim, VgxmIndexType index_type,
                       const void *indices, uint32_t index_count);

/** Issue an instanced indexed draw call (index_count = indices per instance). */
void vgxm_draw_instanced(VgxmPrimitive prim, VgxmIndexType index_type,
                         const void *indices, uint32_t index_count, uint32_t instance_count);

/** Issue a non-indexed draw call using VitaGXM's sequential 16-bit index buffer (supports >65535 verts via stream base offset). */
void vgxm_draw(VgxmPrimitive prim, uint32_t first_vertex, uint32_t vertex_count);

/* =========================================================================
 * Raw SceGxm Escape Hatch
 * ========================================================================= */

SceGxmContext       *vgxm_raw_context(void);
SceGxmShaderPatcher *vgxm_raw_patcher(void);

#ifdef __cplusplus
}
#endif

#endif /* VITAGXM_H */
