/* SPDX-License-Identifier: MIT */
#include "vgxm_internal.h"
#include <vitagxm/vitagxm_2d.h>

static uint32_t color_fmt_bpp(VgxmColorFormat fmt) {
    switch (fmt) {
    case VGXM_COLOR_RGB565:
    case VGXM_COLOR_R16F:    return 2u;
    case VGXM_COLOR_RGBA16F: return 8u;
    case VGXM_COLOR_RGBA8:
    default:                 return 4u;
    }
}

static SceGxmColorFormat to_gxm_color_fmt(VgxmColorFormat fmt) {
    switch (fmt) {
    case VGXM_COLOR_RGB565:  return SCE_GXM_COLOR_FORMAT_U5U6U5_RGB;
    case VGXM_COLOR_RGBA16F: return SCE_GXM_COLOR_FORMAT_F16F16F16F16_ABGR;
    case VGXM_COLOR_R16F:    return SCE_GXM_COLOR_FORMAT_F16_R;
    case VGXM_COLOR_RGBA8:
    default:                 return SCE_GXM_COLOR_FORMAT_A8B8G8R8;
    }
}

static SceGxmTextureFormat color_fmt_to_tex_fmt(VgxmColorFormat fmt) {
    switch (fmt) {
    case VGXM_COLOR_RGB565:  return SCE_GXM_TEXTURE_FORMAT_U5U6U5_RGB;
    case VGXM_COLOR_RGBA16F: return SCE_GXM_TEXTURE_FORMAT_F16F16F16F16_ABGR;
    case VGXM_COLOR_R16F:    return SCE_GXM_TEXTURE_FORMAT_F16_R;
    case VGXM_COLOR_RGBA8:
    default:                 return SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR;
    }
}

static VgxmTextureFormat color_fmt_to_vgxm_tex(VgxmColorFormat fmt) {
    switch (fmt) {
    case VGXM_COLOR_RGB565:  return VGXM_TEX_RGB565;
    case VGXM_COLOR_RGBA16F: return VGXM_TEX_RGBA16F;
    case VGXM_COLOR_R16F:    return VGXM_TEX_R16F;
    case VGXM_COLOR_RGBA8:
    default:                 return VGXM_TEX_RGBA8;
    }
}

void vgxm_target_desc_defaults(VgxmTargetDesc *desc, uint32_t width, uint32_t height) {
    if (!desc) return;
    memset(desc, 0, sizeof(*desc));
    desc->width = width;
    desc->height = height;
    desc->with_depth = true;
    desc->swizzled = false;
    desc->domain = VGXM_MEM_CDRAM;
    desc->msaa = SCE_GXM_MULTISAMPLE_NONE;
    desc->depth_only = false;
    desc->depth_sampleable = false;
    desc->preserve_depth = false;
    desc->scenes_per_frame = 4u;
    desc->color_format = VGXM_COLOR_RGBA8;
}

VgxmTarget *vgxm_target_create(const VgxmTargetDesc *desc) {
    if (!g_vgxm.initialized || !desc || desc->width == 0u || desc->height == 0u) {
        vgxm_report_error(VGXM_ERR_INVALID_ARG, "vgxm_target_create", "invalid target dimensions or not initialized");
        return NULL;
    }
    if (desc->depth_only && !desc->with_depth && !desc->depth_sampleable) {
        vgxm_report_error(VGXM_ERR_VALIDATION, "vgxm_target_create", "depth_only target requires with_depth or depth_sampleable");
        return NULL;
    }

    VgxmTarget *t = (VgxmTarget *)calloc(1, sizeof(VgxmTarget));
    if (!t) return NULL;

    t->width = desc->width;
    t->height = desc->height;
    t->stride = (uint32_t)vgxm_align_up(desc->width, 64u);
    t->scenes_per_frame = desc->scenes_per_frame ? desc->scenes_per_frame : 4u;
    if (t->scenes_per_frame > 8u) {
        vgxm_report_error(VGXM_ERR_VALIDATION, "vgxm_target_create",
                          "SceGxm limits scenes_per_frame to 8 per render target; clamping to 8");
        t->scenes_per_frame = 8u;
    }
    t->color_format = desc->color_format;
    t->has_color = !desc->depth_only;
    t->with_depth = desc->with_depth || desc->depth_only || desc->depth_sampleable;
    t->depth_sampleable = desc->depth_sampleable;
    t->preserve_depth = desc->preserve_depth;
    t->msaa = desc->msaa;

    SceGxmRenderTargetParams rt_params;
    memset(&rt_params, 0, sizeof(rt_params));
    rt_params.flags = 0;
    rt_params.width = t->width;
    rt_params.height = t->height;
    rt_params.scenesPerFrame = t->scenes_per_frame;
    rt_params.multisampleMode = t->msaa;
    rt_params.multisampleLocations = 0;
    rt_params.driverMemBlock = -1;

    if (sceGxmCreateRenderTarget(&rt_params, &t->rt) < 0) {
        vgxm_report_error(VGXM_ERR_GXM, "vgxm_target_create", "sceGxmCreateRenderTarget failed");
        free(t);
        return NULL;
    }

    if (t->has_color) {
        const uint32_t bpp = color_fmt_bpp(t->color_format);
        const size_t color_bytes = (size_t)t->stride * t->height * bpp;
        if (vgxm_pool_alloc(desc->domain, color_bytes, 64u, &t->color_alloc) != VGXM_OK) {
            sceGxmDestroyRenderTarget(t->rt);
            free(t);
            return NULL;
        }
        memset(t->color_alloc.ptr, 0, color_bytes);

        SceGxmColorSurfaceType surf_type = desc->swizzled ? SCE_GXM_COLOR_SURFACE_SWIZZLED
                                                          : SCE_GXM_COLOR_SURFACE_LINEAR;
        SceGxmOutputRegisterSize reg_sz = (t->color_format == VGXM_COLOR_RGBA16F)
                                              ? SCE_GXM_OUTPUT_REGISTER_SIZE_64BIT
                                              : SCE_GXM_OUTPUT_REGISTER_SIZE_32BIT;
        if (sceGxmColorSurfaceInit(&t->color_surface,
                                   to_gxm_color_fmt(t->color_format),
                                   surf_type,
                                   (t->msaa == SCE_GXM_MULTISAMPLE_NONE) ? SCE_GXM_COLOR_SURFACE_SCALE_NONE
                                                                         : SCE_GXM_COLOR_SURFACE_SCALE_MSAA_DOWNSCALE,
                                   reg_sz,
                                   t->width,
                                   t->height,
                                   t->stride,
                                   t->color_alloc.ptr) < 0) {
            vgxm_report_error(VGXM_ERR_GXM, "vgxm_target_create", "sceGxmColorSurfaceInit failed");
            vgxm_pool_free(&t->color_alloc);
            sceGxmDestroyRenderTarget(t->rt);
            free(t);
            return NULL;
        }

        t->color_tex.width = t->width;
        t->color_tex.height = t->height;
        t->color_tex.stride = t->stride;
        t->color_tex.mip_levels = 1;
        t->color_tex.format = color_fmt_to_vgxm_tex(t->color_format);
        t->color_tex.swizzled = desc->swizzled;
        t->color_tex.borrowed = true;
        t->color_tex.min_filter = VGXM_FILTER_LINEAR;
        t->color_tex.mag_filter = VGXM_FILTER_LINEAR;
        t->color_tex.wrap_u = VGXM_WRAP_CLAMP;
        t->color_tex.wrap_v = VGXM_WRAP_CLAMP;

        SceGxmTextureFormat gxm_tf = color_fmt_to_tex_fmt(t->color_format);
        if (desc->swizzled) {
            sceGxmTextureInitSwizzled(&t->color_tex.gxm_tex, t->color_alloc.ptr,
                                      gxm_tf, t->width, t->height, 0);
        } else {
            sceGxmTextureInitLinearStrided(&t->color_tex.gxm_tex, t->color_alloc.ptr,
                                           gxm_tf, t->width, t->height, t->stride * bpp);
        }
        sceGxmTextureSetMinFilter(&t->color_tex.gxm_tex, SCE_GXM_TEXTURE_FILTER_LINEAR);
        sceGxmTextureSetMagFilter(&t->color_tex.gxm_tex, SCE_GXM_TEXTURE_FILTER_LINEAR);
        sceGxmTextureSetUAddrMode(&t->color_tex.gxm_tex, SCE_GXM_TEXTURE_ADDR_CLAMP);
        sceGxmTextureSetVAddrMode(&t->color_tex.gxm_tex, SCE_GXM_TEXTURE_ADDR_CLAMP);
    }

    if (t->with_depth) {
        const uint32_t dw = (uint32_t)vgxm_align_up(t->width, SCE_GXM_TILE_SIZEX);
        const uint32_t dh = (uint32_t)vgxm_align_up(t->height, SCE_GXM_TILE_SIZEY);
        uint32_t samples = dw * dh;
        if (t->msaa == SCE_GXM_MULTISAMPLE_4X) samples *= 4u;
        else if (t->msaa == SCE_GXM_MULTISAMPLE_2X) samples *= 2u;

        if (vgxm_pool_alloc(desc->domain, (size_t)samples * 4u, 64u, &t->depth_alloc) != VGXM_OK) {
            vgxm_pool_free(&t->color_alloc);
            sceGxmDestroyRenderTarget(t->rt);
            free(t);
            return NULL;
        }

        SceGxmDepthStencilFormat ds_fmt = t->depth_sampleable ? SCE_GXM_DEPTH_STENCIL_FORMAT_DF32M
                                                              : SCE_GXM_DEPTH_STENCIL_FORMAT_S8D24;
        SceGxmDepthStencilSurfaceType ds_type = t->depth_sampleable ? SCE_GXM_DEPTH_STENCIL_SURFACE_LINEAR
                                                                    : SCE_GXM_DEPTH_STENCIL_SURFACE_TILED;
        uint32_t ds_stride = (t->msaa == SCE_GXM_MULTISAMPLE_4X) ? (dw * 2u) : dw;

        if (sceGxmDepthStencilSurfaceInit(&t->depth_surface,
                                          ds_fmt,
                                          ds_type,
                                          ds_stride,
                                          t->depth_alloc.ptr,
                                          NULL) < 0) {
            vgxm_report_error(VGXM_ERR_GXM, "vgxm_target_create", "sceGxmDepthStencilSurfaceInit failed");
            vgxm_pool_free(&t->depth_alloc);
            vgxm_pool_free(&t->color_alloc);
            sceGxmDestroyRenderTarget(t->rt);
            free(t);
            return NULL;
        }

        if (t->depth_sampleable || t->preserve_depth) {
            sceGxmDepthStencilSurfaceSetForceStoreMode(&t->depth_surface, SCE_GXM_DEPTH_STENCIL_FORCE_STORE_ENABLED);
        }
        if (t->preserve_depth) {
            sceGxmDepthStencilSurfaceSetForceLoadMode(&t->depth_surface, SCE_GXM_DEPTH_STENCIL_FORCE_LOAD_ENABLED);
        }

        if (t->depth_sampleable) {
            t->depth_tex.width = t->width;
            t->depth_tex.height = t->height;
            t->depth_tex.stride = ds_stride;
            t->depth_tex.mip_levels = 1;
            t->depth_tex.borrowed = true;
            t->depth_tex.min_filter = VGXM_FILTER_NEAREST;
            t->depth_tex.mag_filter = VGXM_FILTER_NEAREST;
            t->depth_tex.wrap_u = VGXM_WRAP_CLAMP;
            t->depth_tex.wrap_v = VGXM_WRAP_CLAMP;

            sceGxmTextureInitLinearStrided(&t->depth_tex.gxm_tex, t->depth_alloc.ptr,
                                           SCE_GXM_TEXTURE_FORMAT_DF32M,
                                           t->width, t->height, ds_stride * 4u);
            sceGxmTextureSetMinFilter(&t->depth_tex.gxm_tex, SCE_GXM_TEXTURE_FILTER_POINT);
            sceGxmTextureSetMagFilter(&t->depth_tex.gxm_tex, SCE_GXM_TEXTURE_FILTER_POINT);
            sceGxmTextureSetUAddrMode(&t->depth_tex.gxm_tex, SCE_GXM_TEXTURE_ADDR_CLAMP);
            sceGxmTextureSetVAddrMode(&t->depth_tex.gxm_tex, SCE_GXM_TEXTURE_ADDR_CLAMP);
        }
    }

    return t;
}

static void target_free_now(void *obj) {
    VgxmTarget *t = (VgxmTarget *)obj;
    if (!t) return;
    if (t->rt) sceGxmDestroyRenderTarget(t->rt);
    vgxm_pool_free(&t->depth_alloc);
    vgxm_pool_free(&t->color_alloc);
    free(t);
}

void vgxm_target_destroy(VgxmTarget *target) {
    if (!target) return;
    vgxm_defer(target_free_now, target);
}

const VgxmTexture *vgxm_target_texture(const VgxmTarget *target) {
    return (target && target->has_color) ? &target->color_tex : NULL;
}

const VgxmTexture *vgxm_target_depth_texture(const VgxmTarget *target) {
    return (target && target->depth_sampleable) ? &target->depth_tex : NULL;
}

void vgxm_target_size(const VgxmTarget *target, uint32_t *out_w, uint32_t *out_h) {
    uint32_t w = target ? target->width : (g_vgxm.initialized ? g_vgxm.render_w : VGXM_DISPLAY_WIDTH);
    uint32_t h = target ? target->height : (g_vgxm.initialized ? g_vgxm.render_h : VGXM_DISPLAY_HEIGHT);
    if (out_w) *out_w = w;
    if (out_h) *out_h = h;
}

VgxmColorFormat vgxm_target_color_format(const VgxmTarget *target) {
    return target ? target->color_format : VGXM_COLOR_RGBA8;
}

typedef struct {
    float    x, y;
    float    u, v;
    uint32_t abgr;
} VgxmBlitVert;

static VgxmResult ensure_blit_pipeline(void) {
    if (g_vgxm.blit_pipe) return VGXM_OK;

    const void *vs_gxp = NULL, *fs_gxp = NULL;
    size_t vs_sz = 0u, fs_sz = 0u;
    vgxm_builtin_2d_shaders(&vs_gxp, &vs_sz, &fs_gxp, &fs_sz);
    g_vgxm.blit_vs = vgxm_shader_from_gxp(vs_gxp, vs_sz, VGXM_STAGE_VERTEX);
    g_vgxm.blit_fs = vgxm_shader_from_gxp(fs_gxp, fs_sz, VGXM_STAGE_FRAGMENT);
    if (!g_vgxm.blit_vs || !g_vgxm.blit_fs) return VGXM_ERR_SHADER;

    VgxmPipelineDesc pd;
    vgxm_pipeline_desc_defaults(&pd);
    pd.vertex_shader = g_vgxm.blit_vs;
    pd.fragment_shader = g_vgxm.blit_fs;
    pd.attrib_count = 3u;
    pd.attribs[0] = (VgxmVertexAttrib){ "a_pos", 0, 0,                  SCE_GXM_ATTRIBUTE_FORMAT_F32, 2 };
    pd.attribs[1] = (VgxmVertexAttrib){ "a_uv",  0, 2u * sizeof(float), SCE_GXM_ATTRIBUTE_FORMAT_F32, 2 };
    pd.attribs[2] = (VgxmVertexAttrib){ "a_col", 0, 4u * sizeof(float), SCE_GXM_ATTRIBUTE_FORMAT_U8N, 4 };
    pd.stream_count = 1u;
    pd.streams[0] = (VgxmVertexStream){ sizeof(VgxmBlitVert), SCE_GXM_INDEX_SOURCE_INDEX_16BIT };
    pd.blend = VGXM_BLEND_NONE;
    pd.depth_test = false;
    pd.depth_write = false;
    pd.cull = VGXM_CULL_NONE;
    pd.msaa = g_vgxm.desc.msaa;

    g_vgxm.blit_pipe = vgxm_pipeline_create(&pd);
    if (!g_vgxm.blit_pipe) return VGXM_ERR_GXM;
    g_vgxm.blit_u_inv_size = vgxm_shader_uniform(g_vgxm.blit_vs, "u_inv_size");
    return VGXM_OK;
}

void vgxm_scaled_shutdown(void) {
    if (g_vgxm.scaled_target) {
        vgxm_target_destroy(g_vgxm.scaled_target);
        g_vgxm.scaled_target = NULL;
    }
    if (g_vgxm.blit_pipe) {
        vgxm_pipeline_destroy(g_vgxm.blit_pipe);
        g_vgxm.blit_pipe = NULL;
    }
    if (g_vgxm.blit_fs) {
        vgxm_shader_destroy(g_vgxm.blit_fs);
        g_vgxm.blit_fs = NULL;
    }
    if (g_vgxm.blit_vs) {
        vgxm_shader_destroy(g_vgxm.blit_vs);
        g_vgxm.blit_vs = NULL;
    }
    g_vgxm.render_w = VGXM_DISPLAY_WIDTH;
    g_vgxm.render_h = VGXM_DISPLAY_HEIGHT;
    g_vgxm.scaled_pass_rendered = false;
}

VgxmResult vgxm_set_render_resolution(uint32_t width, uint32_t height) {
    if (!g_vgxm.initialized) return VGXM_ERR_NOT_INIT;
    if (g_vgxm.in_frame || g_vgxm.in_pass) {
        vgxm_report_error(VGXM_ERR_VALIDATION, "vgxm_set_render_resolution",
                          "must be called outside vgxm_begin_frame()");
        return VGXM_ERR_INVALID_ARG;
    }
    if ((width == 0u && height != 0u) || (width != 0u && height == 0u) ||
        width > VGXM_DISPLAY_WIDTH || height > VGXM_DISPLAY_HEIGHT) {
        vgxm_report_error(VGXM_ERR_INVALID_ARG, "vgxm_set_render_resolution",
                          "render resolution must be (0,0) or within 1..960 x 1..544");
        return VGXM_ERR_INVALID_ARG;
    }

    vgxm_wait_idle();
    if (g_vgxm.scaled_target) {
        vgxm_target_destroy(g_vgxm.scaled_target);
        g_vgxm.scaled_target = NULL;
        vgxm_defer_flush_all();
    }

    if (width == 0u || (width == VGXM_DISPLAY_WIDTH && height == VGXM_DISPLAY_HEIGHT)) {
        g_vgxm.render_w = VGXM_DISPLAY_WIDTH;
        g_vgxm.render_h = VGXM_DISPLAY_HEIGHT;
        return VGXM_OK;
    }

    VgxmResult bres = ensure_blit_pipeline();
    if (bres != VGXM_OK) return bres;

    VgxmTargetDesc td;
    vgxm_target_desc_defaults(&td, width, height);
    td.with_depth = true;
    td.msaa = g_vgxm.desc.msaa;
    td.scenes_per_frame = g_vgxm.desc.scenes_per_frame ? g_vgxm.desc.scenes_per_frame : 4u;
    td.color_format = VGXM_COLOR_RGBA8;

    VgxmTarget *t = vgxm_target_create(&td);
    if (!t) return VGXM_ERR_OUT_OF_MEMORY;

    VgxmFilter f = g_vgxm.present_nearest ? VGXM_FILTER_NEAREST : VGXM_FILTER_LINEAR;
    vgxm_texture_set_sampler(&t->color_tex, f, f, VGXM_WRAP_CLAMP, VGXM_WRAP_CLAMP);

    g_vgxm.scaled_target = t;
    g_vgxm.render_w = width;
    g_vgxm.render_h = height;
    return VGXM_OK;
}

VgxmResult vgxm_scaled_blit_fullscreen(void) {
    if (!g_vgxm.in_pass || !g_vgxm.scaled_target || !g_vgxm.blit_pipe) return VGXM_ERR_INVALID_ARG;

    VgxmBlitVert *vb = (VgxmBlitVert *)vgxm_alloc_transient(4u * sizeof(VgxmBlitVert), 16u);
    uint16_t *ib = (uint16_t *)vgxm_alloc_transient(6u * sizeof(uint16_t), 16u);
    if (!vb || !ib) return VGXM_ERR_OUT_OF_MEMORY;

    const float w = (float)g_vgxm.pass_w;
    const float h = (float)g_vgxm.pass_h;
    vb[0] = (VgxmBlitVert){ 0.0f, 0.0f, 0.0f, 0.0f, 0xFFFFFFFFu };
    vb[1] = (VgxmBlitVert){ w,    0.0f, 1.0f, 0.0f, 0xFFFFFFFFu };
    vb[2] = (VgxmBlitVert){ w,    h,    1.0f, 1.0f, 0xFFFFFFFFu };
    vb[3] = (VgxmBlitVert){ 0.0f, h,    0.0f, 1.0f, 0xFFFFFFFFu };
    ib[0] = 0; ib[1] = 1; ib[2] = 2; ib[3] = 0; ib[4] = 2; ib[5] = 3;

    vgxm_bind_pipeline(g_vgxm.blit_pipe);
    vgxm_bind_vertex_stream(0u, vb);
    vgxm_bind_texture(0u, vgxm_target_texture(g_vgxm.scaled_target));
    float inv_sz[2] = { 1.0f / w, 1.0f / h };
    void *vu = vgxm_reserve_vertex_uniforms();
    vgxm_uniform_write_fast(vu, g_vgxm.blit_u_inv_size, inv_sz, 2u);
    vgxm_draw_indexed(VGXM_PRIM_TRIANGLES, VGXM_INDEX_U16, ib, 6u);
    return VGXM_OK;
}

static VgxmResult begin_pass_internal(VgxmTarget *target, const VgxmClear *clear) {
    if (!g_vgxm.initialized || !g_vgxm.in_frame) {
        vgxm_report_error(VGXM_ERR_NOT_INIT, "vgxm_begin_pass", "must be called inside vgxm_begin_frame()");
        return VGXM_ERR_NOT_INIT;
    }
    if (g_vgxm.in_pass) {
        vgxm_report_error(VGXM_ERR_VALIDATION, "vgxm_begin_pass", "nested pass detected; call vgxm_end_pass() first");
        return VGXM_ERR_INVALID_ARG;
    }

    /* Validate scenesPerFrame budget */
    if (target) {
        if (target->scenes_frame_id != g_vgxm.stats.frame_index) {
            target->scenes_frame_id = g_vgxm.stats.frame_index;
            target->scenes_this_frame = 0u;
        }
        target->scenes_this_frame++;
        if (target->scenes_this_frame > target->scenes_per_frame) {
            vgxm_report_error(VGXM_ERR_VALIDATION, "vgxm_begin_pass",
                              "target scenes_per_frame exceeded; increase VgxmTargetDesc.scenes_per_frame");
        }
    } else {
        g_vgxm.display_scenes_this_frame++;
        uint32_t max_disp = g_vgxm.desc.scenes_per_frame ? g_vgxm.desc.scenes_per_frame : 2u;
        if (g_vgxm.display_scenes_this_frame > max_disp) {
            vgxm_report_error(VGXM_ERR_VALIDATION, "vgxm_begin_pass",
                              "swapchain scenes_per_frame exceeded; increase VgxmDesc.scenes_per_frame");
        }
    }

    SceGxmRenderTarget *rt = target ? target->rt : g_vgxm.display_rt;
    SceGxmColorSurface *cs = target ? (target->has_color ? &target->color_surface : NULL)
                                    : &g_vgxm.fb_surf[g_vgxm.fb_back];
    SceGxmDepthStencilSurface *ds = target ? (target->with_depth ? &target->depth_surface : NULL)
                                           : &g_vgxm.display_depth_surf;
    SceGxmSyncObject *frag_sync = target ? NULL : g_vgxm.fb_sync[g_vgxm.fb_back];

    bool hw_cleared_depth = false;
    bool hw_cleared_stencil = false;
    if (ds) {
        if (clear && (clear->clear_depth || clear->clear_stencil)) {
            if (clear->clear_depth) {
                sceGxmDepthStencilSurfaceSetBackgroundDepth(ds, clear->depth);
                /*
                 * PowerVR SGX543 skips flushing untouched tiles to memory even with
                 * FORCE_STORE enabled. For sampleable depth targets (DF32M shadow maps),
                 * fall through to the fullscreen depth-clear quad so every tile stores cleanly.
                 */
                hw_cleared_depth = !(target && target->depth_sampleable);
            }
            if (clear->clear_stencil) {
                sceGxmDepthStencilSurfaceSetBackgroundStencil(ds, clear->stencil);
                hw_cleared_stencil = true;
            }
            if (!target || !target->preserve_depth || clear->clear_depth) {
                sceGxmDepthStencilSurfaceSetForceLoadMode(ds, SCE_GXM_DEPTH_STENCIL_FORCE_LOAD_DISABLED);
            }
        } else if (target && target->preserve_depth) {
            sceGxmDepthStencilSurfaceSetForceLoadMode(ds, SCE_GXM_DEPTH_STENCIL_FORCE_LOAD_ENABLED);
        }
    }

    if (sceGxmBeginScene(g_vgxm.ctx, 0, rt, NULL, NULL, frag_sync, cs, ds) < 0) {
        vgxm_report_error(VGXM_ERR_GXM, "vgxm_begin_pass", "sceGxmBeginScene failed");
        return VGXM_ERR_GXM;
    }

    g_vgxm.in_pass = true;
    g_vgxm.active_target = target;
    g_vgxm.pass_w = target ? target->width : VGXM_DISPLAY_WIDTH;
    g_vgxm.pass_h = target ? target->height : VGXM_DISPLAY_HEIGHT;
    g_vgxm.bound_pipe = NULL;
    memset(&g_vgxm.shadow, 0, sizeof(g_vgxm.shadow));
    if (!target) {
        g_vgxm.display_pass_rendered = true;
    }

    vgxm_set_viewport(0.0f, 0.0f, (float)g_vgxm.pass_w, (float)g_vgxm.pass_h, 0.0f, 1.0f);
    vgxm_set_scissor(0u, 0u, g_vgxm.pass_w, g_vgxm.pass_h);

    if (clear) {
        VgxmClear rem = *clear;
        if (!cs) rem.clear_color = false;
        if (hw_cleared_depth) rem.clear_depth = false;
        if (hw_cleared_stencil) rem.clear_stencil = false;
        if (rem.clear_color || rem.clear_depth || rem.clear_stencil) {
            vgxm_clear_draw(&rem);
        }
    }
    return VGXM_OK;
}

VgxmResult vgxm_begin_pass(VgxmTarget *target, const VgxmClear *clear) {
    if (!target && g_vgxm.scaled_target) {
        VgxmResult res = begin_pass_internal(g_vgxm.scaled_target, clear);
        if (res == VGXM_OK) {
            g_vgxm.scaled_pass_rendered = true;
        }
        return res;
    }
    return begin_pass_internal(target, clear);
}

VgxmResult vgxm_begin_native_pass(bool blit_scaled) {
    VgxmResult res = begin_pass_internal(NULL, NULL);
    if (res != VGXM_OK) return res;
    if (blit_scaled && g_vgxm.scaled_target && g_vgxm.scaled_pass_rendered) {
        vgxm_scaled_blit_fullscreen();
    }
    return VGXM_OK;
}

void vgxm_clear(const VgxmClear *clear) {
    if (!g_vgxm.initialized || !g_vgxm.in_pass || !clear) {
        vgxm_report_error(VGXM_ERR_VALIDATION, "vgxm_clear", "must be called inside an active render pass");
        return;
    }
    vgxm_clear_draw(clear);
}

VgxmResult vgxm_end_pass(void) {
    if (!g_vgxm.initialized || !g_vgxm.in_pass) return VGXM_ERR_NOT_INIT;

    uint64_t t0 = sceKernelGetProcessTimeWide();
    int rc = sceGxmEndScene(g_vgxm.ctx, NULL, NULL);
    uint64_t t1 = sceKernelGetProcessTimeWide();
    g_vgxm.stats.end_scene_ms += (float)(t1 - t0) * 0.001f;

    g_vgxm.in_pass = false;
    g_vgxm.active_target = NULL;
    g_vgxm.bound_pipe = NULL;
    memset(&g_vgxm.shadow, 0, sizeof(g_vgxm.shadow));
    if (rc < 0) {
        vgxm_report_error(VGXM_ERR_GXM, "vgxm_end_pass", "sceGxmEndScene failed");
        return VGXM_ERR_GXM;
    }
    return VGXM_OK;
}
