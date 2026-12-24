/* SPDX-License-Identifier: MIT */
#include "vgxm_internal.h"

size_t vgxm_align_up(size_t value, size_t align) {
    if (align <= 1u) return value;
    return (value + align - 1u) & ~(align - 1u);
}

void vgxm_fast_memcpy(void *dst, const void *src, size_t bytes) {
    if (!dst || !src || bytes == 0u) return;
    if (bytes >= VGXM_DMAC_THRESHOLD && (((uintptr_t)dst & 3u) == 0u) && (((uintptr_t)src & 3u) == 0u)) {
        if (sceDmacMemcpy(dst, src, (SceSize)bytes) >= 0) {
            return;
        }
    }
    memcpy(dst, src, bytes);
}

VgxmResult vgxm_block_alloc(VgxmGpuBlock *out, size_t size, VgxmBlockKind kind, uint32_t gxm_attribs) {
    if (!out || size == 0u) return VGXM_ERR_INVALID_ARG;
    memset(out, 0, sizeof(*out));
    out->uid = -1;
    out->kind = kind;

    SceKernelMemBlockType mem_type = SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE;
    size_t align = 4096u;
    const char *label = "vgxm_lpddr";

    if (kind == VGXM_BLOCK_CDRAM) {
        mem_type = SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW;
        align = 256u * 1024u;
        label = "vgxm_cdram";
    } else if (kind == VGXM_BLOCK_VUSSE) {
        mem_type = SCE_KERNEL_MEMBLOCK_TYPE_USER_RW;
        label = "vgxm_vusse";
    } else if (kind == VGXM_BLOCK_FUSSE) {
        mem_type = SCE_KERNEL_MEMBLOCK_TYPE_USER_RW;
        label = "vgxm_fusse";
    }

    size_t aligned = vgxm_align_up(size, align);
    SceUID uid = sceKernelAllocMemBlock(label, mem_type, (SceSize)aligned, NULL);
    if (uid < 0) {
        vgxm_report_error(VGXM_ERR_OUT_OF_MEMORY, "vgxm_block_alloc", "sceKernelAllocMemBlock failed");
        return VGXM_ERR_OUT_OF_MEMORY;
    }

    void *ptr = NULL;
    if (sceKernelGetMemBlockBase(uid, &ptr) < 0 || !ptr) {
        sceKernelFreeMemBlock(uid);
        return VGXM_ERR_OUT_OF_MEMORY;
    }

    int rc = 0;
    if (kind == VGXM_BLOCK_VUSSE) {
        rc = sceGxmMapVertexUsseMemory(ptr, aligned, &out->usse_offset);
    } else if (kind == VGXM_BLOCK_FUSSE) {
        rc = sceGxmMapFragmentUsseMemory(ptr, aligned, &out->usse_offset);
    } else {
        rc = sceGxmMapMemory(ptr, aligned, gxm_attribs);
    }

    if (rc < 0) {
        sceKernelFreeMemBlock(uid);
        vgxm_report_error(VGXM_ERR_GXM, "vgxm_block_alloc", "sceGxmMap*Memory failed");
        return VGXM_ERR_GXM;
    }

    out->uid = uid;
    out->ptr = ptr;
    out->size = aligned;
    return VGXM_OK;
}

void vgxm_block_free(VgxmGpuBlock *blk) {
    if (!blk || !blk->ptr) return;
    if (blk->kind == VGXM_BLOCK_VUSSE) {
        sceGxmUnmapVertexUsseMemory(blk->ptr);
    } else if (blk->kind == VGXM_BLOCK_FUSSE) {
        sceGxmUnmapFragmentUsseMemory(blk->ptr);
    } else {
        sceGxmUnmapMemory(blk->ptr);
    }
    if (blk->uid >= 0) {
        sceKernelFreeMemBlock(blk->uid);
    }
    memset(blk, 0, sizeof(*blk));
    blk->uid = -1;
}

/* =========================================================================
 * O(1) Segregated-Bin GPU Pool Suballocator
 * ========================================================================= */

static uint8_t size_to_bin(size_t sz) {
    if (sz < 128u) return 0u;
    uint32_t v = (uint32_t)(sz >> 6); /* 128 -> 2 */
    uint32_t b = 31u - (uint32_t)__builtin_clz(v);
    if (b >= VGXM_POOL_BINS) b = VGXM_POOL_BINS - 1u;
    return (uint8_t)b;
}

static void bin_insert(VgxmPool *pool, VgxmPoolBlock *blk) {
    uint8_t idx = size_to_bin(blk->size);
    blk->bin_idx = idx;
    blk->free_prev = NULL;
    blk->free_next = pool->bins[idx];
    if (pool->bins[idx]) {
        pool->bins[idx]->free_prev = blk;
    }
    pool->bins[idx] = blk;
    pool->nonempty_mask |= (1u << idx);
}

static void bin_remove(VgxmPool *pool, VgxmPoolBlock *blk) {
    uint8_t idx = blk->bin_idx;
    if (blk->free_prev) blk->free_prev->free_next = blk->free_next;
    else                pool->bins[idx] = blk->free_next;
    if (blk->free_next) blk->free_next->free_prev = blk->free_prev;
    blk->free_prev = NULL;
    blk->free_next = NULL;
    if (!pool->bins[idx]) {
        pool->nonempty_mask &= ~(1u << idx);
    }
}

VgxmResult vgxm_pool_init(VgxmPool *pool, size_t size, VgxmMemDomain domain) {
    if (!pool || size == 0u) return VGXM_ERR_INVALID_ARG;
    memset(pool, 0, sizeof(*pool));

    VgxmBlockKind kind = (domain == VGXM_MEM_CDRAM) ? VGXM_BLOCK_CDRAM : VGXM_BLOCK_LPDDR;
    VgxmResult res = vgxm_block_alloc(&pool->block, size, kind,
                                      SCE_GXM_MEMORY_ATTRIB_READ | SCE_GXM_MEMORY_ATTRIB_WRITE);
    if (res != VGXM_OK) return res;

    VgxmPoolBlock *root = (VgxmPoolBlock *)calloc(1, sizeof(VgxmPoolBlock));
    if (!root) {
        vgxm_block_free(&pool->block);
        return VGXM_ERR_OUT_OF_MEMORY;
    }
    root->offset = 0u;
    root->size = pool->block.size;
    root->used = false;
    pool->phys_head = root;
    bin_insert(pool, root);
    return VGXM_OK;
}

void vgxm_pool_shutdown(VgxmPool *pool) {
    if (!pool) return;
    VgxmPoolBlock *cur = pool->phys_head;
    while (cur) {
        VgxmPoolBlock *next = cur->phys_next;
        free(cur);
        cur = next;
    }
    memset(pool->bins, 0, sizeof(pool->bins));
    pool->nonempty_mask = 0u;
    pool->phys_head = NULL;
    pool->used_bytes = 0u;
    vgxm_block_free(&pool->block);
}

static VgxmPool *pool_for_domain(VgxmMemDomain domain) {
    return (domain == VGXM_MEM_CDRAM) ? &g_vgxm.cdram_pool : &g_vgxm.lpddr_pool;
}

static VgxmPoolBlock *find_fit_block(VgxmPool *pool, size_t req, size_t align) {
    uint8_t start_bin = size_to_bin(req);
    uint32_t mask = pool->nonempty_mask & (~0u << start_bin);
    while (mask) {
        uint32_t b = (uint32_t)__builtin_ctz(mask);
        for (VgxmPoolBlock *cur = pool->bins[b]; cur; cur = cur->free_next) {
            size_t aligned_off = vgxm_align_up(cur->offset, align);
            size_t pad = aligned_off - cur->offset;
            if (pad <= cur->size && cur->size - pad >= req) {
                return cur;
            }
        }
        mask &= (mask - 1u);
    }
    return NULL;
}

VgxmResult vgxm_pool_alloc(VgxmMemDomain domain, size_t size, size_t align, VgxmAlloc *out) {
    if (!out || size == 0u) return VGXM_ERR_INVALID_ARG;
    memset(out, 0, sizeof(*out));
    if (align < 16u) align = 16u;

    VgxmPool *pool = pool_for_domain(domain);
    if (!pool->block.ptr) return VGXM_ERR_NOT_INIT;

    size_t req = vgxm_align_up(size, 16u);
    VgxmPoolBlock *cur = find_fit_block(pool, req, align);
    if (!cur) {
        if (domain == VGXM_MEM_CDRAM) {
            return vgxm_pool_alloc(VGXM_MEM_LPDDR, size, align, out);
        }
        vgxm_report_error(VGXM_ERR_OUT_OF_MEMORY, "vgxm_pool_alloc", "CDRAM and LPDDR pools exhausted");
        return VGXM_ERR_OUT_OF_MEMORY;
    }

    bin_remove(pool, cur);

    size_t aligned_off = vgxm_align_up(cur->offset, align);
    size_t pad = aligned_off - cur->offset;
    if (pad > 0u) {
        VgxmPoolBlock *tail = (VgxmPoolBlock *)calloc(1, sizeof(VgxmPoolBlock));
        if (!tail) {
            bin_insert(pool, cur);
            return VGXM_ERR_OUT_OF_MEMORY;
        }
        tail->offset = aligned_off;
        tail->size = cur->size - pad;
        tail->used = false;
        tail->phys_prev = cur;
        tail->phys_next = cur->phys_next;
        if (cur->phys_next) cur->phys_next->phys_prev = tail;
        cur->size = pad;
        cur->phys_next = tail;
        bin_insert(pool, cur);
        cur = tail;
    }

    if (cur->size > req) {
        VgxmPoolBlock *rem = (VgxmPoolBlock *)calloc(1, sizeof(VgxmPoolBlock));
        if (!rem) {
            bin_insert(pool, cur);
            return VGXM_ERR_OUT_OF_MEMORY;
        }
        rem->offset = cur->offset + req;
        rem->size = cur->size - req;
        rem->used = false;
        rem->phys_prev = cur;
        rem->phys_next = cur->phys_next;
        if (cur->phys_next) cur->phys_next->phys_prev = rem;
        cur->size = req;
        cur->phys_next = rem;
        bin_insert(pool, rem);
    }

    cur->used = true;
    pool->used_bytes += cur->size;

    out->domain = domain;
    out->offset = cur->offset;
    out->size = cur->size;
    out->ptr = (uint8_t *)pool->block.ptr + cur->offset;
    out->node = cur;
    return VGXM_OK;
}

void vgxm_pool_free(VgxmAlloc *alloc) {
    if (!alloc || !alloc->ptr || alloc->size == 0u || !alloc->node) return;
    VgxmPool *pool = pool_for_domain(alloc->domain);
    VgxmPoolBlock *cur = alloc->node;
    if (!cur->used) {
        memset(alloc, 0, sizeof(*alloc));
        return;
    }

    cur->used = false;
    if (pool->used_bytes >= cur->size) pool->used_bytes -= cur->size;
    else pool->used_bytes = 0u;

    /* O(1) coalesce with physical next block */
    if (cur->phys_next && !cur->phys_next->used) {
        VgxmPoolBlock *n = cur->phys_next;
        bin_remove(pool, n);
        cur->size += n->size;
        cur->phys_next = n->phys_next;
        if (n->phys_next) n->phys_next->phys_prev = cur;
        free(n);
    }
    /* O(1) coalesce with physical previous block */
    if (cur->phys_prev && !cur->phys_prev->used) {
        VgxmPoolBlock *p = cur->phys_prev;
        bin_remove(pool, p);
        p->size += cur->size;
        p->phys_next = cur->phys_next;
        if (cur->phys_next) cur->phys_next->phys_prev = p;
        free(cur);
        cur = p;
    }

    bin_insert(pool, cur);
    memset(alloc, 0, sizeof(*alloc));
}

void vgxm_defer(VgxmDeferredFn fn, void *obj) {
    if (!fn || !obj) return;
    if (!g_vgxm.initialized) {
        fn(obj);
        return;
    }
    VgxmDeferredItem *item = (VgxmDeferredItem *)malloc(sizeof(VgxmDeferredItem));
    if (!item) {
        sceGxmFinish(g_vgxm.ctx);
        fn(obj);
        return;
    }
    item->fn = fn;
    item->obj = obj;
    item->next = g_vgxm.defer_ring[g_vgxm.defer_slot];
    g_vgxm.defer_ring[g_vgxm.defer_slot] = item;
}

void vgxm_defer_flush_slot(uint32_t slot) {
    slot %= VGXM_DEFER_SLOTS;
    VgxmDeferredItem *cur = g_vgxm.defer_ring[slot];
    g_vgxm.defer_ring[slot] = NULL;
    while (cur) {
        VgxmDeferredItem *next = cur->next;
        cur->fn(cur->obj);
        free(cur);
        cur = next;
    }
}

void vgxm_defer_flush_all(void) {
    for (uint32_t i = 0; i < VGXM_DEFER_SLOTS; ++i) {
        vgxm_defer_flush_slot(i);
    }
}
