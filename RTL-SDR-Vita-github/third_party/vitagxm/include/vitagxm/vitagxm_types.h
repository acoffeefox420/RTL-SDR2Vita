/* SPDX-License-Identifier: MIT */
#ifndef VITAGXM_TYPES_H
#define VITAGXM_TYPES_H

#include <psp2/gxm.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define VGXM_DISPLAY_WIDTH   960u
#define VGXM_DISPLAY_HEIGHT  544u
#define VGXM_DISPLAY_STRIDE  960u
#define VGXM_MAX_ATTRIBS     16u
#define VGXM_MAX_STREAMS     4u
#define VGXM_MAX_TEX_UNITS   16u
#define VGXM_MAX_UBO_SLOTS   14u

typedef struct VgxmTarget   VgxmTarget;
typedef struct VgxmBuffer   VgxmBuffer;
typedef struct VgxmTexture  VgxmTexture;
typedef struct VgxmShader   VgxmShader;
typedef struct VgxmBank     VgxmBank;
typedef struct VgxmPipeline VgxmPipeline;

typedef enum {
    VGXM_OK = 0,
    VGXM_ERR_INVALID_ARG = -1,
    VGXM_ERR_ALREADY_INIT = -2,
    VGXM_ERR_NOT_INIT = -3,
    VGXM_ERR_OUT_OF_MEMORY = -4,
    VGXM_ERR_GXM = -5,
    VGXM_ERR_IO = -6,
    VGXM_ERR_SHADER = -7,
    VGXM_ERR_UNSUPPORTED = -8,
    VGXM_ERR_VALIDATION = -9
} VgxmResult;

/** Optional validation / runtime error callback. */
typedef void (*VgxmErrorCallback)(VgxmResult code, const char *where, const char *message);

typedef enum {
    VGXM_MEM_CDRAM = 0,  /* Fast GPU-local 128 MiB CDRAM (FBOs, static VBOs, hot textures) */
    VGXM_MEM_LPDDR = 1   /* Main user RAM mapped to GPU (streaming & large assets) */
} VgxmMemDomain;

typedef enum {
    VGXM_STAGE_VERTEX = 0,
    VGXM_STAGE_FRAGMENT = 1
} VgxmShaderStage;

typedef enum {
    VGXM_TEX_RGBA8 = 0,
    VGXM_TEX_RGB565,
    VGXM_TEX_RGBA4444,
    VGXM_TEX_RGBA5551,
    VGXM_TEX_U8,
    VGXM_TEX_L8A8,
    VGXM_TEX_DXT1,
    VGXM_TEX_DXT5,
    VGXM_TEX_P8_RGBA,
    VGXM_TEX_DXT3,
    VGXM_TEX_PVRT2,
    VGXM_TEX_PVRT4,
    VGXM_TEX_RGBA16F,
    VGXM_TEX_R16F,
    VGXM_TEX_YUV420P2_BT601, /* NV12 BT.601 hardware CSC (SceAvPlayer SD) */
    VGXM_TEX_YUV420P2_BT709, /* NV12 BT.709 hardware CSC (SceAvPlayer HD) */
    VGXM_TEX_YVU420P2_BT601, /* NV21 BT.601 hardware CSC */
    VGXM_TEX_YUV420P3_BT601, /* I420 3-plane BT.601 hardware CSC (ffmpeg SD) */
    VGXM_TEX_YUV420P3_BT709  /* I420 3-plane BT.709 hardware CSC (ffmpeg HD) */
} VgxmTextureFormat;

/** Color surface format for offscreen VgxmTarget render targets. */
typedef enum {
    VGXM_COLOR_RGBA8   = 0, /* 32-bit A8B8G8R8 (default) */
    VGXM_COLOR_RGB565  = 1, /* 16-bit R5G6B5 (half bandwidth) */
    VGXM_COLOR_RGBA16F = 2, /* 64-bit F16F16F16F16 HDR (use HALF4 output format in pipelines) */
    VGXM_COLOR_R16F    = 3  /* 16-bit single-channel F16 */
} VgxmColorFormat;

typedef enum {
    VGXM_FILTER_NEAREST = 0,
    VGXM_FILTER_LINEAR = 1
} VgxmFilter;

typedef enum {
    VGXM_MIP_FILTER_NONE   = 0,
    VGXM_MIP_FILTER_LINEAR = 1
} VgxmMipFilter;

typedef enum {
    VGXM_CUBE_FACE_POS_X = 0,
    VGXM_CUBE_FACE_NEG_X = 1,
    VGXM_CUBE_FACE_POS_Y = 2,
    VGXM_CUBE_FACE_NEG_Y = 3,
    VGXM_CUBE_FACE_POS_Z = 4,
    VGXM_CUBE_FACE_NEG_Z = 5
} VgxmCubeFace;

typedef enum {
    VGXM_WRAP_CLAMP = 0,
    VGXM_WRAP_REPEAT = 1,
    VGXM_WRAP_MIRROR = 2
} VgxmWrap;

/* Per-channel color write mask flags (combinable with |) */
typedef enum {
    VGXM_COLOR_MASK_NONE = 0x00u,
    VGXM_COLOR_MASK_R    = 0x01u,
    VGXM_COLOR_MASK_G    = 0x02u,
    VGXM_COLOR_MASK_B    = 0x04u,
    VGXM_COLOR_MASK_A    = 0x08u,
    VGXM_COLOR_MASK_RGB  = 0x07u,
    VGXM_COLOR_MASK_ALL  = 0x0Fu
} VgxmColorMask;

typedef enum {
    VGXM_BLEND_NONE = 0,
    VGXM_BLEND_ALPHA,        /* src * srcA + dst * (1 - srcA) */
    VGXM_BLEND_PREMUL_ALPHA, /* src * 1    + dst * (1 - srcA) */
    VGXM_BLEND_ADDITIVE,     /* src * srcA + dst * 1          */
    VGXM_BLEND_MULTIPLY,     /* src * dst  + dst * 0          */
    VGXM_BLEND_CUSTOM        /* uses VgxmPipelineDesc.custom_blend */
} VgxmBlendPreset;

typedef enum {
    VGXM_CULL_NONE = 0,
    VGXM_CULL_CW   = 1,
    VGXM_CULL_CCW  = 2
} VgxmCullMode;

typedef enum {
    VGXM_DEPTH_NEVER    = 0,
    VGXM_DEPTH_LESS     = 1,
    VGXM_DEPTH_EQUAL    = 2,
    VGXM_DEPTH_LEQUAL   = 3,
    VGXM_DEPTH_GREATER  = 4,
    VGXM_DEPTH_NOTEQUAL = 5,
    VGXM_DEPTH_GEQUAL   = 6,
    VGXM_DEPTH_ALWAYS   = 7
} VgxmDepthFunc;

typedef enum {
    VGXM_STENCIL_NEVER    = 0,
    VGXM_STENCIL_LESS     = 1,
    VGXM_STENCIL_EQUAL    = 2,
    VGXM_STENCIL_LEQUAL   = 3,
    VGXM_STENCIL_GREATER  = 4,
    VGXM_STENCIL_NOTEQUAL = 5,
    VGXM_STENCIL_GEQUAL   = 6,
    VGXM_STENCIL_ALWAYS   = 7
} VgxmStencilFunc;

typedef enum {
    VGXM_STENCIL_OP_KEEP      = 0,
    VGXM_STENCIL_OP_ZERO      = 1,
    VGXM_STENCIL_OP_REPLACE   = 2,
    VGXM_STENCIL_OP_INCR      = 3,
    VGXM_STENCIL_OP_DECR      = 4,
    VGXM_STENCIL_OP_INVERT    = 5,
    VGXM_STENCIL_OP_INCR_WRAP = 6,
    VGXM_STENCIL_OP_DECR_WRAP = 7
} VgxmStencilOp;

typedef struct {
    VgxmStencilFunc func;
    VgxmStencilOp   fail_op;
    VgxmStencilOp   depth_fail_op;
    VgxmStencilOp   depth_pass_op;
    uint8_t         compare_mask; /* Default: 0xFF */
    uint8_t         write_mask;   /* Default: 0xFF */
    uint8_t         ref;          /* Default: 0 */
} VgxmStencilSide;

typedef struct {
    bool            enabled;
    bool            two_sided;    /* If false, `front` applies to both front & back faces */
    VgxmStencilSide front;
    VgxmStencilSide back;
} VgxmStencilDesc;

typedef enum {
    VGXM_POLY_FILL      = 0,
    VGXM_POLY_WIREFRAME = 1,
    VGXM_POLY_POINT     = 2
} VgxmPolygonMode;

typedef enum {
    VGXM_PRIM_TRIANGLES      = 0,
    VGXM_PRIM_TRIANGLE_STRIP = 1,
    VGXM_PRIM_TRIANGLE_FAN   = 2,
    VGXM_PRIM_LINES          = 3,
    VGXM_PRIM_POINTS         = 4
} VgxmPrimitive;

typedef enum {
    VGXM_INDEX_U16 = 0,
    VGXM_INDEX_U32 = 1
} VgxmIndexType;

/** Pre-resolved fast uniform handle for zero-overhead direct buffer writes. */
typedef struct {
    const SceGxmProgramParameter *param;
    uint32_t                      resource_index; /* Scalar float offset in default uniform buffer */
    uint32_t                      float_count;    /* Total capacity (components * array_size) */
    bool                          is_f32;         /* True when direct float memcpy is valid */
} VgxmUniform;

typedef struct {
    uint32_t param_buffer_bytes;       /* Default: 16 MiB */
    uint32_t vdm_ring_bytes;           /* Default: 128 KiB */
    uint32_t vertex_ring_bytes;        /* Default: 2 MiB */
    uint32_t fragment_ring_bytes;      /* Default: 1 MiB */
    uint32_t fragment_usse_bytes;      /* Default: 256 KiB */
    uint32_t transient_bytes_per_slot; /* Default: 4 MiB x 3 frame slots in LPDDR */
    uint32_t cdram_pool_bytes;         /* Default: 48 MiB suballocated CDRAM heap */
    uint32_t lpddr_pool_bytes;         /* Default: 32 MiB suballocated GPU-mapped LPDDR heap */
    uint32_t patcher_buffer_bytes;     /* Default: 2 MiB */
    uint32_t patcher_vusse_bytes;      /* Default: 256 KiB */
    uint32_t patcher_fusse_bytes;      /* Default: 256 KiB */
    uint32_t scenes_per_frame;         /* Default: 2 for main swapchain */
    SceGxmMultisampleMode msaa;        /* Default: SCE_GXM_MULTISAMPLE_NONE */
    bool     vsync;                    /* Default: true */
    bool     enable_runtime_cg;        /* Default: false (requires VITAGXM_HAS_RUNTIME_CG) */
    uint32_t render_width;             /* Internal render width (0 = native 960; e.g. 720 or 640) */
    uint32_t render_height;            /* Internal render height (0 = native 544; e.g. 408 or 368) */
    bool     present_nearest;          /* False = smooth bilinear upscale (default), true = crisp nearest */
} VgxmDesc;

typedef struct {
    uint32_t width;
    uint32_t height;
    bool     with_depth;
    bool     swizzled;                 /* Default: false (linear color target) */
    VgxmMemDomain domain;              /* Default: VGXM_MEM_CDRAM */
    SceGxmMultisampleMode msaa;        /* Default: SCE_GXM_MULTISAMPLE_NONE */
    bool     depth_only;               /* If true, no color buffer (shadow-map FBO) */
    bool     depth_sampleable;         /* If true, uses linear DF32M + force-store for sampling */
    bool     preserve_depth;           /* If true, enables force-load + force-store across scenes */
    uint32_t scenes_per_frame;         /* 0 = default (4) */
    VgxmColorFormat color_format;      /* Default: VGXM_COLOR_RGBA8 */
} VgxmTargetDesc;

typedef struct {
    size_t        size;
    size_t        align;               /* Default: 16 */
    VgxmMemDomain domain;              /* Default: VGXM_MEM_CDRAM */
    const void   *initial_data;        /* Optional initial upload */
} VgxmBufferDesc;

typedef struct {
    uint32_t          width;
    uint32_t          height;
    uint32_t          mip_levels;      /* 0 or 1 = single level */
    VgxmTextureFormat format;
    VgxmMemDomain     domain;          /* Default: VGXM_MEM_CDRAM */
    bool              swizzled;        /* Linear by default; true = SGX Morton-swizzled */
    VgxmFilter        min_filter;      /* Default: VGXM_FILTER_LINEAR */
    VgxmFilter        mag_filter;      /* Default: VGXM_FILTER_LINEAR */
    VgxmWrap          wrap_u;          /* Default: VGXM_WRAP_CLAMP */
    VgxmWrap          wrap_v;          /* Default: VGXM_WRAP_CLAMP */
    const void       *initial_data;    /* Optional level-0 pixels */
    size_t            initial_bytes;   /* 0 = auto for uncompressed formats */
    const uint32_t   *palette_rgba;    /* 256 RGBA8 entries for VGXM_TEX_P8_RGBA */
    bool              pre_swizzled;    /* If false & swizzled==true, CPU Morton-swizzles on upload */
} VgxmTextureDesc;

typedef struct {
    uint32_t          size;            /* Power-of-two face width & height (e.g. 64, 128, 256, 512) */
    uint32_t          mip_levels;      /* 0 or 1 = single level */
    VgxmTextureFormat format;          /* Uncompressed or DXT1/3/5 */
    VgxmMemDomain     domain;          /* Default: VGXM_MEM_CDRAM */
    VgxmFilter        min_filter;      /* Default: VGXM_FILTER_LINEAR */
    VgxmFilter        mag_filter;      /* Default: VGXM_FILTER_LINEAR */
    const void       *face_data[6];    /* Optional level-0 pixels for +X,-X,+Y,-Y,+Z,-Z */
    bool              pre_swizzled;    /* If false, CPU Morton-swizzles each linear face on upload */
} VgxmCubeTextureDesc;

typedef struct {
    const char             *semantic;        /* Vertex shader input parameter name */
    uint16_t                stream_index;
    uint16_t                offset;
    SceGxmAttributeFormat   format;          /* e.g. SCE_GXM_ATTRIBUTE_FORMAT_F32 */
    uint8_t                 component_count; /* 1..4 */
} VgxmVertexAttrib;

typedef struct {
    uint16_t           stride;
    SceGxmIndexSource  index_source;         /* Default: SCE_GXM_INDEX_SOURCE_INDEX_16BIT */
} VgxmVertexStream;

typedef struct {
    const VgxmShader          *vertex_shader;
    const VgxmShader          *fragment_shader;
    VgxmVertexAttrib           attribs[VGXM_MAX_ATTRIBS];
    uint32_t                   attrib_count;
    VgxmVertexStream           streams[VGXM_MAX_STREAMS];
    uint32_t                   stream_count;
    VgxmBlendPreset            blend;
    SceGxmBlendInfo            custom_blend;  /* Used only when blend == VGXM_BLEND_CUSTOM */
    bool                       color_write_disable;
    bool                       depth_test;
    bool                       depth_write;
    VgxmDepthFunc              depth_func;    /* Default: VGXM_DEPTH_LEQUAL */
    VgxmCullMode               cull;          /* Default: VGXM_CULL_NONE */
    SceGxmOutputRegisterFormat output_format; /* Default: SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4 */
    SceGxmMultisampleMode      msaa;          /* Default: SCE_GXM_MULTISAMPLE_NONE */
    uint8_t                    color_mask;    /* 0 = VGXM_COLOR_MASK_ALL (unless color_write_disable) */
    VgxmStencilDesc            stencil;       /* Optional stencil test/write state */
    VgxmPolygonMode            polygon_mode;  /* Default: VGXM_POLY_FILL */
    int32_t                    depth_bias_factor;
    int32_t                    depth_bias_units;
    uint32_t                   line_width;    /* 0 or 1 = 1px */
} VgxmPipelineDesc;

typedef struct {
    bool    clear_color;
    float   r, g, b, a;
    bool    clear_depth;
    float   depth;
    bool    clear_stencil;
    uint8_t stencil;
} VgxmClear;

typedef struct {
    uint64_t frame_index;
    uint32_t draws;
    uint32_t vertices;
    uint32_t transient_peak_bytes;
    uint32_t cdram_used_bytes;
    uint32_t cdram_total_bytes;
    uint32_t lpddr_used_bytes;
    uint32_t lpddr_total_bytes;
    uint32_t display_errors;
    float    frame_cpu_ms;
    float    end_scene_ms;
    float    display_queue_ms;
    uint32_t redundant_skips;    /* Driver state calls avoided by state shadowing */
    uint32_t validation_errors;  /* Validation warnings/errors reported in the frame */
} VgxmStats;

typedef struct {
    float       duration_sec;      /* Total splash duration in seconds (default: 2.6f) */
    bool        skippable;         /* Allow skipping with face buttons or START (default: true) */
    const char *subtitle;          /* Optional custom subtitle (default: "NATIVE SCEGXM  -  PURE MIT") */
    const char *capture_bmp_path;  /* Optional path to save peak splash frame (~55%) as 24-bit BMP */
} VgxmIntroDesc;

#ifdef __cplusplus
}
#endif

#endif /* VITAGXM_TYPES_H */
