/* SPDX-License-Identifier: MIT */
#include <vitagxm/vitagxm_2d.h>
#include "vgxm_internal.h"
#include "vgxm_builtin_shaders.h"

#include <stdarg.h>
#include <stdio.h>

#define VGXM_2D_MAX_QUADS 1024u

typedef struct {
    float    x, y;
    float    u, v;
    uint32_t abgr;
} Vgxm2DVert;

typedef struct {
    bool                          initialized;
    bool                          in_batch;
    VgxmShader                   *vs;
    VgxmShader                   *fs;
    VgxmPipeline                 *pipe;
    const SceGxmProgramParameter *u_inv_size;
    VgxmTexture                  *white_tex;
    VgxmTexture                  *font_tex;
    const VgxmTexture            *cur_tex;
    Vgxm2DVert                   *verts;
    uint16_t                     *indices;
    uint32_t                      quad_count;
} Vgxm2DState;

static Vgxm2DState g_2d;

/*
 * Clean-room compact 5x7 ASCII bitmap font (glyphs 32..95, lowercase folds to uppercase).
 * Each glyph is 5 columns x 7 rows packed into 5 bytes (LSB = top row).
 */
static const uint8_t kFont5x7[64][5] = {
    {0x00,0x00,0x00,0x00,0x00}, /* ' ' */
    {0x00,0x00,0x5F,0x00,0x00}, /* '!' */
    {0x00,0x07,0x00,0x07,0x00}, /* '"' */
    {0x14,0x7F,0x14,0x7F,0x14}, /* '#' */
    {0x24,0x2A,0x7F,0x2A,0x12}, /* '$' */
    {0x23,0x13,0x08,0x64,0x62}, /* '%' */
    {0x36,0x49,0x55,0x22,0x50}, /* '&' */
    {0x00,0x05,0x03,0x00,0x00}, /* ''' */
    {0x00,0x1C,0x22,0x41,0x00}, /* '(' */
    {0x00,0x41,0x22,0x1C,0x00}, /* ')' */
    {0x14,0x08,0x3E,0x08,0x14}, /* '*' */
    {0x08,0x08,0x3E,0x08,0x08}, /* '+' */
    {0x00,0x50,0x30,0x00,0x00}, /* ',' */
    {0x08,0x08,0x08,0x08,0x08}, /* '-' */
    {0x00,0x60,0x60,0x00,0x00}, /* '.' */
    {0x20,0x10,0x08,0x04,0x02}, /* '/' */
    {0x3E,0x51,0x49,0x45,0x3E}, /* '0' */
    {0x00,0x42,0x7F,0x40,0x00}, /* '1' */
    {0x42,0x61,0x51,0x49,0x46}, /* '2' */
    {0x21,0x41,0x45,0x4B,0x31}, /* '3' */
    {0x18,0x14,0x12,0x7F,0x10}, /* '4' */
    {0x27,0x45,0x45,0x45,0x39}, /* '5' */
    {0x3C,0x4A,0x49,0x49,0x30}, /* '6' */
    {0x01,0x71,0x09,0x05,0x03}, /* '7' */
    {0x36,0x49,0x49,0x49,0x36}, /* '8' */
    {0x06,0x49,0x49,0x29,0x1E}, /* '9' */
    {0x00,0x36,0x36,0x00,0x00}, /* ':' */
    {0x00,0x56,0x36,0x00,0x00}, /* ';' */
    {0x08,0x14,0x22,0x41,0x00}, /* '<' */
    {0x14,0x14,0x14,0x14,0x14}, /* '=' */
    {0x00,0x41,0x22,0x14,0x08}, /* '>' */
    {0x02,0x01,0x51,0x09,0x06}, /* '?' */
    {0x32,0x49,0x79,0x41,0x3E}, /* '@' */
    {0x7E,0x11,0x11,0x11,0x7E}, /* 'A' */
    {0x7F,0x49,0x49,0x49,0x36}, /* 'B' */
    {0x3E,0x41,0x41,0x41,0x22}, /* 'C' */
    {0x7F,0x41,0x41,0x22,0x1C}, /* 'D' */
    {0x7F,0x49,0x49,0x49,0x41}, /* 'E' */
    {0x7F,0x09,0x09,0x09,0x01}, /* 'F' */
    {0x3E,0x41,0x49,0x49,0x7A}, /* 'G' */
    {0x7F,0x08,0x08,0x08,0x7F}, /* 'H' */
    {0x00,0x41,0x7F,0x41,0x00}, /* 'I' */
    {0x20,0x40,0x41,0x3F,0x01}, /* 'J' */
    {0x7F,0x08,0x14,0x22,0x41}, /* 'K' */
    {0x7F,0x40,0x40,0x40,0x40}, /* 'L' */
    {0x7F,0x02,0x0C,0x02,0x7F}, /* 'M' */
    {0x7F,0x04,0x08,0x10,0x7F}, /* 'N' */
    {0x3E,0x41,0x41,0x41,0x3E}, /* 'O' */
    {0x7F,0x09,0x09,0x09,0x06}, /* 'P' */
    {0x3E,0x41,0x51,0x21,0x5E}, /* 'Q' */
    {0x7F,0x09,0x19,0x29,0x46}, /* 'R' */
    {0x46,0x49,0x49,0x49,0x31}, /* 'S' */
    {0x01,0x01,0x7F,0x01,0x01}, /* 'T' */
    {0x3F,0x40,0x40,0x40,0x3F}, /* 'U' */
    {0x1F,0x20,0x40,0x20,0x1F}, /* 'V' */
    {0x3F,0x40,0x38,0x40,0x3F}, /* 'W' */
    {0x63,0x14,0x08,0x14,0x63}, /* 'X' */
    {0x07,0x08,0x70,0x08,0x07}, /* 'Y' */
    {0x61,0x51,0x49,0x45,0x43}, /* 'Z' */
    {0x00,0x7F,0x41,0x41,0x00}, /* '[' */
    {0x02,0x04,0x08,0x10,0x20}, /* '\' */
    {0x00,0x41,0x41,0x7F,0x00}, /* ']' */
    {0x04,0x02,0x01,0x02,0x04}, /* '^' */
    {0x40,0x40,0x40,0x40,0x40}  /* '_' */
};

static VgxmTexture *build_font_atlas(void) {
    /* 16 cols x 4 rows of 8x8 cells = 128x32 RGBA8 texture */
    const uint32_t w = 128u, h = 32u;
    uint32_t *pix = (uint32_t *)calloc((size_t)w * h, sizeof(uint32_t));
    if (!pix) return NULL;

    for (uint32_t g = 0; g < 64u; ++g) {
        uint32_t gx = (g & 15u) * 8u;
        uint32_t gy = (g >> 4) * 8u;
        for (uint32_t col = 0; col < 5u; ++col) {
            uint8_t bits = kFont5x7[g][col];
            for (uint32_t row = 0; row < 7u; ++row) {
                if (bits & (1u << row)) {
                    pix[(gy + row) * w + (gx + col + 1u)] = 0xFFFFFFFFu;
                }
            }
        }
    }

    VgxmTextureDesc td;
    memset(&td, 0, sizeof(td));
    td.width = w;
    td.height = h;
    td.format = VGXM_TEX_RGBA8;
    td.domain = VGXM_MEM_CDRAM;
    td.swizzled = true;
    td.min_filter = VGXM_FILTER_NEAREST;
    td.mag_filter = VGXM_FILTER_NEAREST;
    td.wrap_u = VGXM_WRAP_CLAMP;
    td.wrap_v = VGXM_WRAP_CLAMP;
    td.initial_data = pix;
    VgxmTexture *tex = vgxm_texture_create(&td);
    free(pix);
    return tex;
}

VgxmResult vgxm_2d_init(void) {
    if (!g_vgxm.initialized) return VGXM_ERR_NOT_INIT;
    if (g_2d.initialized) return VGXM_OK;
    memset(&g_2d, 0, sizeof(g_2d));

    g_2d.vs = vgxm_shader_from_gxp(kVgxmBatch2DVertGxp, sizeof(kVgxmBatch2DVertGxp), VGXM_STAGE_VERTEX);
    g_2d.fs = vgxm_shader_from_gxp(kVgxmBatch2DFragGxp, sizeof(kVgxmBatch2DFragGxp), VGXM_STAGE_FRAGMENT);
    if (!g_2d.vs || !g_2d.fs) {
        vgxm_2d_shutdown();
        return VGXM_ERR_SHADER;
    }

    VgxmPipelineDesc pd;
    vgxm_pipeline_desc_defaults(&pd);
    pd.vertex_shader = g_2d.vs;
    pd.fragment_shader = g_2d.fs;
    pd.attrib_count = 3u;
    pd.attribs[0] = (VgxmVertexAttrib){ "a_pos", 0, 0,                   SCE_GXM_ATTRIBUTE_FORMAT_F32,  2 };
    pd.attribs[1] = (VgxmVertexAttrib){ "a_uv",  0, 2u * sizeof(float),  SCE_GXM_ATTRIBUTE_FORMAT_F32,  2 };
    pd.attribs[2] = (VgxmVertexAttrib){ "a_col", 0, 4u * sizeof(float),  SCE_GXM_ATTRIBUTE_FORMAT_U8N,  4 };
    pd.stream_count = 1u;
    pd.streams[0] = (VgxmVertexStream){ sizeof(Vgxm2DVert), SCE_GXM_INDEX_SOURCE_INDEX_16BIT };
    pd.blend = VGXM_BLEND_ALPHA;
    pd.depth_test = false;
    pd.depth_write = false;
    pd.cull = VGXM_CULL_NONE;
    pd.msaa = g_vgxm.desc.msaa;

    g_2d.pipe = vgxm_pipeline_create(&pd);
    g_2d.u_inv_size = vgxm_shader_param(g_2d.vs, "u_inv_size");

    /* 4x4 solid white texture */
    uint32_t white[16];
    for (int i = 0; i < 16; ++i) white[i] = 0xFFFFFFFFu;
    VgxmTextureDesc wd;
    memset(&wd, 0, sizeof(wd));
    wd.width = 4u;
    wd.height = 4u;
    wd.format = VGXM_TEX_RGBA8;
    wd.domain = VGXM_MEM_CDRAM;
    wd.min_filter = VGXM_FILTER_NEAREST;
    wd.mag_filter = VGXM_FILTER_NEAREST;
    wd.initial_data = white;
    g_2d.white_tex = vgxm_texture_create(&wd);
    g_2d.font_tex = build_font_atlas();

    g_2d.verts = (Vgxm2DVert *)malloc(VGXM_2D_MAX_QUADS * 4u * sizeof(Vgxm2DVert));
    g_2d.indices = (uint16_t *)malloc(VGXM_2D_MAX_QUADS * 6u * sizeof(uint16_t));
    if (!g_2d.pipe || !g_2d.white_tex || !g_2d.font_tex || !g_2d.verts || !g_2d.indices) {
        vgxm_2d_shutdown();
        return VGXM_ERR_OUT_OF_MEMORY;
    }

    for (uint32_t i = 0; i < VGXM_2D_MAX_QUADS; ++i) {
        uint16_t v = (uint16_t)(i * 4u);
        g_2d.indices[i * 6u + 0u] = (uint16_t)(v + 0u);
        g_2d.indices[i * 6u + 1u] = (uint16_t)(v + 1u);
        g_2d.indices[i * 6u + 2u] = (uint16_t)(v + 2u);
        g_2d.indices[i * 6u + 3u] = (uint16_t)(v + 0u);
        g_2d.indices[i * 6u + 4u] = (uint16_t)(v + 2u);
        g_2d.indices[i * 6u + 5u] = (uint16_t)(v + 3u);
    }

    g_2d.initialized = true;
    return VGXM_OK;
}

void vgxm_2d_shutdown(void) {
    free(g_2d.verts);
    free(g_2d.indices);
    if (g_2d.font_tex)  vgxm_texture_destroy(g_2d.font_tex);
    if (g_2d.white_tex) vgxm_texture_destroy(g_2d.white_tex);
    if (g_2d.pipe)      vgxm_pipeline_destroy(g_2d.pipe);
    if (g_2d.fs)        vgxm_shader_destroy(g_2d.fs);
    if (g_2d.vs)        vgxm_shader_destroy(g_2d.vs);
    memset(&g_2d, 0, sizeof(g_2d));
}

void vgxm_2d_begin(void) {
    if (!g_2d.initialized || !g_vgxm.in_pass) return;
    g_2d.in_batch = true;
    g_2d.quad_count = 0u;
    g_2d.cur_tex = g_2d.white_tex;
}

void vgxm_2d_flush(void) {
    if (!g_2d.in_batch || g_2d.quad_count == 0u || !g_vgxm.in_pass) return;

    size_t vb_sz = (size_t)g_2d.quad_count * 4u * sizeof(Vgxm2DVert);
    size_t ib_sz = (size_t)g_2d.quad_count * 6u * sizeof(uint16_t);
    void *vb = vgxm_alloc_transient(vb_sz, 16u);
    void *ib = vgxm_alloc_transient(ib_sz, 16u);
    if (vb && ib) {
        memcpy(vb, g_2d.verts, vb_sz);
        memcpy(ib, g_2d.indices, ib_sz);

        vgxm_bind_pipeline(g_2d.pipe);
        vgxm_bind_vertex_stream(0u, vb);
        vgxm_bind_texture(0u, g_2d.cur_tex ? g_2d.cur_tex : g_2d.white_tex);

        float inv_sz[2] = { 1.0f / (float)g_vgxm.pass_w, 1.0f / (float)g_vgxm.pass_h };
        void *vu = vgxm_reserve_vertex_uniforms();
        vgxm_uniform_set_floats(vu, g_2d.u_inv_size, inv_sz, 2u);

        vgxm_draw_indexed(VGXM_PRIM_TRIANGLES, VGXM_INDEX_U16, ib, g_2d.quad_count * 6u);
    }
    g_2d.quad_count = 0u;
}

void vgxm_2d_sprite(const VgxmTexture *tex,
                    float x, float y, float w, float h,
                    float u0, float v0, float u1, float v1,
                    uint32_t abgr) {
    if (!g_2d.in_batch) return;
    const VgxmTexture *t = tex ? tex : g_2d.white_tex;
    if ((t != g_2d.cur_tex && g_2d.quad_count > 0u) || g_2d.quad_count >= VGXM_2D_MAX_QUADS) {
        vgxm_2d_flush();
    }
    g_2d.cur_tex = t;

    Vgxm2DVert *v = &g_2d.verts[g_2d.quad_count * 4u];
    v[0] = (Vgxm2DVert){ x,     y,     u0, v0, abgr };
    v[1] = (Vgxm2DVert){ x + w, y,     u1, v0, abgr };
    v[2] = (Vgxm2DVert){ x + w, y + h, u1, v1, abgr };
    v[3] = (Vgxm2DVert){ x,     y + h, u0, v1, abgr };
    g_2d.quad_count++;
}

void vgxm_2d_rect(float x, float y, float w, float h, uint32_t abgr) {
    vgxm_2d_sprite(g_2d.white_tex, x, y, w, h, 0.0f, 0.0f, 1.0f, 1.0f, abgr);
}

void vgxm_2d_text(float x, float y, float scale, uint32_t abgr, const char *text) {
    if (!g_2d.in_batch || !text) return;
    if (scale <= 0.0f) scale = 1.0f;
    float cx = x;
    float cy = y;
    const float adv = 6.0f * scale;
    const float gw  = 8.0f * scale;
    const float gh  = 8.0f * scale;

    for (const unsigned char *p = (const unsigned char *)text; *p; ++p) {
        unsigned char c = *p;
        if (c == '\n') {
            cx = x;
            cy += 9.0f * scale;
            continue;
        }
        if (c >= 'a' && c <= 'z') c = (unsigned char)(c - 'a' + 'A');
        if (c < 32u || c > 95u) c = '?';
        uint32_t idx = (uint32_t)(c - 32u);
        float u0 = (float)((idx & 15u) * 8u) / 128.0f;
        float v0 = (float)((idx >> 4) * 8u) / 32.0f;
        float u1 = u0 + (8.0f / 128.0f);
        float v1 = v0 + (8.0f / 32.0f);
        vgxm_2d_sprite(g_2d.font_tex, cx, cy, gw, gh, u0, v0, u1, v1, abgr);
        cx += adv;
    }
}

void vgxm_2d_printf(float x, float y, float scale, uint32_t abgr, const char *fmt, ...) {
    if (!g_2d.in_batch || !fmt) return;
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    vgxm_2d_text(x, y, scale, abgr, buf);
}

void vgxm_2d_end(void) {
    if (!g_2d.in_batch) return;
    vgxm_2d_flush();
    g_2d.in_batch = false;
}

bool vgxm_2d_is_initialized(void) {
    return g_2d.initialized;
}

bool vgxm_2d_in_batch(void) {
    return g_2d.in_batch;
}

void vgxm_builtin_2d_shaders(const void **out_vs_gxp, size_t *out_vs_size,
                             const void **out_fs_gxp, size_t *out_fs_size) {
    if (out_vs_gxp)  *out_vs_gxp  = kVgxmBatch2DVertGxp;
    if (out_vs_size) *out_vs_size = sizeof(kVgxmBatch2DVertGxp);
    if (out_fs_gxp)  *out_fs_gxp  = kVgxmBatch2DFragGxp;
    if (out_fs_size) *out_fs_size = sizeof(kVgxmBatch2DFragGxp);
}
