/* SPDX-License-Identifier: MIT */
#ifndef VITAGXM_MATH_H
#define VITAGXM_MATH_H

#include <math.h>
#include <stdbool.h>
#include <string.h>

#if defined(__ARM_NEON) || defined(__ARM_NEON__)
#include <arm_neon.h>
#define VGXM_HAS_NEON 1
#else
#define VGXM_HAS_NEON 0
#endif

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    float x, y, z;
} VgxmVec3;

typedef struct {
    float x, y, z, w;
} VgxmVec4;

/* Column-major 4x4 matrix helpers with SceGxm clip-space Z in [0, 1]. */
typedef struct {
    float m[16];
} VgxmMat4;

/* Six frustum planes (ax + by + cz + d >= 0 inside), normalized. */
typedef struct {
    VgxmVec4 planes[6];
} VgxmFrustum;

static inline VgxmVec3 vgxm_vec3_normalize(VgxmVec3 v) {
    float len2 = v.x * v.x + v.y * v.y + v.z * v.z;
    if (len2 > 1e-12f) {
        float inv = 1.0f / sqrtf(len2);
        v.x *= inv;
        v.y *= inv;
        v.z *= inv;
    }
    return v;
}

static inline VgxmMat4 vgxm_mat4_identity(void) {
    VgxmMat4 r;
    memset(r.m, 0, sizeof(r.m));
    r.m[0] = r.m[5] = r.m[10] = r.m[15] = 1.0f;
    return r;
}

static inline VgxmMat4 vgxm_mat4_mul(VgxmMat4 a, VgxmMat4 b) {
    VgxmMat4 r;
#if VGXM_HAS_NEON
    float32x4_t a0 = vld1q_f32(&a.m[0]);
    float32x4_t a1 = vld1q_f32(&a.m[4]);
    float32x4_t a2 = vld1q_f32(&a.m[8]);
    float32x4_t a3 = vld1q_f32(&a.m[12]);

    for (int col = 0; col < 4; ++col) {
        const float *bc = &b.m[col * 4];
        float32x4_t res = vmulq_n_f32(a0, bc[0]);
        res = vmlaq_n_f32(res, a1, bc[1]);
        res = vmlaq_n_f32(res, a2, bc[2]);
        res = vmlaq_n_f32(res, a3, bc[3]);
        vst1q_f32(&r.m[col * 4], res);
    }
#else
    for (int col = 0; col < 4; ++col) {
        for (int row = 0; row < 4; ++row) {
            r.m[col * 4 + row] =
                a.m[0 * 4 + row] * b.m[col * 4 + 0] +
                a.m[1 * 4 + row] * b.m[col * 4 + 1] +
                a.m[2 * 4 + row] * b.m[col * 4 + 2] +
                a.m[3 * 4 + row] * b.m[col * 4 + 3];
        }
    }
#endif
    return r;
}

static inline VgxmVec4 vgxm_mat4_mul_vec4(VgxmMat4 m, VgxmVec4 v) {
    VgxmVec4 out;
#if VGXM_HAS_NEON
    float32x4_t res = vmulq_n_f32(vld1q_f32(&m.m[0]), v.x);
    res = vmlaq_n_f32(res, vld1q_f32(&m.m[4]), v.y);
    res = vmlaq_n_f32(res, vld1q_f32(&m.m[8]), v.z);
    res = vmlaq_n_f32(res, vld1q_f32(&m.m[12]), v.w);
    vst1q_f32(&out.x, res);
#else
    out.x = m.m[0] * v.x + m.m[4] * v.y + m.m[8]  * v.z + m.m[12] * v.w;
    out.y = m.m[1] * v.x + m.m[5] * v.y + m.m[9]  * v.z + m.m[13] * v.w;
    out.z = m.m[2] * v.x + m.m[6] * v.y + m.m[10] * v.z + m.m[14] * v.w;
    out.w = m.m[3] * v.x + m.m[7] * v.y + m.m[11] * v.z + m.m[15] * v.w;
#endif
    return out;
}

static inline VgxmMat4 vgxm_mat4_translate(float x, float y, float z) {
    VgxmMat4 r = vgxm_mat4_identity();
    r.m[12] = x;
    r.m[13] = y;
    r.m[14] = z;
    return r;
}

static inline VgxmMat4 vgxm_mat4_scale(float x, float y, float z) {
    VgxmMat4 r = vgxm_mat4_identity();
    r.m[0] = x;
    r.m[5] = y;
    r.m[10] = z;
    return r;
}

static inline VgxmMat4 vgxm_mat4_rotate_x(float rad) {
    VgxmMat4 r = vgxm_mat4_identity();
    float c = cosf(rad), s = sinf(rad);
    r.m[5] = c;  r.m[9]  = -s;
    r.m[6] = s;  r.m[10] =  c;
    return r;
}

static inline VgxmMat4 vgxm_mat4_rotate_y(float rad) {
    VgxmMat4 r = vgxm_mat4_identity();
    float c = cosf(rad), s = sinf(rad);
    r.m[0] =  c; r.m[8]  = s;
    r.m[2] = -s; r.m[10] = c;
    return r;
}

static inline VgxmMat4 vgxm_mat4_rotate_z(float rad) {
    VgxmMat4 r = vgxm_mat4_identity();
    float c = cosf(rad), s = sinf(rad);
    r.m[0] = c; r.m[4] = -s;
    r.m[1] = s; r.m[5] =  c;
    return r;
}

/* Right-handed perspective mapping Z in [-near, -far] -> [0, 1] for SceGxm. */
static inline VgxmMat4 vgxm_mat4_perspective(float fov_y_rad, float aspect, float znear, float zfar) {
    VgxmMat4 r;
    memset(r.m, 0, sizeof(r.m));
    float f = 1.0f / tanf(fov_y_rad * 0.5f);
    r.m[0]  = f / aspect;
    r.m[5]  = f;
    r.m[10] = zfar / (znear - zfar);
    r.m[11] = -1.0f;
    r.m[14] = (znear * zfar) / (znear - zfar);
    return r;
}

/* Orthographic projection mapping Z in [znear, zfar] -> [0, 1] for SceGxm. */
static inline VgxmMat4 vgxm_mat4_ortho(float left, float right, float bottom, float top,
                                       float znear, float zfar) {
    VgxmMat4 r;
    memset(r.m, 0, sizeof(r.m));
    r.m[0]  = 2.0f / (right - left);
    r.m[5]  = 2.0f / (top - bottom);
    r.m[10] = 1.0f / (znear - zfar);
    r.m[12] = -(right + left) / (right - left);
    r.m[13] = -(top + bottom) / (top - bottom);
    r.m[14] = znear / (znear - zfar);
    r.m[15] = 1.0f;
    return r;
}

static inline VgxmMat4 vgxm_mat4_lookat(float ex, float ey, float ez,
                                        float cx, float cy, float cz,
                                        float ux, float uy, float uz) {
    float fx = cx - ex, fy = cy - ey, fz = cz - ez;
    float fl = sqrtf(fx * fx + fy * fy + fz * fz);
    if (fl > 0.0f) { fx /= fl; fy /= fl; fz /= fl; }

    float sx = fy * uz - fz * uy;
    float sy = fz * ux - fx * uz;
    float sz = fx * uy - fy * ux;
    float sl = sqrtf(sx * sx + sy * sy + sz * sz);
    if (sl > 0.0f) { sx /= sl; sy /= sl; sz /= sl; }

    float rx = sy * fz - sz * fy;
    float ry = sz * fx - sx * fz;
    float rz = sx * fy - sy * fx;

    VgxmMat4 r = vgxm_mat4_identity();
    r.m[0] = sx;  r.m[4] = sy;  r.m[8]  = sz;  r.m[12] = -(sx * ex + sy * ey + sz * ez);
    r.m[1] = rx;  r.m[5] = ry;  r.m[9]  = rz;  r.m[13] = -(rx * ex + ry * ey + rz * ez);
    r.m[2] = -fx; r.m[6] = -fy; r.m[10] = -fz; r.m[14] =  (fx * ex + fy * ey + fz * ez);
    return r;
}

/* Extract 6 normalized frustum planes from a column-major view-projection matrix (SceGxm Z in [0,1]). */
static inline VgxmFrustum vgxm_frustum_from_vp(VgxmMat4 vp) {
    VgxmFrustum f;
    /* Left: row3 + row0 */
    f.planes[0] = (VgxmVec4){ vp.m[3] + vp.m[0], vp.m[7] + vp.m[4], vp.m[11] + vp.m[8],  vp.m[15] + vp.m[12] };
    /* Right: row3 - row0 */
    f.planes[1] = (VgxmVec4){ vp.m[3] - vp.m[0], vp.m[7] - vp.m[4], vp.m[11] - vp.m[8],  vp.m[15] - vp.m[12] };
    /* Bottom: row3 + row1 */
    f.planes[2] = (VgxmVec4){ vp.m[3] + vp.m[1], vp.m[7] + vp.m[5], vp.m[11] + vp.m[9],  vp.m[15] + vp.m[13] };
    /* Top: row3 - row1 */
    f.planes[3] = (VgxmVec4){ vp.m[3] - vp.m[1], vp.m[7] - vp.m[5], vp.m[11] - vp.m[9],  vp.m[15] - vp.m[13] };
    /* Near (Z >= 0): row2 */
    f.planes[4] = (VgxmVec4){ vp.m[2],           vp.m[6],           vp.m[10],            vp.m[14] };
    /* Far (Z <= W): row3 - row2 */
    f.planes[5] = (VgxmVec4){ vp.m[3] - vp.m[2], vp.m[7] - vp.m[6], vp.m[11] - vp.m[10], vp.m[15] - vp.m[14] };

    for (int i = 0; i < 6; ++i) {
        float l = sqrtf(f.planes[i].x * f.planes[i].x +
                        f.planes[i].y * f.planes[i].y +
                        f.planes[i].z * f.planes[i].z);
        if (l > 1e-12f) {
            float inv = 1.0f / l;
            f.planes[i].x *= inv;
            f.planes[i].y *= inv;
            f.planes[i].z *= inv;
            f.planes[i].w *= inv;
        }
    }
    return f;
}

static inline bool vgxm_frustum_test_sphere(const VgxmFrustum *f, float cx, float cy, float cz, float radius) {
    if (!f) return true;
    for (int i = 0; i < 6; ++i) {
        float d = f->planes[i].x * cx + f->planes[i].y * cy + f->planes[i].z * cz + f->planes[i].w;
        if (d < -radius) return false;
    }
    return true;
}

#ifdef __cplusplus
}
#endif

#endif /* VITAGXM_MATH_H */
