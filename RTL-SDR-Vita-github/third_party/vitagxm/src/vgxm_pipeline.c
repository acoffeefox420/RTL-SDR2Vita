/* SPDX-License-Identifier: MIT */
#include "vgxm_internal.h"
#include "vgxm_builtin_shaders.h"

static SceGxmDepthFunc to_gxm_depth_func(VgxmDepthFunc fn) {
    switch (fn) {
    case VGXM_DEPTH_NEVER:    return SCE_GXM_DEPTH_FUNC_NEVER;
    case VGXM_DEPTH_LESS:     return SCE_GXM_DEPTH_FUNC_LESS;
    case VGXM_DEPTH_EQUAL:    return SCE_GXM_DEPTH_FUNC_EQUAL;
    case VGXM_DEPTH_LEQUAL:   return SCE_GXM_DEPTH_FUNC_LESS_EQUAL;
    case VGXM_DEPTH_GREATER:  return SCE_GXM_DEPTH_FUNC_GREATER;
    case VGXM_DEPTH_NOTEQUAL: return SCE_GXM_DEPTH_FUNC_NOT_EQUAL;
    case VGXM_DEPTH_GEQUAL:   return SCE_GXM_DEPTH_FUNC_GREATER_EQUAL;
    case VGXM_DEPTH_ALWAYS:
    default:                  return SCE_GXM_DEPTH_FUNC_ALWAYS;
    }
}

static SceGxmStencilFunc to_gxm_stencil_func(VgxmStencilFunc fn) {
    switch (fn) {
    case VGXM_STENCIL_NEVER:    return SCE_GXM_STENCIL_FUNC_NEVER;
    case VGXM_STENCIL_LESS:     return SCE_GXM_STENCIL_FUNC_LESS;
    case VGXM_STENCIL_EQUAL:    return SCE_GXM_STENCIL_FUNC_EQUAL;
    case VGXM_STENCIL_LEQUAL:   return SCE_GXM_STENCIL_FUNC_LESS_EQUAL;
    case VGXM_STENCIL_GREATER:  return SCE_GXM_STENCIL_FUNC_GREATER;
    case VGXM_STENCIL_NOTEQUAL: return SCE_GXM_STENCIL_FUNC_NOT_EQUAL;
    case VGXM_STENCIL_GEQUAL:   return SCE_GXM_STENCIL_FUNC_GREATER_EQUAL;
    case VGXM_STENCIL_ALWAYS:
    default:                    return SCE_GXM_STENCIL_FUNC_ALWAYS;
    }
}

static SceGxmStencilOp to_gxm_stencil_op(VgxmStencilOp op) {
    switch (op) {
    case VGXM_STENCIL_OP_ZERO:      return SCE_GXM_STENCIL_OP_ZERO;
    case VGXM_STENCIL_OP_REPLACE:   return SCE_GXM_STENCIL_OP_REPLACE;
    case VGXM_STENCIL_OP_INCR:      return SCE_GXM_STENCIL_OP_INCR;
    case VGXM_STENCIL_OP_DECR:      return SCE_GXM_STENCIL_OP_DECR;
    case VGXM_STENCIL_OP_INVERT:    return SCE_GXM_STENCIL_OP_INVERT;
    case VGXM_STENCIL_OP_INCR_WRAP: return SCE_GXM_STENCIL_OP_INCR_WRAP;
    case VGXM_STENCIL_OP_DECR_WRAP: return SCE_GXM_STENCIL_OP_DECR_WRAP;
    case VGXM_STENCIL_OP_KEEP:
    default:                        return SCE_GXM_STENCIL_OP_KEEP;
    }
}

static SceGxmPolygonMode to_gxm_poly_mode(VgxmPolygonMode mode) {
    switch (mode) {
    case VGXM_POLY_WIREFRAME: return SCE_GXM_POLYGON_MODE_TRIANGLE_LINE;
    case VGXM_POLY_POINT:     return SCE_GXM_POLYGON_MODE_TRIANGLE_POINT;
    case VGXM_POLY_FILL:
    default:                  return SCE_GXM_POLYGON_MODE_TRIANGLE_FILL;
    }
}

static SceGxmCullMode to_gxm_cull(VgxmCullMode c) {
    switch (c) {
    case VGXM_CULL_CW:  return SCE_GXM_CULL_CW;
    case VGXM_CULL_CCW: return SCE_GXM_CULL_CCW;
    case VGXM_CULL_NONE:
    default:            return SCE_GXM_CULL_NONE;
    }
}

static SceGxmPrimitiveType to_gxm_prim(VgxmPrimitive p) {
    switch (p) {
    case VGXM_PRIM_TRIANGLE_STRIP: return SCE_GXM_PRIMITIVE_TRIANGLE_STRIP;
    case VGXM_PRIM_TRIANGLE_FAN:   return SCE_GXM_PRIMITIVE_TRIANGLE_FAN;
    case VGXM_PRIM_LINES:          return SCE_GXM_PRIMITIVE_LINES;
    case VGXM_PRIM_POINTS:         return SCE_GXM_PRIMITIVE_POINTS;
    case VGXM_PRIM_TRIANGLES:
    default:                       return SCE_GXM_PRIMITIVE_TRIANGLES;
    }
}

static uint8_t to_gxm_color_mask(uint8_t mask) {
    uint8_t out = SCE_GXM_COLOR_MASK_NONE;
    if (mask & VGXM_COLOR_MASK_R) out |= SCE_GXM_COLOR_MASK_R;
    if (mask & VGXM_COLOR_MASK_G) out |= SCE_GXM_COLOR_MASK_G;
    if (mask & VGXM_COLOR_MASK_B) out |= SCE_GXM_COLOR_MASK_B;
    if (mask & VGXM_COLOR_MASK_A) out |= SCE_GXM_COLOR_MASK_A;
    return out;
}

static bool stencil_equal(const VgxmStencilDesc *a, const VgxmStencilDesc *b) {
    if (a->enabled != b->enabled) return false;
    if (!a->enabled) return true;
    return a->two_sided == b->two_sided &&
           memcmp(&a->front, &b->front, sizeof(VgxmStencilSide)) == 0 &&
           (!a->two_sided || memcmp(&a->back, &b->back, sizeof(VgxmStencilSide)) == 0);
}

SceGxmBlendInfo vgxm_make_blend_info(SceGxmBlendFunc color_func,
                                     SceGxmBlendFactor color_src,
                                     SceGxmBlendFactor color_dst,
                                     SceGxmBlendFunc alpha_func,
                                     SceGxmBlendFactor alpha_src,
                                     SceGxmBlendFactor alpha_dst,
                                     uint8_t color_mask) {
    SceGxmBlendInfo info;
    memset(&info, 0, sizeof(info));
    info.colorMask = to_gxm_color_mask(color_mask);
    info.colorFunc = color_func;
    info.alphaFunc = alpha_func;
    info.colorSrc  = color_src;
    info.colorDst  = color_dst;
    info.alphaSrc  = alpha_src;
    info.alphaDst  = alpha_dst;
    return info;
}

static void fill_blend_info(const VgxmPipelineDesc *desc, SceGxmBlendInfo *out) {
    memset(out, 0, sizeof(*out));
    if (desc->blend == VGXM_BLEND_CUSTOM) {
        *out = desc->custom_blend;
        return;
    }

    uint8_t mask = desc->color_write_disable
                       ? VGXM_COLOR_MASK_NONE
                       : (desc->color_mask ? desc->color_mask : (uint8_t)VGXM_COLOR_MASK_ALL);
    out->colorMask = to_gxm_color_mask(mask);
    out->colorFunc = SCE_GXM_BLEND_FUNC_NONE;
    out->alphaFunc = SCE_GXM_BLEND_FUNC_NONE;
    out->colorSrc  = SCE_GXM_BLEND_FACTOR_ONE;
    out->colorDst  = SCE_GXM_BLEND_FACTOR_ZERO;
    out->alphaSrc  = SCE_GXM_BLEND_FACTOR_ONE;
    out->alphaDst  = SCE_GXM_BLEND_FACTOR_ZERO;

    switch (desc->blend) {
    case VGXM_BLEND_ALPHA:
        out->colorFunc = SCE_GXM_BLEND_FUNC_ADD;
        out->alphaFunc = SCE_GXM_BLEND_FUNC_ADD;
        out->colorSrc  = SCE_GXM_BLEND_FACTOR_SRC_ALPHA;
        out->colorDst  = SCE_GXM_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        out->alphaSrc  = SCE_GXM_BLEND_FACTOR_ONE;
        out->alphaDst  = SCE_GXM_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        break;
    case VGXM_BLEND_PREMUL_ALPHA:
        out->colorFunc = SCE_GXM_BLEND_FUNC_ADD;
        out->alphaFunc = SCE_GXM_BLEND_FUNC_ADD;
        out->colorSrc  = SCE_GXM_BLEND_FACTOR_ONE;
        out->colorDst  = SCE_GXM_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        out->alphaSrc  = SCE_GXM_BLEND_FACTOR_ONE;
        out->alphaDst  = SCE_GXM_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        break;
    case VGXM_BLEND_ADDITIVE:
        out->colorFunc = SCE_GXM_BLEND_FUNC_ADD;
        out->alphaFunc = SCE_GXM_BLEND_FUNC_ADD;
        out->colorSrc  = SCE_GXM_BLEND_FACTOR_SRC_ALPHA;
        out->colorDst  = SCE_GXM_BLEND_FACTOR_ONE;
        out->alphaSrc  = SCE_GXM_BLEND_FACTOR_ONE;
        out->alphaDst  = SCE_GXM_BLEND_FACTOR_ONE;
        break;
    case VGXM_BLEND_MULTIPLY:
        out->colorFunc = SCE_GXM_BLEND_FUNC_ADD;
        out->alphaFunc = SCE_GXM_BLEND_FUNC_ADD;
        out->colorSrc  = SCE_GXM_BLEND_FACTOR_DST_COLOR;
        out->colorDst  = SCE_GXM_BLEND_FACTOR_ZERO;
        out->alphaSrc  = SCE_GXM_BLEND_FACTOR_DST_ALPHA;
        out->alphaDst  = SCE_GXM_BLEND_FACTOR_ZERO;
        break;
    case VGXM_BLEND_NONE:
    default:
        break;
    }
}

void vgxm_pipeline_desc_defaults(VgxmPipelineDesc *desc) {
    if (!desc) return;
    memset(desc, 0, sizeof(*desc));
    desc->blend         = VGXM_BLEND_NONE;
    desc->depth_test    = true;
    desc->depth_write   = true;
    desc->depth_func    = VGXM_DEPTH_LEQUAL;
    desc->cull          = VGXM_CULL_NONE;
    desc->output_format = SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4;
    desc->msaa          = SCE_GXM_MULTISAMPLE_NONE;
    desc->color_mask    = VGXM_COLOR_MASK_ALL;
    desc->polygon_mode  = VGXM_POLY_FILL;
    desc->line_width    = 1u;
    desc->stencil.front.func         = VGXM_STENCIL_ALWAYS;
    desc->stencil.front.compare_mask = 0xFFu;
    desc->stencil.front.write_mask   = 0xFFu;
    desc->stencil.back               = desc->stencil.front;
}

VgxmPipeline *vgxm_pipeline_create(const VgxmPipelineDesc *desc) {
    if (!g_vgxm.initialized || !desc || !desc->vertex_shader || !desc->fragment_shader) {
        vgxm_report_error(VGXM_ERR_INVALID_ARG, "vgxm_pipeline_create", "missing vertex or fragment shader");
        return NULL;
    }
    if (desc->attrib_count > VGXM_MAX_ATTRIBS || desc->stream_count > VGXM_MAX_STREAMS) {
        vgxm_report_error(VGXM_ERR_VALIDATION, "vgxm_pipeline_create", "attrib_count or stream_count exceeds limits");
        return NULL;
    }

    SceGxmVertexAttribute gxm_attribs[VGXM_MAX_ATTRIBS];
    SceGxmVertexStream    gxm_streams[VGXM_MAX_STREAMS];
    uint32_t active_attribs = 0u;

    for (uint32_t i = 0; i < desc->attrib_count; ++i) {
        const VgxmVertexAttrib *a = &desc->attribs[i];
        const SceGxmProgramParameter *param = vgxm_shader_param(desc->vertex_shader, a->semantic);
        if (!param) continue;
        gxm_attribs[active_attribs].streamIndex    = a->stream_index;
        gxm_attribs[active_attribs].offset         = a->offset;
        gxm_attribs[active_attribs].format         = a->format;
        gxm_attribs[active_attribs].componentCount = a->component_count;
        gxm_attribs[active_attribs].regIndex       = (uint16_t)sceGxmProgramParameterGetResourceIndex(param);
        active_attribs++;
    }

    for (uint32_t i = 0; i < desc->stream_count; ++i) {
        gxm_streams[i].stride      = desc->streams[i].stride;
        gxm_streams[i].indexSource = desc->streams[i].index_source;
    }

    VgxmPipeline *pipe = (VgxmPipeline *)calloc(1, sizeof(VgxmPipeline));
    if (!pipe) return NULL;

    if (sceGxmShaderPatcherCreateVertexProgram(
            g_vgxm.patcher,
            desc->vertex_shader->patcher_id,
            gxm_attribs,
            active_attribs,
            gxm_streams,
            desc->stream_count,
            &pipe->vprog) < 0) {
        vgxm_report_error(VGXM_ERR_SHADER, "vgxm_pipeline_create", "sceGxmShaderPatcherCreateVertexProgram failed");
        free(pipe);
        return NULL;
    }

    SceGxmBlendInfo blend_info;
    fill_blend_info(desc, &blend_info);
    SceGxmOutputRegisterFormat out_fmt = desc->output_format;

    if (sceGxmShaderPatcherCreateFragmentProgram(
            g_vgxm.patcher,
            desc->fragment_shader->patcher_id,
            out_fmt,
            desc->msaa,
            &blend_info,
            desc->vertex_shader->program,
            &pipe->fprog) < 0) {
        vgxm_report_error(VGXM_ERR_SHADER, "vgxm_pipeline_create", "sceGxmShaderPatcherCreateFragmentProgram failed");
        sceGxmShaderPatcherReleaseVertexProgram(g_vgxm.patcher, pipe->vprog);
        free(pipe);
        return NULL;
    }

    pipe->depth_test        = desc->depth_test;
    pipe->depth_write       = desc->depth_write;
    pipe->depth_func        = desc->depth_func;
    pipe->cull              = desc->cull;
    pipe->stencil           = desc->stencil;
    pipe->polygon_mode      = desc->polygon_mode;
    pipe->depth_bias_factor = desc->depth_bias_factor;
    pipe->depth_bias_units  = desc->depth_bias_units;
    pipe->line_width        = desc->line_width ? desc->line_width : 1u;
    pipe->stream_count      = desc->stream_count;
    for (uint32_t i = 0; i < desc->stream_count; ++i) {
        pipe->stream_strides[i]      = desc->streams[i].stride;
        pipe->stream_index_source[i] = desc->streams[i].index_source;
    }
    return pipe;
}

static void pipeline_free_now(void *obj) {
    VgxmPipeline *pipe = (VgxmPipeline *)obj;
    if (!pipe) return;
    if (pipe->fprog && g_vgxm.patcher) sceGxmShaderPatcherReleaseFragmentProgram(g_vgxm.patcher, pipe->fprog);
    if (pipe->vprog && g_vgxm.patcher) sceGxmShaderPatcherReleaseVertexProgram(g_vgxm.patcher, pipe->vprog);
    free(pipe);
}

void vgxm_pipeline_destroy(VgxmPipeline *pipe) {
    if (!pipe) return;
    vgxm_defer(pipeline_free_now, pipe);
}

void vgxm_flush_state_cache(void) {
    memset(&g_vgxm.shadow, 0, sizeof(g_vgxm.shadow));
}

void vgxm_set_cull(VgxmCullMode cull) {
    if (!g_vgxm.in_pass) return;
    if (g_vgxm.shadow.cull_valid && g_vgxm.shadow.cull == cull) {
        g_vgxm.stats.redundant_skips++;
        return;
    }
    g_vgxm.shadow.cull_valid = true;
    g_vgxm.shadow.cull = cull;
    sceGxmSetCullMode(g_vgxm.ctx, to_gxm_cull(cull));
}

void vgxm_set_depth_state(bool depth_test, bool depth_write, VgxmDepthFunc func) {
    if (!g_vgxm.in_pass) return;
    VgxmDepthFunc eff_fn = depth_test ? func : VGXM_DEPTH_ALWAYS;
    if (g_vgxm.shadow.depth_valid &&
        g_vgxm.shadow.depth_test == depth_test &&
        g_vgxm.shadow.depth_write == depth_write &&
        g_vgxm.shadow.depth_func == eff_fn) {
        g_vgxm.stats.redundant_skips++;
        return;
    }
    g_vgxm.shadow.depth_valid = true;
    g_vgxm.shadow.depth_test  = depth_test;
    g_vgxm.shadow.depth_write = depth_write;
    g_vgxm.shadow.depth_func  = eff_fn;

    SceGxmDepthFunc df = to_gxm_depth_func(eff_fn);
    SceGxmDepthWriteMode dw = depth_write ? SCE_GXM_DEPTH_WRITE_ENABLED : SCE_GXM_DEPTH_WRITE_DISABLED;
    sceGxmSetFrontDepthFunc(g_vgxm.ctx, df);
    sceGxmSetBackDepthFunc(g_vgxm.ctx, df);
    sceGxmSetFrontDepthWriteEnable(g_vgxm.ctx, dw);
    sceGxmSetBackDepthWriteEnable(g_vgxm.ctx, dw);
}

void vgxm_set_depth_bias(int32_t factor, int32_t units) {
    if (!g_vgxm.in_pass) return;
    if (g_vgxm.shadow.bias_valid &&
        g_vgxm.shadow.bias_factor == factor &&
        g_vgxm.shadow.bias_units == units) {
        g_vgxm.stats.redundant_skips++;
        return;
    }
    g_vgxm.shadow.bias_valid  = true;
    g_vgxm.shadow.bias_factor = factor;
    g_vgxm.shadow.bias_units  = units;
    sceGxmSetFrontDepthBias(g_vgxm.ctx, factor, units);
    sceGxmSetBackDepthBias(g_vgxm.ctx, factor, units);
}

void vgxm_set_stencil_state(const VgxmStencilDesc *stencil) {
    if (!g_vgxm.in_pass) return;
    VgxmStencilDesc req;
    if (stencil && stencil->enabled) {
        req = *stencil;
    } else {
        memset(&req, 0, sizeof(req));
        req.enabled = false;
    }
    if (g_vgxm.shadow.stencil_valid && stencil_equal(&g_vgxm.shadow.stencil, &req)) {
        g_vgxm.stats.redundant_skips++;
        return;
    }
    g_vgxm.shadow.stencil_valid = true;
    g_vgxm.shadow.stencil = req;

    if (!req.enabled) {
        sceGxmSetFrontStencilFunc(g_vgxm.ctx, SCE_GXM_STENCIL_FUNC_ALWAYS,
                                  SCE_GXM_STENCIL_OP_KEEP, SCE_GXM_STENCIL_OP_KEEP, SCE_GXM_STENCIL_OP_KEEP,
                                  0xFFu, 0x00u);
        sceGxmSetBackStencilFunc(g_vgxm.ctx, SCE_GXM_STENCIL_FUNC_ALWAYS,
                                 SCE_GXM_STENCIL_OP_KEEP, SCE_GXM_STENCIL_OP_KEEP, SCE_GXM_STENCIL_OP_KEEP,
                                 0xFFu, 0x00u);
        return;
    }
    const VgxmStencilSide *f = &req.front;
    const VgxmStencilSide *b = req.two_sided ? &req.back : &req.front;
    sceGxmSetFrontStencilFunc(g_vgxm.ctx,
                              to_gxm_stencil_func(f->func),
                              to_gxm_stencil_op(f->fail_op),
                              to_gxm_stencil_op(f->depth_fail_op),
                              to_gxm_stencil_op(f->depth_pass_op),
                              f->compare_mask,
                              f->write_mask);
    sceGxmSetFrontStencilRef(g_vgxm.ctx, f->ref);
    sceGxmSetBackStencilFunc(g_vgxm.ctx,
                             to_gxm_stencil_func(b->func),
                             to_gxm_stencil_op(b->fail_op),
                             to_gxm_stencil_op(b->depth_fail_op),
                             to_gxm_stencil_op(b->depth_pass_op),
                             b->compare_mask,
                             b->write_mask);
    sceGxmSetBackStencilRef(g_vgxm.ctx, b->ref);
}

void vgxm_set_stencil_ref(uint8_t front_ref, uint8_t back_ref) {
    if (!g_vgxm.in_pass) return;
    if (g_vgxm.shadow.stencil_valid &&
        g_vgxm.shadow.stencil.front.ref == front_ref &&
        g_vgxm.shadow.stencil.back.ref == back_ref) {
        g_vgxm.stats.redundant_skips++;
        return;
    }
    g_vgxm.shadow.stencil.front.ref = front_ref;
    g_vgxm.shadow.stencil.back.ref  = back_ref;
    sceGxmSetFrontStencilRef(g_vgxm.ctx, front_ref);
    sceGxmSetBackStencilRef(g_vgxm.ctx, back_ref);
}

void vgxm_set_polygon_mode(VgxmPolygonMode mode) {
    if (!g_vgxm.in_pass) return;
    if (g_vgxm.shadow.poly_valid && g_vgxm.shadow.poly_mode == mode) {
        g_vgxm.stats.redundant_skips++;
        return;
    }
    g_vgxm.shadow.poly_valid = true;
    g_vgxm.shadow.poly_mode  = mode;
    SceGxmPolygonMode pm = to_gxm_poly_mode(mode);
    sceGxmSetFrontPolygonMode(g_vgxm.ctx, pm);
    sceGxmSetBackPolygonMode(g_vgxm.ctx, pm);
}

void vgxm_set_line_width(uint32_t width) {
    if (!g_vgxm.in_pass) return;
    uint32_t w = width ? width : 1u;
    if (g_vgxm.shadow.line_valid && g_vgxm.shadow.line_width == w) {
        g_vgxm.stats.redundant_skips++;
        return;
    }
    g_vgxm.shadow.line_valid = true;
    g_vgxm.shadow.line_width = w;
    sceGxmSetFrontPointLineWidth(g_vgxm.ctx, w);
    sceGxmSetBackPointLineWidth(g_vgxm.ctx, w);
}

void vgxm_bind_pipeline(const VgxmPipeline *pipe) {
    if (!g_vgxm.in_pass || !pipe) {
        if (!g_vgxm.in_pass) vgxm_report_error(VGXM_ERR_VALIDATION, "vgxm_bind_pipeline", "called outside active pass");
        return;
    }
    g_vgxm.bound_pipe = pipe;

    if (g_vgxm.shadow.vprog != pipe->vprog) {
        g_vgxm.shadow.vprog = pipe->vprog;
        sceGxmSetVertexProgram(g_vgxm.ctx, pipe->vprog);
    } else {
        g_vgxm.stats.redundant_skips++;
    }
    if (g_vgxm.shadow.fprog != pipe->fprog) {
        g_vgxm.shadow.fprog = pipe->fprog;
        sceGxmSetFragmentProgram(g_vgxm.ctx, pipe->fprog);
    } else {
        g_vgxm.stats.redundant_skips++;
    }

    vgxm_set_cull(pipe->cull);
    vgxm_set_depth_state(pipe->depth_test, pipe->depth_write, pipe->depth_func);
    vgxm_set_depth_bias(pipe->depth_bias_factor, pipe->depth_bias_units);
    vgxm_set_stencil_state(&pipe->stencil);
    vgxm_set_polygon_mode(pipe->polygon_mode);
    vgxm_set_line_width(pipe->line_width);
}

void vgxm_set_viewport(float x, float y, float w, float h, float zmin, float zmax) {
    if (!g_vgxm.in_pass) return;
    if (g_vgxm.shadow.vp_valid &&
        g_vgxm.shadow.vp_x == x && g_vgxm.shadow.vp_y == y &&
        g_vgxm.shadow.vp_w == w && g_vgxm.shadow.vp_h == h &&
        g_vgxm.shadow.vp_zmin == zmin && g_vgxm.shadow.vp_zmax == zmax) {
        g_vgxm.stats.redundant_skips++;
        return;
    }
    g_vgxm.shadow.vp_valid = true;
    g_vgxm.shadow.vp_x = x; g_vgxm.shadow.vp_y = y;
    g_vgxm.shadow.vp_w = w; g_vgxm.shadow.vp_h = h;
    g_vgxm.shadow.vp_zmin = zmin; g_vgxm.shadow.vp_zmax = zmax;

    const float x_scale = w * 0.5f;
    const float x_off   = x + w * 0.5f;
    const float y_scale = -h * 0.5f;
    const float y_off   = y + h * 0.5f;
    const float z_scale = zmax - zmin;
    const float z_off   = zmin;
    sceGxmSetViewport(g_vgxm.ctx, x_off, x_scale, y_off, y_scale, z_off, z_scale);
}

void vgxm_set_scissor(uint32_t x, uint32_t y, uint32_t w, uint32_t h) {
    if (!g_vgxm.in_pass || w == 0u || h == 0u) return;
    if (g_vgxm.shadow.sc_valid &&
        g_vgxm.shadow.sc_x == x && g_vgxm.shadow.sc_y == y &&
        g_vgxm.shadow.sc_w == w && g_vgxm.shadow.sc_h == h) {
        g_vgxm.stats.redundant_skips++;
        return;
    }
    g_vgxm.shadow.sc_valid = true;
    g_vgxm.shadow.sc_x = x; g_vgxm.shadow.sc_y = y;
    g_vgxm.shadow.sc_w = w; g_vgxm.shadow.sc_h = h;

    uint32_t x_max = x + w - 1u;
    uint32_t y_max = y + h - 1u;
    if (x_max >= g_vgxm.pass_w) x_max = g_vgxm.pass_w - 1u;
    if (y_max >= g_vgxm.pass_h) y_max = g_vgxm.pass_h - 1u;
    if (x > x_max) x = x_max;
    if (y > y_max) y = y_max;
    sceGxmSetRegionClip(g_vgxm.ctx, SCE_GXM_REGION_CLIP_OUTSIDE, x, y, x_max, y_max);
}

void vgxm_bind_vertex_stream(uint32_t stream_index, const void *ptr) {
    if (!g_vgxm.in_pass || stream_index >= VGXM_MAX_STREAMS || !ptr) return;
    if (g_vgxm.shadow.streams[stream_index] == ptr) {
        g_vgxm.stats.redundant_skips++;
        return;
    }
    g_vgxm.shadow.streams[stream_index] = ptr;
    sceGxmSetVertexStream(g_vgxm.ctx, stream_index, ptr);
}

void vgxm_bind_texture(uint32_t unit, const VgxmTexture *tex) {
    if (!g_vgxm.in_pass || unit >= VGXM_MAX_TEX_UNITS || !tex) return;
    if (g_vgxm.shadow.frag_tex[unit] == tex) {
        g_vgxm.stats.redundant_skips++;
        return;
    }
    g_vgxm.shadow.frag_tex[unit] = tex;
    sceGxmSetFragmentTexture(g_vgxm.ctx, unit, &tex->gxm_tex);
}

void vgxm_bind_vertex_texture(uint32_t unit, const VgxmTexture *tex) {
    if (!g_vgxm.in_pass || unit >= VGXM_MAX_TEX_UNITS || !tex) return;
    if (g_vgxm.shadow.vert_tex[unit] == tex) {
        g_vgxm.stats.redundant_skips++;
        return;
    }
    g_vgxm.shadow.vert_tex[unit] = tex;
    sceGxmSetVertexTexture(g_vgxm.ctx, unit, &tex->gxm_tex);
}

void vgxm_bind_vertex_ubo(uint32_t buffer_index, const void *gpu_ptr) {
    if (!g_vgxm.in_pass || buffer_index >= VGXM_MAX_UBO_SLOTS || !gpu_ptr) return;
    if (g_vgxm.shadow.vert_ubo[buffer_index] == gpu_ptr) {
        g_vgxm.stats.redundant_skips++;
        return;
    }
    g_vgxm.shadow.vert_ubo[buffer_index] = gpu_ptr;
    sceGxmSetVertexUniformBuffer(g_vgxm.ctx, buffer_index, gpu_ptr);
}

void vgxm_bind_fragment_ubo(uint32_t buffer_index, const void *gpu_ptr) {
    if (!g_vgxm.in_pass || buffer_index >= VGXM_MAX_UBO_SLOTS || !gpu_ptr) return;
    if (g_vgxm.shadow.frag_ubo[buffer_index] == gpu_ptr) {
        g_vgxm.stats.redundant_skips++;
        return;
    }
    g_vgxm.shadow.frag_ubo[buffer_index] = gpu_ptr;
    sceGxmSetFragmentUniformBuffer(g_vgxm.ctx, buffer_index, gpu_ptr);
}

void *vgxm_reserve_vertex_uniforms(void) {
    if (!g_vgxm.in_pass || !g_vgxm.bound_pipe) return NULL;
    void *buf = NULL;
    if (sceGxmReserveVertexDefaultUniformBuffer(g_vgxm.ctx, &buf) < 0) return NULL;
    return buf;
}

void *vgxm_reserve_fragment_uniforms(void) {
    if (!g_vgxm.in_pass || !g_vgxm.bound_pipe) return NULL;
    void *buf = NULL;
    if (sceGxmReserveFragmentDefaultUniformBuffer(g_vgxm.ctx, &buf) < 0) return NULL;
    return buf;
}

void vgxm_uniform_set_floats(void *uniform_buf, const SceGxmProgramParameter *param,
                             const float *values, uint32_t float_count) {
    if (!uniform_buf || !param || !values || float_count == 0u) return;
    sceGxmSetUniformDataF(uniform_buf, param, 0u, float_count, values);
}

void vgxm_uniform_write_fast(void *uniform_buf, VgxmUniform u,
                             const float *values, uint32_t float_count) {
    if (!uniform_buf || !u.param || !values || float_count == 0u) return;
    if (u.is_f32) {
        uint32_t n = (u.float_count > 0u && float_count > u.float_count) ? u.float_count : float_count;
        memcpy((float *)uniform_buf + u.resource_index, values, (size_t)n * sizeof(float));
    } else {
        sceGxmSetUniformDataF(uniform_buf, u.param, 0u, float_count, values);
    }
}

static void validate_index_type(VgxmIndexType index_type, const char *where) {
#ifdef VITAGXM_ENABLE_VALIDATION
    if (!g_vgxm.bound_pipe || g_vgxm.bound_pipe->stream_count == 0u) return;
    SceGxmIndexSource src = g_vgxm.bound_pipe->stream_index_source[0];
    if (index_type == VGXM_INDEX_U32 && src == SCE_GXM_INDEX_SOURCE_INDEX_16BIT) {
        vgxm_report_error(VGXM_ERR_VALIDATION, where,
                          "VGXM_INDEX_U32 draw on pipeline patched for SCE_GXM_INDEX_SOURCE_INDEX_16BIT");
    } else if (index_type == VGXM_INDEX_U16 && src == SCE_GXM_INDEX_SOURCE_INDEX_32BIT) {
        vgxm_report_error(VGXM_ERR_VALIDATION, where,
                          "VGXM_INDEX_U16 draw on pipeline patched for SCE_GXM_INDEX_SOURCE_INDEX_32BIT");
    }
#else
    (void)index_type;
    (void)where;
#endif
}

void vgxm_draw_indexed(VgxmPrimitive prim, VgxmIndexType index_type,
                       const void *indices, uint32_t index_count) {
    if (!g_vgxm.in_pass || !g_vgxm.bound_pipe || !indices || index_count == 0u) {
        if (!g_vgxm.in_pass) vgxm_report_error(VGXM_ERR_VALIDATION, "vgxm_draw_indexed", "called outside active pass");
        return;
    }
    validate_index_type(index_type, "vgxm_draw_indexed");
    SceGxmIndexFormat fmt = (index_type == VGXM_INDEX_U32) ? SCE_GXM_INDEX_FORMAT_U32
                                                           : SCE_GXM_INDEX_FORMAT_U16;
    sceGxmDraw(g_vgxm.ctx, to_gxm_prim(prim), fmt, indices, index_count);
    g_vgxm.stats.draws++;
    g_vgxm.stats.vertices += index_count;
}

void vgxm_draw_instanced(VgxmPrimitive prim, VgxmIndexType index_type,
                         const void *indices, uint32_t index_count, uint32_t instance_count) {
    if (!g_vgxm.in_pass || !g_vgxm.bound_pipe || !indices || index_count == 0u || instance_count == 0u) {
        if (!g_vgxm.in_pass) vgxm_report_error(VGXM_ERR_VALIDATION, "vgxm_draw_instanced", "called outside active pass");
        return;
    }
    validate_index_type(index_type, "vgxm_draw_instanced");
    SceGxmIndexFormat fmt = (index_type == VGXM_INDEX_U32) ? SCE_GXM_INDEX_FORMAT_U32
                                                           : SCE_GXM_INDEX_FORMAT_U16;
    uint32_t total = index_count * instance_count;
    sceGxmDrawInstanced(g_vgxm.ctx, to_gxm_prim(prim), fmt, indices, total, index_count);
    g_vgxm.stats.draws++;
    g_vgxm.stats.vertices += total;
}

void vgxm_draw(VgxmPrimitive prim, uint32_t first_vertex, uint32_t vertex_count) {
    if (!g_vgxm.in_pass || !g_vgxm.bound_pipe || vertex_count == 0u) return;

    if (first_vertex + vertex_count <= VGXM_SEQ_INDEX_COUNT) {
        const uint16_t *idx = (const uint16_t *)g_vgxm.seq_indices.ptr + first_vertex;
        sceGxmDraw(g_vgxm.ctx, to_gxm_prim(prim), SCE_GXM_INDEX_FORMAT_U16, idx, vertex_count);
        g_vgxm.stats.draws++;
        g_vgxm.stats.vertices += vertex_count;
        return;
    }

    /* Support >65535 non-indexed draws cleanly by offsetting bound vertex stream bases */
    const VgxmPipeline *pipe = g_vgxm.bound_pipe;
    const void *orig_streams[VGXM_MAX_STREAMS];
    memcpy(orig_streams, g_vgxm.shadow.streams, sizeof(orig_streams));

    uint32_t step = (prim == VGXM_PRIM_TRIANGLES) ? 65535u :
                    (prim == VGXM_PRIM_LINES)     ? 65534u : 65536u;
    uint32_t remaining = vertex_count;
    uint32_t cur_first = first_vertex;

    while (remaining > 0u) {
        uint32_t chunk = (remaining > step) ? step : remaining;
        for (uint32_t s = 0; s < pipe->stream_count; ++s) {
            if (orig_streams[s]) {
                const uint8_t *shifted = (const uint8_t *)orig_streams[s] +
                                         (size_t)cur_first * pipe->stream_strides[s];
                sceGxmSetVertexStream(g_vgxm.ctx, s, shifted);
            }
        }
        sceGxmDraw(g_vgxm.ctx, to_gxm_prim(prim), SCE_GXM_INDEX_FORMAT_U16, g_vgxm.seq_indices.ptr, chunk);
        g_vgxm.stats.draws++;
        g_vgxm.stats.vertices += chunk;
        cur_first += chunk;
        remaining -= chunk;
    }

    /* Restore original stream pointers */
    for (uint32_t s = 0; s < pipe->stream_count; ++s) {
        if (orig_streams[s]) {
            sceGxmSetVertexStream(g_vgxm.ctx, s, orig_streams[s]);
        }
    }
}

/* =========================================================================
 * Built-in Pure-MIT Fullscreen Clear Pipelines
 * ========================================================================= */

VgxmResult vgxm_set_clear_shaders(const VgxmShader *vert, const VgxmShader *frag) {
    if (!g_vgxm.initialized || !vert || !frag) return VGXM_ERR_INVALID_ARG;

    if (g_vgxm.clear_pipe_color) { vgxm_pipeline_destroy(g_vgxm.clear_pipe_color); g_vgxm.clear_pipe_color = NULL; }
    if (g_vgxm.clear_pipe_depth) { vgxm_pipeline_destroy(g_vgxm.clear_pipe_depth); g_vgxm.clear_pipe_depth = NULL; }
    if (g_vgxm.clear_pipe_both)  { vgxm_pipeline_destroy(g_vgxm.clear_pipe_both);  g_vgxm.clear_pipe_both  = NULL; }

    VgxmPipelineDesc pd;
    vgxm_pipeline_desc_defaults(&pd);
    pd.vertex_shader = vert;
    pd.fragment_shader = frag;
    pd.attrib_count = 1u;
    pd.attribs[0].semantic = "a_pos";
    pd.attribs[0].stream_index = 0u;
    pd.attribs[0].offset = 0u;
    pd.attribs[0].format = SCE_GXM_ATTRIBUTE_FORMAT_F32;
    pd.attribs[0].component_count = 2u;
    pd.stream_count = 1u;
    pd.streams[0].stride = 2u * sizeof(float);
    pd.streams[0].index_source = SCE_GXM_INDEX_SOURCE_INDEX_16BIT;
    pd.depth_func = VGXM_DEPTH_ALWAYS;
    pd.cull = VGXM_CULL_NONE;
    pd.msaa = g_vgxm.desc.msaa;

    pd.color_write_disable = false;
    pd.depth_test = false;
    pd.depth_write = false;
    g_vgxm.clear_pipe_color = vgxm_pipeline_create(&pd);

    pd.color_write_disable = true;
    pd.depth_test = true;
    pd.depth_write = true;
    g_vgxm.clear_pipe_depth = vgxm_pipeline_create(&pd);

    pd.color_write_disable = false;
    pd.depth_test = true;
    pd.depth_write = true;
    g_vgxm.clear_pipe_both = vgxm_pipeline_create(&pd);

    g_vgxm.clear_u_depth = vgxm_shader_uniform(vert, "u_depth");
    g_vgxm.clear_u_color = vgxm_shader_uniform(frag, "u_color");

    return (g_vgxm.clear_pipe_color && g_vgxm.clear_pipe_depth && g_vgxm.clear_pipe_both)
               ? VGXM_OK : VGXM_ERR_SHADER;
}

VgxmResult vgxm_clear_init_builtin(void) {
    g_vgxm.clear_vs_owned = vgxm_shader_from_gxp(kVgxmClearVertGxp, sizeof(kVgxmClearVertGxp), VGXM_STAGE_VERTEX);
    g_vgxm.clear_fs_owned = vgxm_shader_from_gxp(kVgxmClearFragGxp, sizeof(kVgxmClearFragGxp), VGXM_STAGE_FRAGMENT);
    if (!g_vgxm.clear_vs_owned || !g_vgxm.clear_fs_owned) return VGXM_ERR_SHADER;
    return vgxm_set_clear_shaders(g_vgxm.clear_vs_owned, g_vgxm.clear_fs_owned);
}

void vgxm_clear_shutdown(void) {
    if (g_vgxm.clear_pipe_color) { vgxm_pipeline_destroy(g_vgxm.clear_pipe_color); g_vgxm.clear_pipe_color = NULL; }
    if (g_vgxm.clear_pipe_depth) { vgxm_pipeline_destroy(g_vgxm.clear_pipe_depth); g_vgxm.clear_pipe_depth = NULL; }
    if (g_vgxm.clear_pipe_both)  { vgxm_pipeline_destroy(g_vgxm.clear_pipe_both);  g_vgxm.clear_pipe_both  = NULL; }
    if (g_vgxm.clear_vs_owned)   { vgxm_shader_destroy(g_vgxm.clear_vs_owned);     g_vgxm.clear_vs_owned   = NULL; }
    if (g_vgxm.clear_fs_owned)   { vgxm_shader_destroy(g_vgxm.clear_fs_owned);     g_vgxm.clear_fs_owned   = NULL; }
    memset(&g_vgxm.clear_u_depth, 0, sizeof(g_vgxm.clear_u_depth));
    memset(&g_vgxm.clear_u_color, 0, sizeof(g_vgxm.clear_u_color));
}

void vgxm_clear_draw(const VgxmClear *clear) {
    if (!clear || !g_vgxm.clear_quad_vbo.ptr || !g_vgxm.clear_quad_ibo.ptr) return;

    const VgxmPipeline *pipe = NULL;
    if (clear->clear_color && clear->clear_depth)        pipe = g_vgxm.clear_pipe_both;
    else if (clear->clear_color)                         pipe = g_vgxm.clear_pipe_color;
    else if (clear->clear_depth || clear->clear_stencil) pipe = g_vgxm.clear_pipe_depth;
    if (!pipe) return;

    const VgxmPipeline *prev_pipe = g_vgxm.bound_pipe;
    vgxm_bind_pipeline(pipe);
    if (!clear->clear_depth && clear->clear_stencil) {
        vgxm_set_depth_state(false, false, VGXM_DEPTH_ALWAYS);
    }
    if (clear->clear_stencil) {
        VgxmStencilDesc st;
        memset(&st, 0, sizeof(st));
        st.enabled = true;
        st.front.func = VGXM_STENCIL_ALWAYS;
        st.front.fail_op = VGXM_STENCIL_OP_REPLACE;
        st.front.depth_fail_op = VGXM_STENCIL_OP_REPLACE;
        st.front.depth_pass_op = VGXM_STENCIL_OP_REPLACE;
        st.front.compare_mask = 0xFFu;
        st.front.write_mask = 0xFFu;
        st.front.ref = clear->stencil;
        vgxm_set_stencil_state(&st);
    }

    vgxm_bind_vertex_stream(0u, g_vgxm.clear_quad_vbo.ptr);

    float depth_val = clear->clear_depth ? clear->depth : 1.0f;
    void *vu = vgxm_reserve_vertex_uniforms();
    vgxm_uniform_write_fast(vu, g_vgxm.clear_u_depth, &depth_val, 1u);

    float rgba[4] = { clear->r, clear->g, clear->b, clear->a };
    void *fu = vgxm_reserve_fragment_uniforms();
    vgxm_uniform_write_fast(fu, g_vgxm.clear_u_color, rgba, 4u);

    vgxm_draw_indexed(VGXM_PRIM_TRIANGLES, VGXM_INDEX_U16, g_vgxm.clear_quad_ibo.ptr, 6u);

    if (prev_pipe) {
        vgxm_bind_pipeline(prev_pipe);
    } else if (clear->clear_stencil) {
        vgxm_set_stencil_state(NULL);
    }
}
