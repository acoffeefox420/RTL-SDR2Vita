/* SPDX-License-Identifier: MIT */
#include "vgxm_internal.h"

SceGxmTextureAddrMode vgxm_to_gxm_wrap(VgxmWrap w) {
    switch (w) {
    case VGXM_WRAP_REPEAT: return SCE_GXM_TEXTURE_ADDR_REPEAT;
    case VGXM_WRAP_MIRROR: return SCE_GXM_TEXTURE_ADDR_MIRROR;
    case VGXM_WRAP_CLAMP:
    default:               return SCE_GXM_TEXTURE_ADDR_CLAMP;
    }
}

SceGxmTextureFilter vgxm_to_gxm_filter(VgxmFilter f) {
    return (f == VGXM_FILTER_NEAREST) ? SCE_GXM_TEXTURE_FILTER_POINT
                                      : SCE_GXM_TEXTURE_FILTER_LINEAR;
}

static SceGxmTextureFormat to_gxm_tex_fmt(VgxmTextureFormat fmt) {
    switch (fmt) {
    case VGXM_TEX_RGBA8:          return SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR;
    case VGXM_TEX_RGB565:         return SCE_GXM_TEXTURE_FORMAT_U5U6U5_RGB;
    case VGXM_TEX_RGBA4444:       return SCE_GXM_TEXTURE_FORMAT_U4U4U4U4_ABGR;
    case VGXM_TEX_RGBA5551:       return SCE_GXM_TEXTURE_FORMAT_U1U5U5U5_ABGR;
    case VGXM_TEX_U8:             return SCE_GXM_TEXTURE_FORMAT_U8_R;
    case VGXM_TEX_L8A8:           return SCE_GXM_TEXTURE_FORMAT_L8A8;
    case VGXM_TEX_DXT1:           return SCE_GXM_TEXTURE_FORMAT_UBC1_ABGR;
    case VGXM_TEX_DXT3:           return SCE_GXM_TEXTURE_FORMAT_UBC2_ABGR;
    case VGXM_TEX_DXT5:           return SCE_GXM_TEXTURE_FORMAT_UBC3_ABGR;
    case VGXM_TEX_PVRT2:          return SCE_GXM_TEXTURE_FORMAT_PVRT2BPP_ABGR;
    case VGXM_TEX_PVRT4:          return SCE_GXM_TEXTURE_FORMAT_PVRT4BPP_ABGR;
    case VGXM_TEX_P8_RGBA:        return SCE_GXM_TEXTURE_FORMAT_P8_ABGR;
    case VGXM_TEX_RGBA16F:        return SCE_GXM_TEXTURE_FORMAT_F16F16F16F16_ABGR;
    case VGXM_TEX_R16F:           return SCE_GXM_TEXTURE_FORMAT_F16_R;
    /*
     * Hardware-verified SceGxm YUV420 channel/plane ordering on SGX543:
     *   - 2-plane packed chroma (16-bit little-endian [V:hi, U:lo]):
     *       YVU420P2 = standard NV12 (Y plane + interleaved [U, V] bytes, e.g. SceAvPlayer)
     *       YUV420P2 = NV21 (Y plane + interleaved [V, U] bytes)
     *   - 3-plane planar chroma (separate U and V planes in memory order):
     *       YUV420P3 = standard I420 (Y, then U, then V, e.g. ffmpeg)
     */
    case VGXM_TEX_YUV420P2_BT601: return SCE_GXM_TEXTURE_FORMAT_YVU420P2_CSC0;
    case VGXM_TEX_YUV420P2_BT709: return SCE_GXM_TEXTURE_FORMAT_YVU420P2_CSC1;
    case VGXM_TEX_YVU420P2_BT601: return SCE_GXM_TEXTURE_FORMAT_YUV420P2_CSC0;
    case VGXM_TEX_YUV420P3_BT601: return SCE_GXM_TEXTURE_FORMAT_YUV420P3_CSC0;
    case VGXM_TEX_YUV420P3_BT709: return SCE_GXM_TEXTURE_FORMAT_YUV420P3_CSC1;
    default:                      return SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR;
    }
}

static bool tex_is_yuv(VgxmTextureFormat fmt) {
    return fmt == VGXM_TEX_YUV420P2_BT601 || fmt == VGXM_TEX_YUV420P2_BT709 ||
           fmt == VGXM_TEX_YVU420P2_BT601 || fmt == VGXM_TEX_YUV420P3_BT601 ||
           fmt == VGXM_TEX_YUV420P3_BT709;
}

static bool tex_is_compressed(VgxmTextureFormat fmt) {
    return fmt == VGXM_TEX_DXT1 || fmt == VGXM_TEX_DXT3 || fmt == VGXM_TEX_DXT5 ||
           fmt == VGXM_TEX_PVRT2 || fmt == VGXM_TEX_PVRT4;
}

static uint32_t tex_bpp(VgxmTextureFormat fmt) {
    switch (fmt) {
    case VGXM_TEX_RGBA16F:  return 8u;
    case VGXM_TEX_RGBA8:    return 4u;
    case VGXM_TEX_RGB565:
    case VGXM_TEX_RGBA4444:
    case VGXM_TEX_RGBA5551:
    case VGXM_TEX_L8A8:
    case VGXM_TEX_R16F:     return 2u;
    case VGXM_TEX_U8:
    case VGXM_TEX_P8_RGBA:  return 1u;
    default:                return 0u; /* block compressed */
    }
}

static uint32_t next_pow2(uint32_t v) {
    if (v <= 1u) return 1u;
    v--;
    v |= v >> 1;
    v |= v >> 2;
    v |= v >> 4;
    v |= v >> 8;
    v |= v >> 16;
    return v + 1u;
}

static bool is_pow2(uint32_t v) {
    return v != 0u && (v & (v - 1u)) == 0u;
}

/* Spread lower 16 bits into even bit positions (0, 2, 4, ...) */
static inline uint32_t morton_spread(uint32_t v) {
    v &= 0x0000FFFFu;
    v = (v | (v << 8)) & 0x00FF00FFu;
    v = (v | (v << 4)) & 0x0F0F0F0Fu;
    v = (v | (v << 2)) & 0x33333333u;
    v = (v | (v << 1)) & 0x55555555u;
    return v;
}

/*
 * PowerVR SGX543 twiddled/Morton texture layout:
 * Y occupies even bits, X occupies odd bits up to min(pw, ph);
 * higher bits of the larger dimension concatenate linearly above.
 */
static void swizzle_level_to_sgx(uint8_t *dst, const uint8_t *src,
                                 uint32_t w, uint32_t h, uint32_t pw, uint32_t ph, uint32_t bpp) {
    uint32_t min_dim = (pw < ph) ? pw : ph;
    uint32_t min_bits = 0u;
    for (uint32_t t = min_dim; t > 1u; t >>= 1) min_bits++;
    const uint32_t low_mask = min_dim - 1u;
    const uint32_t high_shift = min_bits * 2u;

    for (uint32_t y = 0; y < h; ++y) {
        const uint32_t sy_low = morton_spread(y & low_mask);
        const uint32_t sy_hi  = (pw < ph) ? ((y >> min_bits) << high_shift) : 0u;
        const uint8_t *src_row = src + (size_t)y * w * bpp;

        if (bpp == 4u) {
            const uint32_t *s32 = (const uint32_t *)src_row;
            uint32_t *d32 = (uint32_t *)dst;
            for (uint32_t x = 0; x < w; ++x) {
                uint32_t idx = sy_low | (morton_spread(x & low_mask) << 1) | sy_hi
                             | ((pw > ph) ? ((x >> min_bits) << high_shift) : 0u);
                d32[idx] = s32[x];
            }
        } else if (bpp == 2u) {
            const uint16_t *s16 = (const uint16_t *)src_row;
            uint16_t *d16 = (uint16_t *)dst;
            for (uint32_t x = 0; x < w; ++x) {
                uint32_t idx = sy_low | (morton_spread(x & low_mask) << 1) | sy_hi
                             | ((pw > ph) ? ((x >> min_bits) << high_shift) : 0u);
                d16[idx] = s16[x];
            }
        } else if (bpp == 8u) {
            const uint64_t *s64 = (const uint64_t *)src_row;
            uint64_t *d64 = (uint64_t *)dst;
            for (uint32_t x = 0; x < w; ++x) {
                uint32_t idx = sy_low | (morton_spread(x & low_mask) << 1) | sy_hi
                             | ((pw > ph) ? ((x >> min_bits) << high_shift) : 0u);
                d64[idx] = s64[x];
            }
        } else if (bpp == 16u) {
            for (uint32_t x = 0; x < w; ++x) {
                uint32_t idx = sy_low | (morton_spread(x & low_mask) << 1) | sy_hi
                             | ((pw > ph) ? ((x >> min_bits) << high_shift) : 0u);
                memcpy(dst + (size_t)idx * 16u, src_row + (size_t)x * 16u, 16u);
            }
        } else {
            for (uint32_t x = 0; x < w; ++x) {
                uint32_t idx = sy_low | (morton_spread(x & low_mask) << 1) | sy_hi
                             | ((pw > ph) ? ((x >> min_bits) << high_shift) : 0u);
                dst[idx] = src_row[x];
            }
        }
    }
}

static size_t tex_level_bytes(VgxmTextureFormat fmt, uint32_t w, uint32_t h, uint32_t stride, bool swizzled) {
    if (tex_is_yuv(fmt)) {
        return ((size_t)w * (size_t)h * 3u) / 2u;
    }
    if (fmt == VGXM_TEX_DXT1) {
        uint32_t pw = swizzled ? next_pow2(w) : w;
        uint32_t ph = swizzled ? next_pow2(h) : h;
        size_t bw = (pw + 3u) / 4u;
        size_t bh = (ph + 3u) / 4u;
        return bw * bh * 8u;
    }
    if (fmt == VGXM_TEX_DXT3 || fmt == VGXM_TEX_DXT5) {
        uint32_t pw = swizzled ? next_pow2(w) : w;
        uint32_t ph = swizzled ? next_pow2(h) : h;
        size_t bw = (pw + 3u) / 4u;
        size_t bh = (ph + 3u) / 4u;
        return bw * bh * 16u;
    }
    if (fmt == VGXM_TEX_PVRT2) {
        uint32_t pw = next_pow2(w < 16u ? 16u : w);
        uint32_t ph = next_pow2(h < 8u ? 8u : h);
        return ((size_t)pw * ph) / 4u;
    }
    if (fmt == VGXM_TEX_PVRT4) {
        uint32_t pw = next_pow2(w < 8u ? 8u : w);
        uint32_t ph = next_pow2(h < 8u ? 8u : h);
        return ((size_t)pw * ph) / 2u;
    }
    if (swizzled) {
        return (size_t)next_pow2(w) * next_pow2(h) * tex_bpp(fmt);
    }
    return (size_t)stride * h * tex_bpp(fmt);
}

static size_t tex_total_bytes(VgxmTextureFormat fmt, uint32_t w, uint32_t h,
                              uint32_t stride0, uint32_t mips, bool swizzled) {
    size_t total = 0u;
    uint32_t lw = w, lh = h;
    for (uint32_t m = 0; m < mips; ++m) {
        uint32_t ls = (m == 0u && !swizzled) ? stride0 : lw;
        total += vgxm_align_up(tex_level_bytes(fmt, lw, lh, ls, swizzled), 16u);
        lw = (lw > 1u) ? (lw >> 1) : 1u;
        lh = (lh > 1u) ? (lh >> 1) : 1u;
    }
    return total;
}

VgxmTexture *vgxm_texture_create(const VgxmTextureDesc *desc) {
    if (!g_vgxm.initialized || !desc || desc->width == 0u || desc->height == 0u ||
        desc->width > 4096u || desc->height > 4096u) {
        vgxm_report_error(VGXM_ERR_INVALID_ARG, "vgxm_texture_create", "invalid texture dimensions (1..4096)");
        return NULL;
    }

    VgxmTexture *tex = (VgxmTexture *)calloc(1, sizeof(VgxmTexture));
    if (!tex) return NULL;

    const bool is_yuv = tex_is_yuv(desc->format);
    const bool is_bc = tex_is_compressed(desc->format);
    const bool is_pvrt = (desc->format == VGXM_TEX_PVRT2 || desc->format == VGXM_TEX_PVRT4);
    if (is_yuv && ((desc->width & 1u) != 0u || (desc->height & 1u) != 0u)) {
        vgxm_report_error(VGXM_ERR_INVALID_ARG, "vgxm_texture_create", "YUV420 textures require even width and height");
        free(tex);
        return NULL;
    }
    const bool swizzled = is_yuv ? false : (desc->swizzled || is_bc);
    const uint32_t mips = (is_yuv || desc->mip_levels <= 1u) ? 1u : desc->mip_levels;
    const uint32_t stride = is_yuv ? desc->width
                          : (swizzled ? next_pow2(desc->width) : (uint32_t)vgxm_align_up(desc->width, 8u));

    tex->width = desc->width;
    tex->height = desc->height;
    tex->stride = stride;
    tex->mip_levels = mips;
    tex->format = desc->format;
    tex->swizzled = swizzled;
    /* PVRTC is inherently twiddled by spec; DXT1/3/5 linear blocks are auto-swizzled unless pre_swizzled=true */
    tex->pre_swizzled = desc->pre_swizzled || is_pvrt;
    tex->min_filter = desc->min_filter;
    tex->mag_filter = desc->mag_filter;
    tex->wrap_u = desc->wrap_u;
    tex->wrap_v = desc->wrap_v;

    size_t bytes = tex_total_bytes(desc->format, desc->width, desc->height, stride, mips, swizzled);
    if (desc->initial_bytes > bytes) bytes = desc->initial_bytes;

    if (vgxm_pool_alloc(desc->domain, bytes, 64u, &tex->alloc) != VGXM_OK) {
        free(tex);
        return NULL;
    }
    memset(tex->alloc.ptr, 0, bytes);

    if (desc->format == VGXM_TEX_P8_RGBA) {
        if (vgxm_pool_alloc(desc->domain, 256u * sizeof(uint32_t), 64u, &tex->palette_alloc) != VGXM_OK) {
            vgxm_pool_free(&tex->alloc);
            free(tex);
            return NULL;
        }
        if (desc->palette_rgba) {
            memcpy(tex->palette_alloc.ptr, desc->palette_rgba, 256u * sizeof(uint32_t));
        } else {
            memset(tex->palette_alloc.ptr, 0xFF, 256u * sizeof(uint32_t));
        }
    }

    SceGxmTextureFormat gxm_fmt = to_gxm_tex_fmt(desc->format);
    uint32_t gxm_mips = (mips > 1u) ? mips : 0u;
    int rc;
    if (swizzled) {
        if (is_pow2(desc->width) && is_pow2(desc->height)) {
            rc = sceGxmTextureInitSwizzled(&tex->gxm_tex, tex->alloc.ptr, gxm_fmt,
                                           desc->width, desc->height, gxm_mips);
        } else {
            rc = sceGxmTextureInitSwizzledArbitrary(&tex->gxm_tex, tex->alloc.ptr, gxm_fmt,
                                                    desc->width, desc->height, gxm_mips);
        }
    } else if (stride != desc->width && gxm_mips == 0u) {
        rc = sceGxmTextureInitLinearStrided(&tex->gxm_tex, tex->alloc.ptr, gxm_fmt,
                                            desc->width, desc->height, stride * tex_bpp(desc->format));
    } else {
        rc = sceGxmTextureInitLinear(&tex->gxm_tex, tex->alloc.ptr, gxm_fmt,
                                     desc->width, desc->height, gxm_mips);
    }

    if (rc < 0) {
        vgxm_report_error(VGXM_ERR_GXM, "vgxm_texture_create", "sceGxmTextureInit* failed");
        vgxm_pool_free(&tex->palette_alloc);
        vgxm_pool_free(&tex->alloc);
        free(tex);
        return NULL;
    }

    if (desc->format == VGXM_TEX_P8_RGBA) {
        sceGxmTextureSetPalette(&tex->gxm_tex, tex->palette_alloc.ptr);
    }

    vgxm_texture_set_sampler(tex, desc->min_filter, desc->mag_filter, desc->wrap_u, desc->wrap_v);
    if (mips > 1u) {
        tex->mip_filter = VGXM_MIP_FILTER_LINEAR;
        sceGxmTextureSetMipFilter(&tex->gxm_tex, SCE_GXM_TEXTURE_MIP_FILTER_ENABLED);
    } else {
        tex->mip_filter = VGXM_MIP_FILTER_NONE;
    }

    if (desc->initial_data) {
        vgxm_texture_update(tex, 0u, desc->initial_data, desc->initial_bytes);
    }
    return tex;
}

VgxmResult vgxm_texture_update(VgxmTexture *tex, uint32_t mip, const void *pixels, size_t bytes) {
    if (!tex || !pixels || tex->borrowed || mip >= tex->mip_levels) {
        vgxm_report_error(VGXM_ERR_INVALID_ARG, "vgxm_texture_update", "invalid texture, null pixels, or mip out of range");
        return VGXM_ERR_INVALID_ARG;
    }

    size_t offset = 0u;
    uint32_t lw = tex->width, lh = tex->height;
    for (uint32_t m = 0; m < mip; ++m) {
        uint32_t ls = (m == 0u && !tex->swizzled) ? tex->stride : lw;
        offset += vgxm_align_up(tex_level_bytes(tex->format, lw, lh, ls, tex->swizzled), 16u);
        lw = (lw > 1u) ? (lw >> 1) : 1u;
        lh = (lh > 1u) ? (lh >> 1) : 1u;
    }

    uint32_t bpp = tex_bpp(tex->format);
    if (tex->swizzled && !tex->pre_swizzled) {
        if (bpp > 0u) {
            uint32_t pw = next_pow2(lw);
            uint32_t ph = next_pow2(lh);
            size_t dst_sz = (size_t)pw * ph * bpp;
            if (offset + dst_sz > tex->alloc.size) return VGXM_ERR_INVALID_ARG;
            swizzle_level_to_sgx((uint8_t *)tex->alloc.ptr + offset, (const uint8_t *)pixels,
                                 lw, lh, pw, ph, bpp);
            return VGXM_OK;
        }
        if (tex->format == VGXM_TEX_DXT1 || tex->format == VGXM_TEX_DXT3 || tex->format == VGXM_TEX_DXT5) {
            uint32_t blk_bytes = (tex->format == VGXM_TEX_DXT1) ? 8u : 16u;
            uint32_t bw  = (lw + 3u) / 4u;
            uint32_t bh  = (lh + 3u) / 4u;
            uint32_t pbw = (next_pow2(lw) + 3u) / 4u;
            uint32_t pbh = (next_pow2(lh) + 3u) / 4u;
            size_t dst_sz = (size_t)pbw * pbh * blk_bytes;
            if (offset + dst_sz > tex->alloc.size) return VGXM_ERR_INVALID_ARG;
            swizzle_level_to_sgx((uint8_t *)tex->alloc.ptr + offset, (const uint8_t *)pixels,
                                 bw, bh, pbw, pbh, blk_bytes);
            return VGXM_OK;
        }
    }

    if (!tex->swizzled && mip == 0u && tex->stride != lw && bpp > 0u) {
        size_t row_src = (size_t)lw * bpp;
        size_t row_dst = (size_t)tex->stride * bpp;
        const uint8_t *src = (const uint8_t *)pixels;
        uint8_t *dst = (uint8_t *)tex->alloc.ptr + offset;
        for (uint32_t y = 0; y < lh; ++y) {
            memcpy(dst + y * row_dst, src + y * row_src, row_src);
        }
        return VGXM_OK;
    }

    size_t level_sz = tex_level_bytes(tex->format, lw, lh, lw, tex->swizzled);
    size_t copy_sz = (bytes > 0u && bytes < level_sz) ? bytes : level_sz;
    if (offset + copy_sz > tex->alloc.size) return VGXM_ERR_INVALID_ARG;
    vgxm_fast_memcpy((uint8_t *)tex->alloc.ptr + offset, pixels, copy_sz);
    return VGXM_OK;
}

VgxmResult vgxm_texture_update_rect(VgxmTexture *tex, uint32_t x, uint32_t y,
                                    uint32_t w, uint32_t h,
                                    const void *pixels, uint32_t src_row_pitch_bytes) {
    if (!tex || !pixels || tex->borrowed || w == 0u || h == 0u) return VGXM_ERR_INVALID_ARG;
    if (x + w > tex->width || y + h > tex->height) {
        vgxm_report_error(VGXM_ERR_VALIDATION, "vgxm_texture_update_rect", "sub-rect exceeds texture bounds");
        return VGXM_ERR_INVALID_ARG;
    }

    uint32_t bpp = tex_bpp(tex->format);
    if (bpp == 0u) return VGXM_ERR_UNSUPPORTED;

    uint32_t src_pitch = src_row_pitch_bytes ? src_row_pitch_bytes : (w * bpp);
    const uint8_t *src = (const uint8_t *)pixels;

    if (tex->swizzled) {
        uint32_t pw = next_pow2(tex->width);
        uint32_t ph = next_pow2(tex->height);
        uint32_t min_dim = (pw < ph) ? pw : ph;
        uint32_t min_bits = 0u;
        for (uint32_t t = min_dim; t > 1u; t >>= 1) min_bits++;
        const uint32_t low_mask = min_dim - 1u;
        const uint32_t high_shift = min_bits * 2u;
        uint8_t *dst = (uint8_t *)tex->alloc.ptr;

        for (uint32_t row = 0; row < h; ++row) {
            uint32_t dy = y + row;
            uint32_t sy_low = morton_spread(dy & low_mask);
            uint32_t sy_hi  = (pw < ph) ? ((dy >> min_bits) << high_shift) : 0u;
            const uint8_t *srow = src + (size_t)row * src_pitch;
            for (uint32_t col = 0; col < w; ++col) {
                uint32_t dx = x + col;
                uint32_t idx = sy_low | (morton_spread(dx & low_mask) << 1) | sy_hi
                             | ((pw > ph) ? ((dx >> min_bits) << high_shift) : 0u);
                memcpy(dst + (size_t)idx * bpp, srow + (size_t)col * bpp, bpp);
            }
        }
        return VGXM_OK;
    }

    size_t dst_pitch = (size_t)tex->stride * bpp;
    size_t copy_row  = (size_t)w * bpp;
    uint8_t *dst = (uint8_t *)tex->alloc.ptr + (size_t)y * dst_pitch + (size_t)x * bpp;
    for (uint32_t row = 0; row < h; ++row) {
        memcpy(dst + (size_t)row * dst_pitch, src + (size_t)row * src_pitch, copy_row);
    }
    return VGXM_OK;
}

VgxmResult vgxm_texture_set_palette(VgxmTexture *tex, const uint32_t *palette_rgba) {
    if (!tex || !palette_rgba || tex->format != VGXM_TEX_P8_RGBA || !tex->palette_alloc.ptr) {
        return VGXM_ERR_INVALID_ARG;
    }
    memcpy(tex->palette_alloc.ptr, palette_rgba, 256u * sizeof(uint32_t));
    return VGXM_OK;
}

VgxmResult vgxm_texture_generate_mipmaps(VgxmTexture *tex, const void *base_rgba8) {
    if (!tex || !base_rgba8 || tex->borrowed || tex->format != VGXM_TEX_RGBA8) {
        return VGXM_ERR_INVALID_ARG;
    }

    VgxmResult res = vgxm_texture_update(tex, 0u, base_rgba8, 0u);
    if (res != VGXM_OK || tex->mip_levels <= 1u) return res;

    uint32_t pw = tex->width, ph = tex->height;
    size_t prev_bytes = (size_t)pw * ph * 4u;
    uint8_t *prev = (uint8_t *)malloc(prev_bytes);
    if (!prev) return VGXM_ERR_OUT_OF_MEMORY;
    memcpy(prev, base_rgba8, prev_bytes);

    for (uint32_t m = 1u; m < tex->mip_levels; ++m) {
        uint32_t nw = (pw > 1u) ? (pw >> 1) : 1u;
        uint32_t nh = (ph > 1u) ? (ph >> 1) : 1u;
        uint8_t *next = (uint8_t *)malloc((size_t)nw * nh * 4u);
        if (!next) {
            free(prev);
            return VGXM_ERR_OUT_OF_MEMORY;
        }
        for (uint32_t y = 0; y < nh; ++y) {
            uint32_t sy0 = y * 2u;
            uint32_t sy1 = (sy0 + 1u < ph) ? (sy0 + 1u) : sy0;
            for (uint32_t x = 0; x < nw; ++x) {
                uint32_t sx0 = x * 2u;
                uint32_t sx1 = (sx0 + 1u < pw) ? (sx0 + 1u) : sx0;
                const uint8_t *p00 = prev + ((size_t)sy0 * pw + sx0) * 4u;
                const uint8_t *p10 = prev + ((size_t)sy0 * pw + sx1) * 4u;
                const uint8_t *p01 = prev + ((size_t)sy1 * pw + sx0) * 4u;
                const uint8_t *p11 = prev + ((size_t)sy1 * pw + sx1) * 4u;
                uint8_t *dst = next + ((size_t)y * nw + x) * 4u;
                for (uint32_t c = 0; c < 4u; ++c) {
                    dst[c] = (uint8_t)((p00[c] + p10[c] + p01[c] + p11[c] + 2u) >> 2);
                }
            }
        }
        res = vgxm_texture_update(tex, m, next, 0u);
        free(prev);
        prev = next;
        pw = nw;
        ph = nh;
        if (res != VGXM_OK) break;
    }

    free(prev);
    return res;
}

void vgxm_texture_set_sampler(VgxmTexture *tex, VgxmFilter min_f, VgxmFilter mag_f,
                              VgxmWrap wrap_u, VgxmWrap wrap_v) {
    if (!tex) return;
    tex->min_filter = min_f;
    tex->mag_filter = mag_f;
    tex->wrap_u = wrap_u;
    tex->wrap_v = wrap_v;
    sceGxmTextureSetMinFilter(&tex->gxm_tex, vgxm_to_gxm_filter(min_f));
    sceGxmTextureSetMagFilter(&tex->gxm_tex, vgxm_to_gxm_filter(mag_f));
    sceGxmTextureSetUAddrMode(&tex->gxm_tex, vgxm_to_gxm_wrap(wrap_u));
    sceGxmTextureSetVAddrMode(&tex->gxm_tex, vgxm_to_gxm_wrap(wrap_v));
}

void vgxm_texture_set_mip_filter(VgxmTexture *tex, VgxmMipFilter mip_filter, uint32_t lod_bias) {
    if (!tex) return;
    tex->mip_filter = mip_filter;
    sceGxmTextureSetMipFilter(&tex->gxm_tex,
                              (mip_filter == VGXM_MIP_FILTER_LINEAR)
                                  ? SCE_GXM_TEXTURE_MIP_FILTER_ENABLED
                                  : SCE_GXM_TEXTURE_MIP_FILTER_DISABLED);
    if (lod_bias > 63u) lod_bias = 63u;
    sceGxmTextureSetLodBias(&tex->gxm_tex, lod_bias);
}

uint32_t vgxm_texture_get_lod_bias(const VgxmTexture *tex) {
    if (!tex) return 31u;
    return (uint32_t)sceGxmTextureGetLodBias(&tex->gxm_tex);
}

VgxmTexture *vgxm_texture_create_cube(const VgxmCubeTextureDesc *desc) {
    if (!g_vgxm.initialized || !desc || desc->size == 0u || desc->size > 4096u || !is_pow2(desc->size)) {
        vgxm_report_error(VGXM_ERR_INVALID_ARG, "vgxm_texture_create_cube",
                          "cubemap size must be a power of two (1..4096)");
        return NULL;
    }
    if (tex_is_yuv(desc->format) || desc->format == VGXM_TEX_P8_RGBA) {
        vgxm_report_error(VGXM_ERR_UNSUPPORTED, "vgxm_texture_create_cube",
                          "YUV and paletted formats are not supported for cubemaps");
        return NULL;
    }

    VgxmTexture *tex = (VgxmTexture *)calloc(1, sizeof(VgxmTexture));
    if (!tex) return NULL;

    const bool is_pvrt = (desc->format == VGXM_TEX_PVRT2 || desc->format == VGXM_TEX_PVRT4);
    const uint32_t mips = (desc->mip_levels > 1u) ? desc->mip_levels : 1u;
    const size_t raw_face = tex_total_bytes(desc->format, desc->size, desc->size, desc->size, mips, true);
    /* SGX543 cubemap faces align to 2048 bytes (0x800) when mipmapped; keep >= 2048 alignment for mip chains */
    const size_t face_stride = (mips > 1u) ? vgxm_align_up(raw_face, 2048u) : raw_face;
    const size_t total_bytes = face_stride * 6u;

    tex->width = desc->size;
    tex->height = desc->size;
    tex->stride = desc->size;
    tex->mip_levels = mips;
    tex->format = desc->format;
    tex->swizzled = true;
    tex->pre_swizzled = desc->pre_swizzled || is_pvrt;
    tex->is_cube = true;
    tex->cube_face_stride = face_stride;
    tex->min_filter = desc->min_filter;
    tex->mag_filter = desc->mag_filter;
    tex->wrap_u = VGXM_WRAP_CLAMP;
    tex->wrap_v = VGXM_WRAP_CLAMP;

    if (vgxm_pool_alloc(desc->domain, total_bytes, 64u, &tex->alloc) != VGXM_OK) {
        free(tex);
        return NULL;
    }
    memset(tex->alloc.ptr, 0, total_bytes);

    SceGxmTextureFormat gxm_fmt = to_gxm_tex_fmt(desc->format);
    uint32_t gxm_mips = (mips > 1u) ? mips : 0u;
    if (sceGxmTextureInitCube(&tex->gxm_tex, tex->alloc.ptr, gxm_fmt,
                              desc->size, desc->size, gxm_mips) < 0) {
        vgxm_report_error(VGXM_ERR_GXM, "vgxm_texture_create_cube", "sceGxmTextureInitCube failed");
        vgxm_pool_free(&tex->alloc);
        free(tex);
        return NULL;
    }

    vgxm_texture_set_sampler(tex, desc->min_filter, desc->mag_filter, VGXM_WRAP_CLAMP, VGXM_WRAP_CLAMP);
    if (mips > 1u) {
        tex->mip_filter = VGXM_MIP_FILTER_LINEAR;
        sceGxmTextureSetMipFilter(&tex->gxm_tex, SCE_GXM_TEXTURE_MIP_FILTER_ENABLED);
    }

    for (uint32_t f = 0; f < 6u; ++f) {
        if (desc->face_data[f]) {
            vgxm_texture_update_cube_face(tex, (VgxmCubeFace)f, 0u, desc->face_data[f], 0u);
        }
    }
    return tex;
}

VgxmResult vgxm_texture_update_cube_face(VgxmTexture *tex, VgxmCubeFace face, uint32_t mip,
                                         const void *pixels, size_t bytes) {
    if (!tex || !pixels || !tex->is_cube || tex->borrowed || (uint32_t)face >= 6u || mip >= tex->mip_levels) {
        vgxm_report_error(VGXM_ERR_INVALID_ARG, "vgxm_texture_update_cube_face",
                          "invalid cubemap, face (0..5), or mip index");
        return VGXM_ERR_INVALID_ARG;
    }

    size_t offset = (size_t)face * tex->cube_face_stride;
    uint32_t lw = tex->width, lh = tex->height;
    for (uint32_t m = 0; m < mip; ++m) {
        offset += vgxm_align_up(tex_level_bytes(tex->format, lw, lh, lw, true), 16u);
        lw = (lw > 1u) ? (lw >> 1) : 1u;
        lh = (lh > 1u) ? (lh >> 1) : 1u;
    }

    uint32_t bpp = tex_bpp(tex->format);
    if (!tex->pre_swizzled) {
        if (bpp > 0u) {
            size_t dst_sz = (size_t)lw * lh * bpp;
            if (offset + dst_sz > tex->alloc.size) return VGXM_ERR_INVALID_ARG;
            swizzle_level_to_sgx((uint8_t *)tex->alloc.ptr + offset, (const uint8_t *)pixels,
                                 lw, lh, lw, lh, bpp);
            return VGXM_OK;
        }
        if (tex->format == VGXM_TEX_DXT1 || tex->format == VGXM_TEX_DXT3 || tex->format == VGXM_TEX_DXT5) {
            uint32_t blk_bytes = (tex->format == VGXM_TEX_DXT1) ? 8u : 16u;
            uint32_t bw = (lw + 3u) / 4u;
            uint32_t bh = (lh + 3u) / 4u;
            size_t dst_sz = (size_t)bw * bh * blk_bytes;
            if (offset + dst_sz > tex->alloc.size) return VGXM_ERR_INVALID_ARG;
            swizzle_level_to_sgx((uint8_t *)tex->alloc.ptr + offset, (const uint8_t *)pixels,
                                 bw, bh, bw, bh, blk_bytes);
            return VGXM_OK;
        }
    }

    size_t level_sz = tex_level_bytes(tex->format, lw, lh, lw, true);
    size_t copy_sz = (bytes > 0u && bytes < level_sz) ? bytes : level_sz;
    if (offset + copy_sz > tex->alloc.size) return VGXM_ERR_INVALID_ARG;
    vgxm_fast_memcpy((uint8_t *)tex->alloc.ptr + offset, pixels, copy_sz);
    return VGXM_OK;
}

VgxmTexture *vgxm_texture_wrap_external(const VgxmTextureDesc *desc, void *gpu_ptr) {
    if (!g_vgxm.initialized || !desc || !gpu_ptr || desc->width == 0u || desc->height == 0u ||
        desc->width > 4096u || desc->height > 4096u) {
        vgxm_report_error(VGXM_ERR_INVALID_ARG, "vgxm_texture_wrap_external",
                          "invalid texture descriptor or null GPU pointer");
        return NULL;
    }

    const bool is_yuv = tex_is_yuv(desc->format);
    if (is_yuv && ((desc->width & 1u) != 0u || (desc->height & 1u) != 0u)) {
        vgxm_report_error(VGXM_ERR_INVALID_ARG, "vgxm_texture_wrap_external",
                          "YUV420 external textures require even width and height");
        return NULL;
    }

    VgxmTexture *tex = (VgxmTexture *)calloc(1, sizeof(VgxmTexture));
    if (!tex) return NULL;

    const bool swizzled = is_yuv ? false : desc->swizzled;
    const uint32_t mips = (is_yuv || desc->mip_levels <= 1u) ? 1u : desc->mip_levels;

    tex->width = desc->width;
    tex->height = desc->height;
    tex->stride = desc->width;
    tex->mip_levels = mips;
    tex->format = desc->format;
    tex->swizzled = swizzled;
    tex->pre_swizzled = true;
    tex->external_mem = true;
    tex->min_filter = desc->min_filter;
    tex->mag_filter = desc->mag_filter;
    tex->wrap_u = desc->wrap_u;
    tex->wrap_v = desc->wrap_v;

    SceGxmTextureFormat gxm_fmt = to_gxm_tex_fmt(desc->format);
    uint32_t gxm_mips = (mips > 1u) ? mips : 0u;
    int rc;
    if (swizzled) {
        if (is_pow2(desc->width) && is_pow2(desc->height)) {
            rc = sceGxmTextureInitSwizzled(&tex->gxm_tex, gpu_ptr, gxm_fmt,
                                           desc->width, desc->height, gxm_mips);
        } else {
            rc = sceGxmTextureInitSwizzledArbitrary(&tex->gxm_tex, gpu_ptr, gxm_fmt,
                                                    desc->width, desc->height, gxm_mips);
        }
    } else {
        rc = sceGxmTextureInitLinear(&tex->gxm_tex, gpu_ptr, gxm_fmt,
                                     desc->width, desc->height, gxm_mips);
    }

    if (rc < 0) {
        vgxm_report_error(VGXM_ERR_GXM, "vgxm_texture_wrap_external", "sceGxmTextureInit* failed");
        free(tex);
        return NULL;
    }

    vgxm_texture_set_sampler(tex, desc->min_filter, desc->mag_filter, desc->wrap_u, desc->wrap_v);
    return tex;
}

VgxmResult vgxm_texture_set_external_data(VgxmTexture *tex, void *gpu_ptr) {
    if (!tex || !gpu_ptr || !tex->external_mem) {
        vgxm_report_error(VGXM_ERR_INVALID_ARG, "vgxm_texture_set_external_data",
                          "requires an externally wrapped texture and non-null GPU pointer");
        return VGXM_ERR_INVALID_ARG;
    }
    if (sceGxmTextureSetData(&tex->gxm_tex, gpu_ptr) < 0) {
        vgxm_report_error(VGXM_ERR_GXM, "vgxm_texture_set_external_data", "sceGxmTextureSetData failed");
        return VGXM_ERR_GXM;
    }
    return VGXM_OK;
}

static void texture_free_now(void *obj) {
    VgxmTexture *tex = (VgxmTexture *)obj;
    if (!tex) return;
    if (!tex->external_mem) {
        vgxm_pool_free(&tex->palette_alloc);
        vgxm_pool_free(&tex->alloc);
    }
    free(tex);
}

void vgxm_texture_destroy(VgxmTexture *tex) {
    if (!tex || tex->borrowed) return;
    vgxm_defer(texture_free_now, tex);
}

const SceGxmTexture *vgxm_texture_raw(const VgxmTexture *tex) {
    return tex ? &tex->gxm_tex : NULL;
}

void vgxm_texture_size(const VgxmTexture *tex, uint32_t *out_w, uint32_t *out_h) {
    if (!tex) {
        if (out_w) *out_w = 0u;
        if (out_h) *out_h = 0u;
        return;
    }
    if (out_w) *out_w = tex->width;
    if (out_h) *out_h = tex->height;
}
