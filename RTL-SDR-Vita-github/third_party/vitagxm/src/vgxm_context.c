/* SPDX-License-Identifier: MIT */
#include "vgxm_internal.h"
#include <stdio.h>

#ifdef VITAGXM_HAS_RUNTIME_CG
#include <vitashark.h>
#endif

VgxmState g_vgxm;
static VgxmErrorCallback g_preinit_error_cb;

void vgxm_set_error_callback(VgxmErrorCallback cb) {
    g_preinit_error_cb = cb;
    g_vgxm.error_cb = cb;
}

void vgxm_report_error(VgxmResult code, const char *where, const char *message) {
    g_vgxm.stats.validation_errors++;
    VgxmErrorCallback cb = g_vgxm.error_cb ? g_vgxm.error_cb : g_preinit_error_cb;
    if (cb) {
        cb(code, where ? where : "vitagxm", message ? message : "");
    }
}

static void *patcher_host_alloc(void *user_data, uint32_t size) {
    (void)user_data;
    return malloc(size);
}

static void patcher_host_free(void *user_data, void *mem) {
    (void)user_data;
    free(mem);
}

static void display_callback(const void *callback_data) {
    const VgxmDisplayCallbackData *cb = (const VgxmDisplayCallbackData *)callback_data;
    SceDisplayFrameBuf fb;
    memset(&fb, 0, sizeof(fb));
    fb.size = sizeof(fb);
    fb.base = cb->fb_addr;
    fb.pitch = VGXM_DISPLAY_STRIDE;
    fb.pixelformat = SCE_DISPLAY_PIXELFORMAT_A8B8G8R8;
    fb.width = VGXM_DISPLAY_WIDTH;
    fb.height = VGXM_DISPLAY_HEIGHT;

    if (sceDisplaySetFrameBuf(&fb, SCE_DISPLAY_SETBUF_NEXTFRAME) < 0) {
        g_vgxm.stats.display_errors++;
    }
    if (g_vgxm.vsync) {
        sceDisplayWaitVblankStart();
    }
}

void vgxm_desc_defaults(VgxmDesc *desc) {
    if (!desc) return;
    memset(desc, 0, sizeof(*desc));
    desc->param_buffer_bytes       = 16u * 1024u * 1024u;
    desc->vdm_ring_bytes           = 128u * 1024u;
    desc->vertex_ring_bytes        = 2u * 1024u * 1024u;
    desc->fragment_ring_bytes      = 1u * 1024u * 1024u;
    desc->fragment_usse_bytes      = 256u * 1024u;
    desc->transient_bytes_per_slot = 4u * 1024u * 1024u;
    desc->cdram_pool_bytes         = 48u * 1024u * 1024u;
    desc->lpddr_pool_bytes         = 32u * 1024u * 1024u;
    desc->patcher_buffer_bytes     = 2u * 1024u * 1024u;
    desc->patcher_vusse_bytes      = 256u * 1024u;
    desc->patcher_fusse_bytes      = 256u * 1024u;
    desc->scenes_per_frame         = 2u;
    desc->msaa                     = SCE_GXM_MULTISAMPLE_NONE;
    desc->vsync                    = true;
    desc->enable_runtime_cg        = false;
    desc->render_width             = 0u;
    desc->render_height            = 0u;
    desc->present_nearest          = false;
}

VgxmResult vgxm_init(const VgxmDesc *user_desc) {
    if (g_vgxm.initialized) return VGXM_ERR_ALREADY_INIT;
    memset(&g_vgxm, 0, sizeof(g_vgxm));
    g_vgxm.error_cb = g_preinit_error_cb;

    VgxmDesc d;
    vgxm_desc_defaults(&d);
    if (user_desc) {
        if (user_desc->param_buffer_bytes)       d.param_buffer_bytes       = user_desc->param_buffer_bytes;
        if (user_desc->vdm_ring_bytes)           d.vdm_ring_bytes           = user_desc->vdm_ring_bytes;
        if (user_desc->vertex_ring_bytes)        d.vertex_ring_bytes        = user_desc->vertex_ring_bytes;
        if (user_desc->fragment_ring_bytes)      d.fragment_ring_bytes      = user_desc->fragment_ring_bytes;
        if (user_desc->fragment_usse_bytes)      d.fragment_usse_bytes      = user_desc->fragment_usse_bytes;
        if (user_desc->transient_bytes_per_slot) d.transient_bytes_per_slot = user_desc->transient_bytes_per_slot;
        if (user_desc->cdram_pool_bytes)         d.cdram_pool_bytes         = user_desc->cdram_pool_bytes;
        if (user_desc->lpddr_pool_bytes)         d.lpddr_pool_bytes         = user_desc->lpddr_pool_bytes;
        if (user_desc->patcher_buffer_bytes)     d.patcher_buffer_bytes     = user_desc->patcher_buffer_bytes;
        if (user_desc->patcher_vusse_bytes)      d.patcher_vusse_bytes      = user_desc->patcher_vusse_bytes;
        if (user_desc->patcher_fusse_bytes)      d.patcher_fusse_bytes      = user_desc->patcher_fusse_bytes;
        if (user_desc->scenes_per_frame)         d.scenes_per_frame         = user_desc->scenes_per_frame;
        d.msaa = user_desc->msaa;
        d.vsync = user_desc->vsync;
        d.enable_runtime_cg = user_desc->enable_runtime_cg;
        d.render_width = user_desc->render_width;
        d.render_height = user_desc->render_height;
        d.present_nearest = user_desc->present_nearest;
    }
    g_vgxm.desc = d;
    g_vgxm.vsync = d.vsync;
    g_vgxm.render_w = VGXM_DISPLAY_WIDTH;
    g_vgxm.render_h = VGXM_DISPLAY_HEIGHT;
    g_vgxm.present_nearest = d.present_nearest;

    SceGxmInitializeParams init_params;
    memset(&init_params, 0, sizeof(init_params));
    init_params.flags = 0;
    init_params.displayQueueMaxPendingCount = VGXM_FB_COUNT - 1u;
    init_params.displayQueueCallback = display_callback;
    init_params.displayQueueCallbackDataSize = sizeof(VgxmDisplayCallbackData);
    init_params.parameterBufferSize = d.param_buffer_bytes;

    if (sceGxmInitialize(&init_params) < 0) return VGXM_ERR_GXM;

    /* Allocate SceGxm ring buffers */
    if (vgxm_block_alloc(&g_vgxm.vdm_ring, d.vdm_ring_bytes, VGXM_BLOCK_LPDDR, SCE_GXM_MEMORY_ATTRIB_READ) != VGXM_OK ||
        vgxm_block_alloc(&g_vgxm.vertex_ring, d.vertex_ring_bytes, VGXM_BLOCK_LPDDR, SCE_GXM_MEMORY_ATTRIB_READ) != VGXM_OK ||
        vgxm_block_alloc(&g_vgxm.fragment_ring, d.fragment_ring_bytes, VGXM_BLOCK_LPDDR, SCE_GXM_MEMORY_ATTRIB_READ) != VGXM_OK ||
        vgxm_block_alloc(&g_vgxm.fragment_usse_ring, d.fragment_usse_bytes, VGXM_BLOCK_FUSSE, 0) != VGXM_OK) {
        vgxm_shutdown();
        return VGXM_ERR_OUT_OF_MEMORY;
    }

    g_vgxm.ctx_host_mem = malloc(SCE_GXM_MINIMUM_CONTEXT_HOST_MEM_SIZE);
    if (!g_vgxm.ctx_host_mem) {
        vgxm_shutdown();
        return VGXM_ERR_OUT_OF_MEMORY;
    }

    SceGxmContextParams ctx_params;
    memset(&ctx_params, 0, sizeof(ctx_params));
    ctx_params.hostMem = g_vgxm.ctx_host_mem;
    ctx_params.hostMemSize = SCE_GXM_MINIMUM_CONTEXT_HOST_MEM_SIZE;
    ctx_params.vdmRingBufferMem = g_vgxm.vdm_ring.ptr;
    ctx_params.vdmRingBufferMemSize = g_vgxm.vdm_ring.size;
    ctx_params.vertexRingBufferMem = g_vgxm.vertex_ring.ptr;
    ctx_params.vertexRingBufferMemSize = g_vgxm.vertex_ring.size;
    ctx_params.fragmentRingBufferMem = g_vgxm.fragment_ring.ptr;
    ctx_params.fragmentRingBufferMemSize = g_vgxm.fragment_ring.size;
    ctx_params.fragmentUsseRingBufferMem = g_vgxm.fragment_usse_ring.ptr;
    ctx_params.fragmentUsseRingBufferMemSize = g_vgxm.fragment_usse_ring.size;
    ctx_params.fragmentUsseRingBufferOffset = g_vgxm.fragment_usse_ring.usse_offset;

    if (sceGxmCreateContext(&ctx_params, &g_vgxm.ctx) < 0) {
        vgxm_shutdown();
        return VGXM_ERR_GXM;
    }

    /* Main 960x544 render target + triple-buffered CDRAM swapchain */
    SceGxmRenderTargetParams rt_params;
    memset(&rt_params, 0, sizeof(rt_params));
    rt_params.flags = 0;
    rt_params.width = VGXM_DISPLAY_WIDTH;
    rt_params.height = VGXM_DISPLAY_HEIGHT;
    rt_params.scenesPerFrame = d.scenes_per_frame ? d.scenes_per_frame : 2u;
    rt_params.multisampleMode = d.msaa;
    rt_params.multisampleLocations = 0;
    rt_params.driverMemBlock = -1;

    if (sceGxmCreateRenderTarget(&rt_params, &g_vgxm.display_rt) < 0) {
        vgxm_shutdown();
        return VGXM_ERR_GXM;
    }

    const size_t fb_bytes = (size_t)VGXM_DISPLAY_STRIDE * VGXM_DISPLAY_HEIGHT * 4u;
    for (uint32_t i = 0; i < VGXM_FB_COUNT; ++i) {
        if (vgxm_block_alloc(&g_vgxm.fb_mem[i], fb_bytes, VGXM_BLOCK_CDRAM,
                             SCE_GXM_MEMORY_ATTRIB_READ | SCE_GXM_MEMORY_ATTRIB_WRITE) != VGXM_OK) {
            vgxm_shutdown();
            return VGXM_ERR_OUT_OF_MEMORY;
        }
        memset(g_vgxm.fb_mem[i].ptr, 0, fb_bytes);
        if (sceGxmColorSurfaceInit(&g_vgxm.fb_surf[i],
                                   SCE_GXM_COLOR_FORMAT_A8B8G8R8,
                                   SCE_GXM_COLOR_SURFACE_LINEAR,
                                   (d.msaa == SCE_GXM_MULTISAMPLE_NONE) ? SCE_GXM_COLOR_SURFACE_SCALE_NONE
                                                                        : SCE_GXM_COLOR_SURFACE_SCALE_MSAA_DOWNSCALE,
                                   SCE_GXM_OUTPUT_REGISTER_SIZE_32BIT,
                                   VGXM_DISPLAY_WIDTH,
                                   VGXM_DISPLAY_HEIGHT,
                                   VGXM_DISPLAY_STRIDE,
                                   g_vgxm.fb_mem[i].ptr) < 0) {
            vgxm_shutdown();
            return VGXM_ERR_GXM;
        }
        if (sceGxmSyncObjectCreate(&g_vgxm.fb_sync[i]) < 0) {
            vgxm_shutdown();
            return VGXM_ERR_GXM;
        }
    }

    /* Main tiled S8D24 depth/stencil surface */
    const uint32_t depth_w = (uint32_t)vgxm_align_up(VGXM_DISPLAY_WIDTH, SCE_GXM_TILE_SIZEX);
    const uint32_t depth_h = (uint32_t)vgxm_align_up(VGXM_DISPLAY_HEIGHT, SCE_GXM_TILE_SIZEY);
    uint32_t depth_samples = depth_w * depth_h;
    if (d.msaa == SCE_GXM_MULTISAMPLE_4X) depth_samples *= 4u;
    else if (d.msaa == SCE_GXM_MULTISAMPLE_2X) depth_samples *= 2u;

    if (vgxm_block_alloc(&g_vgxm.display_depth_mem, (size_t)depth_samples * 4u, VGXM_BLOCK_CDRAM,
                         SCE_GXM_MEMORY_ATTRIB_READ | SCE_GXM_MEMORY_ATTRIB_WRITE) != VGXM_OK) {
        vgxm_shutdown();
        return VGXM_ERR_OUT_OF_MEMORY;
    }
    if (sceGxmDepthStencilSurfaceInit(&g_vgxm.display_depth_surf,
                                      SCE_GXM_DEPTH_STENCIL_FORMAT_S8D24,
                                      SCE_GXM_DEPTH_STENCIL_SURFACE_TILED,
                                      (d.msaa == SCE_GXM_MULTISAMPLE_4X) ? (depth_w * 2u) : depth_w,
                                      g_vgxm.display_depth_mem.ptr,
                                      NULL) < 0) {
        vgxm_shutdown();
        return VGXM_ERR_GXM;
    }

    /* Shader patcher */
    if (vgxm_block_alloc(&g_vgxm.patcher_buf, d.patcher_buffer_bytes, VGXM_BLOCK_LPDDR,
                         SCE_GXM_MEMORY_ATTRIB_READ | SCE_GXM_MEMORY_ATTRIB_WRITE) != VGXM_OK ||
        vgxm_block_alloc(&g_vgxm.patcher_vusse, d.patcher_vusse_bytes, VGXM_BLOCK_VUSSE, 0) != VGXM_OK ||
        vgxm_block_alloc(&g_vgxm.patcher_fusse, d.patcher_fusse_bytes, VGXM_BLOCK_FUSSE, 0) != VGXM_OK) {
        vgxm_shutdown();
        return VGXM_ERR_OUT_OF_MEMORY;
    }

    SceGxmShaderPatcherParams sp_params;
    memset(&sp_params, 0, sizeof(sp_params));
    sp_params.hostAllocCallback = patcher_host_alloc;
    sp_params.hostFreeCallback = patcher_host_free;
    sp_params.bufferMem = g_vgxm.patcher_buf.ptr;
    sp_params.bufferMemSize = g_vgxm.patcher_buf.size;
    sp_params.vertexUsseMem = g_vgxm.patcher_vusse.ptr;
    sp_params.vertexUsseMemSize = g_vgxm.patcher_vusse.size;
    sp_params.vertexUsseOffset = g_vgxm.patcher_vusse.usse_offset;
    sp_params.fragmentUsseMem = g_vgxm.patcher_fusse.ptr;
    sp_params.fragmentUsseMemSize = g_vgxm.patcher_fusse.size;
    sp_params.fragmentUsseOffset = g_vgxm.patcher_fusse.usse_offset;

    if (sceGxmShaderPatcherCreate(&sp_params, &g_vgxm.patcher) < 0) {
        vgxm_shutdown();
        return VGXM_ERR_GXM;
    }

    /* CDRAM & LPDDR suballocated heaps */
    if (vgxm_pool_init(&g_vgxm.cdram_pool, d.cdram_pool_bytes, VGXM_MEM_CDRAM) != VGXM_OK ||
        vgxm_pool_init(&g_vgxm.lpddr_pool, d.lpddr_pool_bytes, VGXM_MEM_LPDDR) != VGXM_OK) {
        vgxm_shutdown();
        return VGXM_ERR_OUT_OF_MEMORY;
    }

    /* Triple-buffered per-frame transient vertex/index ring */
    for (uint32_t i = 0; i < VGXM_FB_COUNT; ++i) {
        if (vgxm_block_alloc(&g_vgxm.transient_mem[i], d.transient_bytes_per_slot, VGXM_BLOCK_LPDDR,
                             SCE_GXM_MEMORY_ATTRIB_READ) != VGXM_OK) {
            vgxm_shutdown();
            return VGXM_ERR_OUT_OF_MEMORY;
        }
    }

    /* Built-in sequential 16-bit index buffer for non-indexed draws */
    if (vgxm_block_alloc(&g_vgxm.seq_indices, VGXM_SEQ_INDEX_COUNT * sizeof(uint16_t), VGXM_BLOCK_LPDDR,
                         SCE_GXM_MEMORY_ATTRIB_READ) != VGXM_OK) {
        vgxm_shutdown();
        return VGXM_ERR_OUT_OF_MEMORY;
    }
    uint16_t *seq = (uint16_t *)g_vgxm.seq_indices.ptr;
    for (uint32_t i = 0; i < VGXM_SEQ_INDEX_COUNT; ++i) seq[i] = (uint16_t)i;

    /* Built-in fullscreen clear quad geometry */
    if (vgxm_pool_alloc(VGXM_MEM_CDRAM, 4u * 2u * sizeof(float), 16u, &g_vgxm.clear_quad_vbo) == VGXM_OK &&
        vgxm_pool_alloc(VGXM_MEM_CDRAM, 6u * sizeof(uint16_t), 16u, &g_vgxm.clear_quad_ibo) == VGXM_OK) {
        static const float quad_verts[8] = { -1.0f, -1.0f,  1.0f, -1.0f,  1.0f,  1.0f, -1.0f,  1.0f };
        static const uint16_t quad_idx[6] = { 0, 1, 2, 0, 2, 3 };
        memcpy(g_vgxm.clear_quad_vbo.ptr, quad_verts, sizeof(quad_verts));
        memcpy(g_vgxm.clear_quad_ibo.ptr, quad_idx, sizeof(quad_idx));
    }

    g_vgxm.fb_back = 0;
    g_vgxm.fb_front = VGXM_FB_COUNT - 1u;
    g_vgxm.initialized = true;

    /* Always initialize built-in pure-MIT fullscreen clear shaders */
    vgxm_clear_init_builtin();

    /* Default hardware YUV CSC matrices: CSC0 = BT.601 SD, CSC1 = BT.709 HD */
    sceGxmSetYuvProfile(g_vgxm.ctx, 0u, SCE_GXM_YUV_PROFILE_BT601_STANDARD);
    sceGxmSetYuvProfile(g_vgxm.ctx, 1u, SCE_GXM_YUV_PROFILE_BT709_STANDARD);

    /* Optional internal resolution scaling */
    if (d.render_width > 0u && d.render_height > 0u &&
        (d.render_width != VGXM_DISPLAY_WIDTH || d.render_height != VGXM_DISPLAY_HEIGHT)) {
        VgxmResult sres = vgxm_set_render_resolution(d.render_width, d.render_height);
        if (sres != VGXM_OK) {
            vgxm_shutdown();
            return sres;
        }
    }

#ifdef VITAGXM_HAS_RUNTIME_CG
    if (d.enable_runtime_cg) {
        if (shark_init(NULL) >= 0) {
            g_vgxm.runtime_cg_ready = true;
        }
    }
#endif

    return VGXM_OK;
}

void vgxm_shutdown(void) {
    if (g_vgxm.ctx) {
        sceGxmFinish(g_vgxm.ctx);
        sceGxmDisplayQueueFinish();
    }

    vgxm_scaled_shutdown();
    vgxm_clear_shutdown();
    vgxm_defer_flush_all();

    vgxm_pool_free(&g_vgxm.clear_quad_vbo);
    vgxm_pool_free(&g_vgxm.clear_quad_ibo);

#ifdef VITAGXM_HAS_RUNTIME_CG
    if (g_vgxm.runtime_cg_ready) {
        shark_end();
        g_vgxm.runtime_cg_ready = false;
    }
#endif

    vgxm_block_free(&g_vgxm.seq_indices);
    for (uint32_t i = 0; i < VGXM_FB_COUNT; ++i) {
        vgxm_block_free(&g_vgxm.transient_mem[i]);
    }

    vgxm_pool_shutdown(&g_vgxm.cdram_pool);
    vgxm_pool_shutdown(&g_vgxm.lpddr_pool);

    if (g_vgxm.patcher) {
        sceGxmShaderPatcherDestroy(g_vgxm.patcher);
        g_vgxm.patcher = NULL;
    }
    vgxm_block_free(&g_vgxm.patcher_buf);
    vgxm_block_free(&g_vgxm.patcher_vusse);
    vgxm_block_free(&g_vgxm.patcher_fusse);

    vgxm_block_free(&g_vgxm.display_depth_mem);
    for (uint32_t i = 0; i < VGXM_FB_COUNT; ++i) {
        if (g_vgxm.fb_sync[i]) {
            sceGxmSyncObjectDestroy(g_vgxm.fb_sync[i]);
            g_vgxm.fb_sync[i] = NULL;
        }
        vgxm_block_free(&g_vgxm.fb_mem[i]);
    }
    if (g_vgxm.display_rt) {
        sceGxmDestroyRenderTarget(g_vgxm.display_rt);
        g_vgxm.display_rt = NULL;
    }

    if (g_vgxm.ctx) {
        sceGxmDestroyContext(g_vgxm.ctx);
        g_vgxm.ctx = NULL;
    }
    free(g_vgxm.ctx_host_mem);
    g_vgxm.ctx_host_mem = NULL;

    vgxm_block_free(&g_vgxm.vdm_ring);
    vgxm_block_free(&g_vgxm.vertex_ring);
    vgxm_block_free(&g_vgxm.fragment_ring);
    vgxm_block_free(&g_vgxm.fragment_usse_ring);

    if (g_vgxm.initialized) {
        sceGxmTerminate();
    }
    memset(&g_vgxm, 0, sizeof(g_vgxm));
}

VgxmResult vgxm_begin_frame(void) {
    if (!g_vgxm.initialized) return VGXM_ERR_NOT_INIT;
    if (g_vgxm.in_frame) return VGXM_ERR_INVALID_ARG;

    g_vgxm.in_frame = true;
    g_vgxm.display_pass_rendered = false;
    g_vgxm.scaled_pass_rendered = false;
    g_vgxm.display_scenes_this_frame = 0u;
    g_vgxm.frame_start_us = sceKernelGetProcessTimeWide();
    g_vgxm.transient_slot = (uint32_t)(g_vgxm.stats.frame_index % VGXM_FB_COUNT);
    g_vgxm.transient_offset = 0u;

    /* Advance deferred free slot and retire items from VGXM_DEFER_SLOTS frames ago */
    g_vgxm.defer_slot = (g_vgxm.defer_slot + 1u) % VGXM_DEFER_SLOTS;
    vgxm_defer_flush_slot(g_vgxm.defer_slot);

    g_vgxm.stats.draws = 0u;
    g_vgxm.stats.vertices = 0u;
    g_vgxm.stats.transient_peak_bytes = 0u;
    g_vgxm.stats.end_scene_ms = 0.0f;
    g_vgxm.stats.display_queue_ms = 0.0f;
    g_vgxm.stats.redundant_skips = 0u;
    g_vgxm.stats.validation_errors = 0u;
    return VGXM_OK;
}

VgxmResult vgxm_end_frame(void) {
    if (!g_vgxm.initialized || !g_vgxm.in_frame) return VGXM_ERR_NOT_INIT;
    if (g_vgxm.in_pass) {
        vgxm_end_pass();
    }

    /* Auto-resolve scaled internal target to native 960x544 swapchain if not manually presented */
    if (g_vgxm.scaled_target && g_vgxm.scaled_pass_rendered && !g_vgxm.display_pass_rendered) {
        if (vgxm_begin_native_pass(true) == VGXM_OK) {
            vgxm_end_pass();
        }
    }

    int rc = 0;
    uint64_t q0 = sceKernelGetProcessTimeWide();
    uint64_t q1 = q0;
    if (g_vgxm.display_pass_rendered) {
        sceGxmPadHeartbeat(&g_vgxm.fb_surf[g_vgxm.fb_back], g_vgxm.fb_sync[g_vgxm.fb_back]);

        VgxmDisplayCallbackData cb;
        cb.fb_addr = g_vgxm.fb_mem[g_vgxm.fb_back].ptr;

        rc = sceGxmDisplayQueueAddEntry(g_vgxm.fb_sync[g_vgxm.fb_front],
                                        g_vgxm.fb_sync[g_vgxm.fb_back],
                                        &cb);
        q1 = sceKernelGetProcessTimeWide();
        if (rc < 0) {
            g_vgxm.stats.display_errors++;
        }

        g_vgxm.fb_front = g_vgxm.fb_back;
        g_vgxm.fb_back = (g_vgxm.fb_back + 1u) % VGXM_FB_COUNT;
    }

    uint64_t now = sceKernelGetProcessTimeWide();
    g_vgxm.stats.display_queue_ms = (float)(q1 - q0) * 0.001f;
    g_vgxm.stats.frame_cpu_ms = (float)(now - g_vgxm.frame_start_us) * 0.001f;
    g_vgxm.stats.cdram_used_bytes = (uint32_t)g_vgxm.cdram_pool.used_bytes;
    g_vgxm.stats.cdram_total_bytes = (uint32_t)g_vgxm.cdram_pool.block.size;
    g_vgxm.stats.lpddr_used_bytes = (uint32_t)g_vgxm.lpddr_pool.used_bytes;
    g_vgxm.stats.lpddr_total_bytes = (uint32_t)g_vgxm.lpddr_pool.block.size;
    g_vgxm.stats.frame_index++;

    g_vgxm.last_stats = g_vgxm.stats;
    g_vgxm.in_frame = false;
    return (rc < 0) ? VGXM_ERR_GXM : VGXM_OK;
}

void vgxm_wait_idle(void) {
    if (!g_vgxm.initialized || !g_vgxm.ctx) return;
    sceGxmFinish(g_vgxm.ctx);
    sceGxmDisplayQueueFinish();
}

void vgxm_set_vsync(bool enabled) {
    g_vgxm.vsync = enabled;
}

VgxmResult vgxm_set_yuv_profile(uint32_t csc_index, SceGxmYuvProfile profile) {
    if (!g_vgxm.initialized || !g_vgxm.ctx) return VGXM_ERR_NOT_INIT;
    if (csc_index > 1u) {
        vgxm_report_error(VGXM_ERR_INVALID_ARG, "vgxm_set_yuv_profile", "csc_index must be 0 or 1");
        return VGXM_ERR_INVALID_ARG;
    }
    if (sceGxmSetYuvProfile(g_vgxm.ctx, csc_index, profile) < 0) {
        vgxm_report_error(VGXM_ERR_GXM, "vgxm_set_yuv_profile", "sceGxmSetYuvProfile failed");
        return VGXM_ERR_GXM;
    }
    return VGXM_OK;
}

void vgxm_get_render_resolution(uint32_t *out_w, uint32_t *out_h) {
    uint32_t w = g_vgxm.initialized ? g_vgxm.render_w : VGXM_DISPLAY_WIDTH;
    uint32_t h = g_vgxm.initialized ? g_vgxm.render_h : VGXM_DISPLAY_HEIGHT;
    if (out_w) *out_w = w;
    if (out_h) *out_h = h;
}

void vgxm_get_stats(VgxmStats *out_stats) {
    if (!out_stats) return;
    *out_stats = g_vgxm.last_stats;
}

VgxmResult vgxm_save_screenshot_bmp(const char *path) {
    if (!g_vgxm.initialized || !path || !g_vgxm.fb_mem[g_vgxm.fb_front].ptr) {
        return VGXM_ERR_NOT_INIT;
    }
    if (g_vgxm.in_pass) {
        vgxm_report_error(VGXM_ERR_VALIDATION, "vgxm_save_screenshot_bmp", "call outside an active render pass");
        return VGXM_ERR_INVALID_ARG;
    }

    vgxm_wait_idle();

    const uint32_t w = VGXM_DISPLAY_WIDTH;
    const uint32_t h = VGXM_DISPLAY_HEIGHT;
    const uint32_t row_bytes = w * 3u;
    const uint32_t img_bytes = row_bytes * h;
    const uint32_t file_bytes = 54u + img_bytes;

    uint8_t hdr[54];
    memset(hdr, 0, sizeof(hdr));
    hdr[0] = 'B'; hdr[1] = 'M';
    memcpy(hdr + 2,  &file_bytes, 4);
    uint32_t pix_off = 54u;
    memcpy(hdr + 10, &pix_off, 4);
    uint32_t dib_sz = 40u;
    memcpy(hdr + 14, &dib_sz, 4);
    int32_t bw = (int32_t)w;
    int32_t bh = -(int32_t)h; /* Top-down BMP */
    memcpy(hdr + 18, &bw, 4);
    memcpy(hdr + 22, &bh, 4);
    uint16_t planes = 1u, bpp = 24u;
    memcpy(hdr + 26, &planes, 2);
    memcpy(hdr + 28, &bpp, 2);
    memcpy(hdr + 34, &img_bytes, 4);

    FILE *f = fopen(path, "wb");
    if (!f) return VGXM_ERR_IO;

    uint8_t *row_buf = (uint8_t *)malloc(row_bytes);
    if (!row_buf) {
        fclose(f);
        return VGXM_ERR_OUT_OF_MEMORY;
    }

    bool ok = (fwrite(hdr, 1, sizeof(hdr), f) == sizeof(hdr));
    const uint32_t *fb = (const uint32_t *)g_vgxm.fb_mem[g_vgxm.fb_front].ptr;
    for (uint32_t y = 0; ok && y < h; ++y) {
        const uint32_t *src = fb + (size_t)y * VGXM_DISPLAY_STRIDE;
        uint8_t *dst = row_buf;
        for (uint32_t x = 0; x < w; ++x) {
            uint32_t p = src[x]; /* A8B8G8R8 */
            *dst++ = (uint8_t)((p >> 16) & 0xFFu); /* B */
            *dst++ = (uint8_t)((p >>  8) & 0xFFu); /* G */
            *dst++ = (uint8_t)( p        & 0xFFu); /* R */
        }
        ok = (fwrite(row_buf, 1, row_bytes, f) == row_bytes);
    }

    free(row_buf);
    fclose(f);
    return ok ? VGXM_OK : VGXM_ERR_IO;
}

SceGxmContext *vgxm_raw_context(void) {
    return g_vgxm.ctx;
}

SceGxmShaderPatcher *vgxm_raw_patcher(void) {
    return g_vgxm.patcher;
}
