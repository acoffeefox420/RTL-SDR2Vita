/* SPDX-License-Identifier: MIT */
#include "vgxm_internal.h"

#include <stdio.h>

#ifdef VITAGXM_HAS_RUNTIME_CG
#include <vitashark.h>
#endif

#define VGXM_MIN_GXP_BYTES 16u

static uint64_t fnv1a64_bytes(const void *data, size_t len) {
    uint64_t h = 0xCBF29CE484222325ULL;
    const unsigned char *p = (const unsigned char *)data;
    for (size_t i = 0; i < len; ++i) {
        h ^= (uint64_t)p[i];
        h *= 0x100000001B3ULL;
    }
    return h;
}

static uint64_t fnv1a64(const char *str) {
    return fnv1a64_bytes(str, strlen(str));
}

VgxmBank *vgxm_bank_load_mem(const void *data, size_t bytes) {
    if (!data || bytes < 16u) return NULL;
    const uint8_t *raw = (const uint8_t *)data;
    if (memcmp(raw, "VGXB", 4) != 0) {
        vgxm_report_error(VGXM_ERR_IO, "vgxm_bank_load_mem", "invalid VGXB magic header");
        return NULL;
    }

    uint32_t version = 0, count = 0;
    memcpy(&version, raw + 4, 4);
    memcpy(&count, raw + 8, 4);
    if (version != 1u) return NULL;
    if (16u + (size_t)count * sizeof(VgxmBankEntry) > bytes) return NULL;

    VgxmBank *bank = (VgxmBank *)calloc(1, sizeof(VgxmBank));
    if (!bank) return NULL;
    bank->blob = (uint8_t *)malloc(bytes);
    if (!bank->blob) {
        free(bank);
        return NULL;
    }
    memcpy(bank->blob, data, bytes);
    bank->size = bytes;
    bank->count = count;
    bank->entries = (const VgxmBankEntry *)(bank->blob + 16u);
    return bank;
}

VgxmBank *vgxm_bank_load_file(const char *path) {
    if (!path) return NULL;
    FILE *f = fopen(path, "rb");
    if (!f) {
        vgxm_report_error(VGXM_ERR_IO, "vgxm_bank_load_file", "failed to open shader bank file");
        return NULL;
    }
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return NULL; }
    long sz = ftell(f);
    if (sz <= 16 || fseek(f, 0, SEEK_SET) != 0) { fclose(f); return NULL; }

    void *buf = malloc((size_t)sz);
    if (!buf) { fclose(f); return NULL; }
    size_t got = fread(buf, 1, (size_t)sz, f);
    fclose(f);
    if (got != (size_t)sz) { free(buf); return NULL; }

    VgxmBank *bank = vgxm_bank_load_mem(buf, (size_t)sz);
    free(buf);
    return bank;
}

void vgxm_bank_destroy(VgxmBank *bank) {
    if (!bank) return;
    free(bank->blob);
    free(bank);
}

VgxmShader *vgxm_bank_get_shader(const VgxmBank *bank, const char *name, VgxmShaderStage stage) {
    if (!bank || !name || bank->count == 0u) return NULL;
    uint64_t target = fnv1a64(name);

    uint32_t lo = 0u, hi = bank->count;
    while (lo < hi) {
        uint32_t mid = lo + (hi - lo) / 2u;
        uint64_t h = bank->entries[mid].hash;
        if (h < target) lo = mid + 1u;
        else if (h > target) hi = mid;
        else {
            const VgxmBankEntry *e = &bank->entries[mid];
            if (e->name_offset >= bank->size || e->data_offset + e->data_size > bank->size) return NULL;
            const char *entry_name = (const char *)(bank->blob + e->name_offset);
            if (strcmp(entry_name, name) != 0) return NULL;
            return vgxm_shader_from_gxp(bank->blob + e->data_offset, e->data_size, stage);
        }
    }
    vgxm_report_error(VGXM_ERR_SHADER, "vgxm_bank_get_shader", "shader name not found in bank");
    return NULL;
}

VgxmShader *vgxm_shader_from_gxp(const void *gxp_bytes, size_t gxp_size, VgxmShaderStage stage) {
    if (!g_vgxm.initialized || !gxp_bytes || gxp_size < VGXM_MIN_GXP_BYTES) return NULL;

    VgxmShader *sh = (VgxmShader *)calloc(1, sizeof(VgxmShader));
    if (!sh) return NULL;

    size_t alloc_size = (gxp_size + 15u) & ~(size_t)15u;
    void *copy = aligned_alloc(16u, alloc_size);
    if (!copy) {
        free(sh);
        return NULL;
    }
    memcpy(copy, gxp_bytes, gxp_size);

    SceGxmProgram *prog = (SceGxmProgram *)copy;
    if (sceGxmProgramCheck(prog) < 0) {
        vgxm_report_error(VGXM_ERR_SHADER, "vgxm_shader_from_gxp", "sceGxmProgramCheck failed (corrupt GXP)");
        free(copy);
        free(sh);
        return NULL;
    }

    SceGxmShaderPatcherId id = NULL;
    if (sceGxmShaderPatcherRegisterProgram(g_vgxm.patcher, prog, &id) < 0) {
        vgxm_report_error(VGXM_ERR_GXM, "vgxm_shader_from_gxp", "sceGxmShaderPatcherRegisterProgram failed");
        free(copy);
        free(sh);
        return NULL;
    }

    sh->stage = stage;
    sh->program = prog;
    sh->patcher_id = id;
    return sh;
}

static VgxmShader *try_load_cached_gxp(const char *cache_path, VgxmShaderStage stage) {
    if (!cache_path) return NULL;
    FILE *f = fopen(cache_path, "rb");
    if (!f) return NULL;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return NULL; }
    long sz = ftell(f);
    if (sz < (long)VGXM_MIN_GXP_BYTES || fseek(f, 0, SEEK_SET) != 0) { fclose(f); return NULL; }
    void *buf = malloc((size_t)sz);
    if (!buf) { fclose(f); return NULL; }
    size_t got = fread(buf, 1, (size_t)sz, f);
    fclose(f);
    VgxmShader *sh = (got == (size_t)sz) ? vgxm_shader_from_gxp(buf, (size_t)sz, stage) : NULL;
    free(buf);
    return sh;
}

VgxmShader *vgxm_shader_from_cg(const char *cg_source, size_t cg_len,
                                VgxmShaderStage stage, const char *cache_path) {
    if (!g_vgxm.initialized || !cg_source) return NULL;
    if (cache_path) {
        VgxmShader *cached = try_load_cached_gxp(cache_path, stage);
        if (cached) return cached;
    }

#ifdef VITAGXM_HAS_RUNTIME_CG
    if (!g_vgxm.runtime_cg_ready) {
        vgxm_report_error(VGXM_ERR_UNSUPPORTED, "vgxm_shader_from_cg", "runtime Cg disabled (set VgxmDesc.enable_runtime_cg = true)");
        return NULL;
    }
    uint32_t size = (uint32_t)(cg_len ? cg_len : strlen(cg_source));
    shark_type st = (stage == VGXM_STAGE_VERTEX) ? SHARK_VERTEX_SHADER : SHARK_FRAGMENT_SHADER;
    SceGxmProgram *compiled = shark_compile_shader_extended(
        cg_source, &size, st, SHARK_OPT_FAST, SHARK_ENABLE, SHARK_ENABLE, SHARK_ENABLE);
    if (!compiled || size < VGXM_MIN_GXP_BYTES) {
        vgxm_report_error(VGXM_ERR_SHADER, "vgxm_shader_from_cg", "vitaShaRK Cg compilation failed");
        shark_clear_output();
        return NULL;
    }

    if (cache_path) {
        FILE *f = fopen(cache_path, "wb");
        if (f) {
            fwrite(compiled, 1, size, f);
            fclose(f);
        }
    }

    VgxmShader *sh = vgxm_shader_from_gxp(compiled, size, stage);
    shark_clear_output();
    return sh;
#else
    (void)cg_len;
    vgxm_report_error(VGXM_ERR_UNSUPPORTED, "vgxm_shader_from_cg", "built with VITAGXM_ENABLE_RUNTIME_CG=OFF");
    return NULL;
#endif
}

VgxmShader *vgxm_shader_from_cg_cached(const char *cache_dir, const char *cg_source, size_t cg_len,
                                       VgxmShaderStage stage) {
    if (!cg_source) return NULL;
    size_t len = cg_len ? cg_len : strlen(cg_source);
    if (!cache_dir || !cache_dir[0]) {
        return vgxm_shader_from_cg(cg_source, len, stage, NULL);
    }

    sceIoMkdir(cache_dir, 0777);
    uint64_t h = fnv1a64_bytes(cg_source, len);
    h ^= (stage == VGXM_STAGE_VERTEX) ? 0x56455254ULL : 0x46524147ULL;

    char path[256];
    snprintf(path, sizeof(path), "%s/%c_%016llx.gxp",
             cache_dir, (stage == VGXM_STAGE_VERTEX) ? 'v' : 'f', (unsigned long long)h);
    return vgxm_shader_from_cg(cg_source, len, stage, path);
}

static void shader_free_now(void *obj) {
    VgxmShader *sh = (VgxmShader *)obj;
    if (!sh) return;
    if (sh->patcher_id && g_vgxm.patcher) {
        sceGxmShaderPatcherUnregisterProgram(g_vgxm.patcher, sh->patcher_id);
    }
    free(sh->program);
    free(sh);
}

void vgxm_shader_destroy(VgxmShader *shader) {
    if (!shader) return;
    vgxm_defer(shader_free_now, shader);
}

const SceGxmProgramParameter *vgxm_shader_param(const VgxmShader *shader, const char *name) {
    if (!shader || !shader->program || !name) return NULL;
    return sceGxmProgramFindParameterByName(shader->program, name);
}

VgxmUniform vgxm_shader_uniform(const VgxmShader *shader, const char *name) {
    VgxmUniform u;
    memset(&u, 0, sizeof(u));
    const SceGxmProgramParameter *p = vgxm_shader_param(shader, name);
    if (!p) return u;
    u.param = p;
    u.resource_index = sceGxmProgramParameterGetResourceIndex(p);
    uint32_t comps = sceGxmProgramParameterGetComponentCount(p);
    uint32_t arr   = sceGxmProgramParameterGetArraySize(p);
    if (arr == 0u) arr = 1u;
    u.float_count = comps * arr;
    u.is_f32 = (sceGxmProgramParameterGetType(p) == SCE_GXM_PARAMETER_TYPE_F32);
    return u;
}
