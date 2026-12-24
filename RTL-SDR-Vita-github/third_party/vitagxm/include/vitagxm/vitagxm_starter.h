/* SPDX-License-Identifier: MIT */
#ifndef VITAGXM_STARTER_H
#define VITAGXM_STARTER_H

#include "vitagxm.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Built-in pure-MIT pre-baked starter shader names contained in the bank returned by
 * vgxm_starter_bank_open(). Allows building full 3D VitaGXM apps on PC without baking
 * custom .cg shaders first (zero libshacccg.suprx required).
 *
 * Included shader pairs (sources in shaders/starter/ .cg files):
 *   - "unlit_tex_v" / "unlit_tex_f"
 *       VS attribs: a_pos (F32x3), a_uv (F32x2)
 *       VS uniforms: u_mvp (mat4)
 *       FS uniforms: u_tex (TEXUNIT0), u_tint (float4)
 *
 *   - "vcolor_v" / "vcolor_f"
 *       VS attribs: a_pos (F32x3), a_col (U8Nx4 or F32x4)
 *       VS uniforms: u_mvp (mat4)
 *
 *   - "lit_phong_v" / "lit_phong_f"
 *       VS attribs: a_pos (F32x3), a_nrm (F32x3), a_uv (F32x2)
 *       VS uniforms: u_mvp (mat4), u_model (mat4)
 *       FS uniforms: u_tex (TEXUNIT0), u_light_dir (float4), u_light_col (float4),
 *                    u_ambient (float4), u_eye_pos (float4),
 *                    u_mat_params (float4: {spec_strength, spec_power, alpha_cutout, 0})
 *
 *   - "skinned_lit_v" (pairs with "lit_phong_f")
 *       VS attribs: a_pos (F32x3), a_nrm (F32x3), a_uv (F32x2),
 *                   a_bones (F32x4 or U8x4), a_weights (F32x4 or U8Nx4)
 *       VS uniforms: u_mvp (mat4), u_model (mat4), u_bones[32] (UBO BUFFER[0], 32 x mat4)
 *
 *   - "skybox_cube_v" / "skybox_cube_f"
 *       VS attribs: a_pos (F32x3)
 *       VS uniforms: u_vp_rot (mat4, view rotation * projection)
 *       FS uniforms: u_cube (samplerCUBE TEXUNIT0), u_tint (float4)
 *
 *   - "post_fx_v" / "post_fx_f"
 *       VS attribs: a_pos (F32x2 NDC), a_uv (F32x2)
 *       FS uniforms: u_tex (TEXUNIT0),
 *                    u_params (float4: {exposure, inv_gamma, vignette, saturation})
 */

/**
 * Load VitaGXM's embedded pure-MIT starter shader bank from memory (zero disk I/O, zero
 * runtime shader compiler). Destroy the returned bank with vgxm_bank_destroy() once you have
 * extracted the shaders you need via vgxm_bank_get_shader().
 *
 * Dead-code strips to 0 bytes in apps that do not call this function.
 */
VgxmBank *vgxm_starter_bank_open(void);

#ifdef __cplusplus
}
#endif

#endif /* VITAGXM_STARTER_H */
