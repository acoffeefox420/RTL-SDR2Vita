/* SPDX-License-Identifier: MIT */
#include "vgxm_internal.h"

VgxmBuffer *vgxm_buffer_create(const VgxmBufferDesc *desc) {
    if (!g_vgxm.initialized || !desc || desc->size == 0u) {
        vgxm_report_error(VGXM_ERR_INVALID_ARG, "vgxm_buffer_create", "uninitialized or zero-size buffer");
        return NULL;
    }

    VgxmBuffer *buf = (VgxmBuffer *)calloc(1, sizeof(VgxmBuffer));
    if (!buf) return NULL;

    size_t align = desc->align ? desc->align : 16u;
    if (vgxm_pool_alloc(desc->domain, desc->size, align, &buf->alloc) != VGXM_OK) {
        free(buf);
        return NULL;
    }

    buf->logical_size = desc->size;
    if (desc->initial_data) {
        vgxm_fast_memcpy(buf->alloc.ptr, desc->initial_data, desc->size);
    }
    return buf;
}

VgxmResult vgxm_buffer_update(VgxmBuffer *buf, size_t offset, const void *data, size_t bytes) {
    if (!buf || !data) return VGXM_ERR_INVALID_ARG;
    if (offset > buf->logical_size || bytes > buf->logical_size - offset) {
        vgxm_report_error(VGXM_ERR_VALIDATION, "vgxm_buffer_update", "write range exceeds buffer size");
        return VGXM_ERR_INVALID_ARG;
    }
    vgxm_fast_memcpy((uint8_t *)buf->alloc.ptr + offset, data, bytes);
    return VGXM_OK;
}

void *vgxm_buffer_ptr(const VgxmBuffer *buf) {
    return buf ? buf->alloc.ptr : NULL;
}

size_t vgxm_buffer_size(const VgxmBuffer *buf) {
    return buf ? buf->logical_size : 0u;
}

static void buffer_free_now(void *obj) {
    VgxmBuffer *buf = (VgxmBuffer *)obj;
    if (!buf) return;
    vgxm_pool_free(&buf->alloc);
    free(buf);
}

void vgxm_buffer_destroy(VgxmBuffer *buf) {
    if (!buf) return;
    vgxm_defer(buffer_free_now, buf);
}

void *vgxm_alloc_transient(size_t bytes, size_t align) {
    if (!g_vgxm.initialized || !g_vgxm.in_frame || bytes == 0u) {
        vgxm_report_error(VGXM_ERR_VALIDATION, "vgxm_alloc_transient", "must be called inside vgxm_begin_frame()");
        return NULL;
    }
    if (align < 16u) align = 16u;

    VgxmGpuBlock *blk = &g_vgxm.transient_mem[g_vgxm.transient_slot];
    size_t off = vgxm_align_up(g_vgxm.transient_offset, align);
    if (off > blk->size || bytes > blk->size - off) {
        vgxm_report_error(VGXM_ERR_OUT_OF_MEMORY, "vgxm_alloc_transient", "transient frame ring exhausted; increase VgxmDesc.transient_bytes_per_slot");
        return NULL;
    }

    g_vgxm.transient_offset = off + bytes;
    if (g_vgxm.transient_offset > g_vgxm.stats.transient_peak_bytes) {
        g_vgxm.stats.transient_peak_bytes = (uint32_t)g_vgxm.transient_offset;
    }
    return (uint8_t *)blk->ptr + off;
}
