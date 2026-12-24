# Third-Party Credits & Licensing

**VitaGXM** itself is original, clean-room C11 code licensed under the **MIT License** (see [LICENSE](LICENSE)). It vendors **zero** third-party source code.

This document records the projects VitaGXM is built on, inspired by, or optionally integrates with, along with their licenses.

---

## 1. Build Platform & System Headers (Always Used)

### VitaSDK (`vitasdk/vita-headers`, `vitasdk/vita-toolchain`)
- **URL:** https://github.com/vitasdk
- **Role:** Provides the open-source PlayStation Vita toolchain (`arm-vita-eabi-gcc`), CMake integration (`vita.toolchain.cmake`, `vita.cmake`), and public `psp2/*` system header definitions (`psp2/gxm.h`, `psp2/display.h`, `psp2/kernel/*`, `psp2/sysmodule.h`) and stub libraries (`SceGxm_stub`, `SceDisplay_stub`, `SceKernelDmacMgr_stub`, `SceSysmodule_stub`, `SceLibKernel_stub`).
- **License:** Permissive open-source licenses (BSD / MIT / Zlib depending on component; see individual VitaSDK repositories).
- **Impact on VitaGXM builds:** Linking against stock VitaSDK stubs keeps **VitaGXM** and your application completely free of copyleft requirements (pure **MIT**).

---

## 2. Optional Runtime Cg Shader Compilation (`VITAGXM_ENABLE_RUNTIME_CG=ON`)

By default (`VITAGXM_ENABLE_RUNTIME_CG=OFF`), VitaGXM loads precompiled `.gxp` shaders / `.gxb` shader banks and links **none** of the libraries below.

If you explicitly opt into `-DVITAGXM_ENABLE_RUNTIME_CG=ON`, CMake links the following external libraries (not bundled in this repository):

### vitaShaRK
- **Author:** [Rinnegatamante](https://x.com/Rinnegatamante)
- **URL:** https://github.com/Rinnegatamante/vitaShaRK
- **Role:** Runtime Cg-to-GXP shader compilation wrapper using `libshacccg.suprx` on PlayStation Vita.
- **License:** **GNU Lesser General Public License v3.0 (LGPL-3.0)**

### SceShaccCgExt
- **Author:** [bythos14](https://github.com/bythos14)
- **URL:** https://github.com/bythos14/SceShaccCgExt
- **Role:** Runtime extension patches for `SceShaccCg` used alongside `vitaShaRK`.
- **License:** **GNU General Public License v3.0 (GPL-3.0)**

> [!IMPORTANT]
> **Copyleft Notice for Optional Runtime Cg:**
> MIT is compatible with both LGPL-3.0 and GPL-3.0. However, if you enable `VITAGXM_ENABLE_RUNTIME_CG=ON` and distribute a VPK statically linked with `vitaShaRK` and `SceShaccCgExt`, the distributed binary as a whole must comply with **GPL-3.0** (source availability, license text, and attribution). Keeping `VITAGXM_ENABLE_RUNTIME_CG=OFF` with precompiled `.gxp` / `.gxb` shaders avoids this and keeps your build purely permissive (**MIT**).

---

## 3. Inspiration & Clean-Room Statement

- **Founder & Inspiration:** [Rinnegatamante](https://x.com/Rinnegatamante) — pioneer of modern PS Vita graphics homebrew (`vitaGL`, `vitaShaRK`, and the wider PS Vita porting ecosystem).
- **Clean-Room Guarantee:** **VitaGXM contains zero code from `vitaGL` or `VitaRender`.** Every header, allocator, pipeline manager, shader bank packer, 2D batcher, and example in this repository was written from scratch against VitaSDK's documented `SceGxm` headers.
