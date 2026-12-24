/* SPDX-License-Identifier: MIT */
#ifndef VGXM_INTERNAL_H
#define VGXM_INTERNAL_H

#include <vitagxm/vitagxm.h>

#include <psp2/display.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/dmac.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/sysmodule.h>

#include <stdlib.h>
#include <string.h>

#define VGXM_FB_COUNT          3u
#define VGXM_DEFER_SLOTS       4u
#define VGXM_SEQ_INDEX_COUNT   65536u
#define VGXM_POOL_BINS         24u
#define VGXM_DMAC_THRESHOLD    (16u * 1024u)

typedef enum {
    VGXM_BLOCK_LPDDR = 0,
    VGXM_BLOCK_CDRAM = 1,
    VGXM_BLOCK_VUSSE = 2,
    VGXM_BLOCK_FUSSE = 3
} VgxmBlockKind;

typedef struct {
    SceUID        uid;
    void         *ptr;
    size_t        size;
    uint32_t      usse_offset;
    VgxmBlockKind kind;
} VgxmGpuBlock;

/* O(1) segregated-bin + physical-neighbor doubly-linked GPU pool block */
typedef struct VgxmPoolBlock {
    size_t                offset;
    size_t                size;
    bool                  used;
    uint8_t               bin_idx;
    struct VgxmPoolBlock *phys_prev;
    struct VgxmPoolBlock *phys_next;
    struct VgxmPoolBlock *free_prev;
    struct VgxmPoolBlock *free_next;
} VgxmPoolBlock;

typedef struct {
    VgxmGpuBlock   block;
    VgxmPoolBlock *phys_head;
    VgxmPoolBlock *bins[VGXM_POOL_BINS];
    uint32_t       nonempty_mask;
    size_t         used_bytes;
} VgxmPool;

typedef struct {
    VgxmMemDomain  domain;
    size_t         offset;
    size_t         size;
    void          *ptr;
    VgxmPoolBlock *node; /* O(1) direct handle for instant free + coalescing */
} VgxmAlloc;

typedef void (*VgxmDeferredFn)(void *obj);

typedef struct VgxmDeferredItem {
    VgxmDeferredFn           fn;
    void                    *obj;
    struct VgxmDeferredItem *next;
} VgxmDeferredItem;

typedef struct {
    void *fb_addr;
} VgxmDisplayCallbackData;

struct VgxmBuffer {
    VgxmAlloc alloc;
    size_t    logical_size;
};

struct VgxmTexture {
    SceGxmTexture     gxm_tex;
    VgxmAlloc         alloc;
    VgxmAlloc         palette_alloc;
    uint32_t          width;
    uint32_t          height;
    uint32_t          stride;
    uint32_t          mip_levels;
    VgxmTextureFormat format;
    bool              swizzled;
    bool              pre_swizzled;
    bool              is_cube;
    bool              external_mem; /* true for zero-copy wrapped buffers (e.g. SceAvPlayer) */
    bool              borrowed; /* true for VgxmTarget's color/depth texture views */
    size_t            cube_face_stride;
    VgxmFilter        min_filter;
    VgxmFilter        mag_filter;
    VgxmMipFilter     mip_filter;
    VgxmWrap          wrap_u;
    VgxmWrap          wrap_v;
};

struct VgxmTarget {
    uint32_t                  width;
    uint32_t                  height;
    uint32_t                  stride;
    uint32_t                  scenes_per_frame;
    uint32_t                  scenes_this_frame;
    uint64_t                  scenes_frame_id;
    VgxmColorFormat           color_format;
    bool                      has_color;
    bool                      with_depth;
    bool                      depth_sampleable;
    bool                      preserve_depth;
    SceGxmMultisampleMode     msaa;
    SceGxmRenderTarget       *rt;
    SceGxmColorSurface        color_surface;
    SceGxmDepthStencilSurface depth_surface;
    VgxmAlloc                 color_alloc;
    VgxmAlloc                 depth_alloc;
    VgxmTexture               color_tex;
    VgxmTexture               depth_tex;
};

struct VgxmShader {
    VgxmShaderStage       stage;
    SceGxmProgram        *program;       /* Owned aligned copy of .gxp bytes */
    SceGxmShaderPatcherId patcher_id;
};

typedef struct {
    uint64_t hash;
    uint32_t name_offset;
    uint32_t data_offset;
    uint32_t data_size;
    uint32_t reserved;
} VgxmBankEntry;

struct VgxmBank {
    uint8_t             *blob;
    size_t               size;
    uint32_t             count;
    const VgxmBankEntry *entries;
};

struct VgxmPipeline {
    SceGxmVertexProgram   *vprog;
    SceGxmFragmentProgram *fprog;
    bool                   depth_test;
    bool                   depth_write;
    VgxmDepthFunc          depth_func;
    VgxmCullMode           cull;
    VgxmStencilDesc        stencil;
    VgxmPolygonMode        polygon_mode;
    int32_t                depth_bias_factor;
    int32_t                depth_bias_units;
    uint32_t               line_width;
    uint16_t               stream_strides[VGXM_MAX_STREAMS];
    SceGxmIndexSource      stream_index_source[VGXM_MAX_STREAMS];
    uint32_t               stream_count;
};

/* Active pass state shadow cache to skip redundant SceGxm driver writes */
typedef struct {
    bool                  valid;
    SceGxmVertexProgram  *vprog;
    SceGxmFragmentProgram *fprog;
    bool                  cull_valid;
    VgxmCullMode          cull;
    bool                  depth_valid;
    bool                  depth_test;
    bool                  depth_write;
    VgxmDepthFunc         depth_func;
    bool                  bias_valid;
    int32_t               bias_factor;
    int32_t               bias_units;
    bool                  stencil_valid;
    VgxmStencilDesc       stencil;
    bool                  poly_valid;
    VgxmPolygonMode       poly_mode;
    bool                  line_valid;
    uint32_t              line_width;
    bool                  vp_valid;
    float                 vp_x, vp_y, vp_w, vp_h, vp_zmin, vp_zmax;
    bool                  sc_valid;
    uint32_t              sc_x, sc_y, sc_w, sc_h;
    const void           *streams[VGXM_MAX_STREAMS];
    const VgxmTexture    *frag_tex[VGXM_MAX_TEX_UNITS];
    const VgxmTexture    *vert_tex[VGXM_MAX_TEX_UNITS];
    const void           *vert_ubo[VGXM_MAX_UBO_SLOTS];
    const void           *frag_ubo[VGXM_MAX_UBO_SLOTS];
} VgxmPassShadow;

typedef struct {
    bool                 initialized;
    bool                 in_frame;
    bool                 in_pass;
    bool                 vsync;
    bool                 runtime_cg_ready;
    VgxmDesc             desc;
    VgxmErrorCallback    error_cb;

    SceGxmContext       *ctx;
    void                *ctx_host_mem;
    VgxmGpuBlock         vdm_ring;
    VgxmGpuBlock         vertex_ring;
    VgxmGpuBlock         fragment_ring;
    VgxmGpuBlock         fragment_usse_ring;

    SceGxmShaderPatcher *patcher;
    VgxmGpuBlock         patcher_buf;
    VgxmGpuBlock         patcher_vusse;
    VgxmGpuBlock         patcher_fusse;

    SceGxmRenderTarget  *display_rt;
    uint32_t             display_scenes_this_frame;
    VgxmGpuBlock         fb_mem[VGXM_FB_COUNT];
    SceGxmColorSurface   fb_surf[VGXM_FB_COUNT];
    SceGxmSyncObject    *fb_sync[VGXM_FB_COUNT];
    VgxmGpuBlock         display_depth_mem;
    SceGxmDepthStencilSurface display_depth_surf;
    uint32_t             fb_back;
    uint32_t             fb_front;

    VgxmPool             cdram_pool;
    VgxmPool             lpddr_pool;

    VgxmGpuBlock         transient_mem[VGXM_FB_COUNT];
    size_t               transient_offset;
    uint32_t             transient_slot;

    VgxmGpuBlock         seq_indices;     /* 0..65535 u16 for non-indexed draws */

    /* Built-in fullscreen clear support */
    VgxmShader          *clear_vs_owned;
    VgxmShader          *clear_fs_owned;
    VgxmPipeline        *clear_pipe_color;
    VgxmPipeline        *clear_pipe_depth;
    VgxmPipeline        *clear_pipe_both;
    VgxmUniform          clear_u_color;
    VgxmUniform          clear_u_depth;
    VgxmAlloc            clear_quad_vbo;
    VgxmAlloc            clear_quad_ibo;

    /* Optional internal resolution scaling (0 = native 960x544) */
    uint32_t             render_w;
    uint32_t             render_h;
    bool                 present_nearest;
    VgxmTarget          *scaled_target;
    bool                 scaled_pass_rendered;
    VgxmShader          *blit_vs;
    VgxmShader          *blit_fs;
    VgxmPipeline        *blit_pipe;
    VgxmUniform          blit_u_inv_size;

    /* Active pass state & driver shadow cache */
    VgxmTarget          *active_target;
    uint32_t             pass_w;
    uint32_t             pass_h;
    const VgxmPipeline  *bound_pipe;
    bool                 display_pass_rendered;
    VgxmPassShadow       shadow;

    /* Deferred GPU destruction ring */
    VgxmDeferredItem    *defer_ring[VGXM_DEFER_SLOTS];
    uint32_t             defer_slot;

    /* Telemetry */
    uint64_t             frame_start_us;
    VgxmStats            stats;
    VgxmStats            last_stats;
} VgxmState;

extern VgxmState g_vgxm;

/* Internal helpers */
void        vgxm_report_error(VgxmResult code, const char *where, const char *message);
size_t      vgxm_align_up(size_t value, size_t align);
void        vgxm_fast_memcpy(void *dst, const void *src, size_t bytes);

VgxmResult  vgxm_block_alloc(VgxmGpuBlock *out, size_t size, VgxmBlockKind kind, uint32_t gxm_attribs);
void        vgxm_block_free(VgxmGpuBlock *blk);

VgxmResult  vgxm_pool_init(VgxmPool *pool, size_t size, VgxmMemDomain domain);
void        vgxm_pool_shutdown(VgxmPool *pool);
VgxmResult  vgxm_pool_alloc(VgxmMemDomain domain, size_t size, size_t align, VgxmAlloc *out);
void        vgxm_pool_free(VgxmAlloc *alloc);

void        vgxm_defer(VgxmDeferredFn fn, void *obj);
void        vgxm_defer_flush_slot(uint32_t slot);
void        vgxm_defer_flush_all(void);

VgxmResult  vgxm_clear_init_builtin(void);
void        vgxm_clear_shutdown(void);
void        vgxm_clear_draw(const VgxmClear *clear);
bool        vgxm_2d_is_initialized(void);
bool        vgxm_2d_in_batch(void);
VgxmResult  vgxm_scaled_blit_fullscreen(void);
void        vgxm_scaled_shutdown(void);

SceGxmTextureAddrMode vgxm_to_gxm_wrap(VgxmWrap w);
SceGxmTextureFilter   vgxm_to_gxm_filter(VgxmFilter f);

#endif /* VGXM_INTERNAL_H */
