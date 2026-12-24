# Sources and derivation

This list is ordered approximately by how much this project uses or derives
from each source, highest first. It is an engineering attribution list, not
legal advice; see the license files for the controlling terms.

## 1. Directly incorporated or foundational

| Rank | Source | Snapshot/commit | How it is used |
|------|--------|-----------------|----------------|
| 1 | [osmocom/rtl-sdr 2.0.3](https://github.com/osmocom/rtl-sdr/tree/797f8143266d983c56d8f35d2d442527529dd8a5) | `797f8143266d983c56d8f35d2d442527529dd8a5` | The largest direct code contribution. `app/src/rtlsdr/tuner_r82xx.c`, `tuner_r82xx.h` and `rtlsdr_i2c.h` are unmodified upstream tuner-driver sources (GPL-2.0-or-later). `rtlsdr_vita.c` adapts upstream's RTL2832U register, IF, PPM, gain and tuning flow to helper RPCs, including the four callback names required by the vendored tuner. |
| 2 | [VitaSDK](https://github.com/vitasdk) (`vita-toolchain` and `vita-headers`) | toolchain `b91658c16525fde0f3ec1f86c7f5be97bc7d1be7`; headers `c00157c2abd6dfa05c126e7f2f4efb29e8431ba6` | Platform foundation: ARM compiler, Vita ELF/VPK tools, link scripts and stub libraries, plus all `psp2/*` and `psp2kern/*` APIs used for GXM, Ctrl, Display, AudioOut, IO, threads, power and SceUsbd. No VitaSDK source is vendored; it is the required build/runtime dependency. |
| 3 | [VitaGXM](https://github.com/DrDecki/VitaGXM) | `abbec510023bb4489385dd38a380059810c30248` (MIT) | Fully vendored under `third_party/vitagxm` with include/src unmodified. Supplies the native-GXM 2D context, sprite/rectangle/text drawing and pre-baked GXP shaders used for every UI frame. Its own THIRD_PARTY.md lists the VitaSDK headers it builds on. |
| 4 | [uac-pstv-host](https://github.com/DrDecki/uac-pstv-host) | `db4360eaf424c2ff4dc6e5ea1e99c1033106c2e9` | Technical reference for a SceUsbd host-mode driver on Vita: driver registration, attach/detach lifecycle, callback reentrancy guards, and the caveat that submitted requests can be stranded after detach. No code is linked from it; our helper is a much simpler RTL-SDR-specific implementation. |
| 5 | [vkvita samples](https://github.com/DrDecki/vkvita) | `a20c565761ae8a90f96b5264f2b10865fcd83a60` | The LiveArea `template.xml` structure and asset dimensions (840x500 bg, 280x158 startup, 128x128 icon) were copied/adapted from its hello_triangle sample. Also used as reference for native-GXM and sce_sys packaging. No Vitashell/GXM code is linked from vkvita. |
| 6 | [vitaGL video_playback sample](https://github.com/Rinnegatamante/vitaGL/tree/0346b5fb3c2dbaef4cc8ab55073a4bf8dbdd2c9c/samples/video_playback) | `0346b5fb3c2dbaef4cc8ab55073a4bf8dbdd2c9c` | Minimal reference for the `sceAudioOutOpenPort` / `sceAudioOutOutput` call pattern. No vitaGL library or rendering code is used; the app uses native GXM through VitaGXM. |
| 7 | [font8x8](https://github.com/dhepper/font8x8) | bundled under `third_party/font8x8` | Vendored bitmap font used only by the archived gate0 probe; not used by the current live app. Public domain per its README. |

## 2. Hardware, firmware and platform references

| Source | What was taken from it |
|--------|-------------------------|
| Realtek RTL2832U datasheet Rev. 1.4 (PDF in repository) | Demodulator register blocks, test-mode/FIFO behavior, I2C repeater and sample-rate reconstruction. |
| Rafael Micro R820T datasheet (PDF in repository) | Tuner register model and PLL/calibration context. The upstream r82xx driver remains the compatibility reference. |
| [RTL-SDR Quick Start Guide](https://www.rtl-sdr.com/rtl-sdr-quick-start-guide/) and upstream rtl-sdr docs | Device endpoints, 8-bit unsigned IQ format, sample-rate limits and expected tuner families. |
| [Vita wiki: SceUsbd](https://wiki.henkaku.xyz/index.php?title=SceUsbd), [EHCI](https://wiki.henkaku.xyz/index.php?title=EHCI), [UDC](https://wiki.henkaku.xyz/index.php?title=UDC) | Host-controller context and the kernel SceUsbd path used by the helper. |
| [Vita wiki: SGX543](https://wiki.henkaku.xyz/index.php?title=SGX543), [SceDisplay](https://wiki.henkaku.xyz/index.php?title=SceDisplay), [Main Processor](https://wiki.henkaku.xyz/index.php?title=Main_Processor), [Memory budget](https://wiki.henkaku.xyz/index.php?title=Memory_budget) | Stock 333 MHz clock decision, 960x544 display facts and memory budgets. |
| [VitaSDK SceGxm docs](https://docs.vitasdk.org/group__SceGxm.html), [SceThreadmgrUser docs](https://docs.vitasdk.org/group__SceThreadmgrUser.html), [USB docs](https://docs.vitasdk.org/group__USB.html), [SceUsbdForDriver header](https://github.com/vitasdk/vita-headers/blob/master/include/psp2kern/usbd.h) | API contracts for rendering, threads, USB transfers and host-driver registration. |
| [Sony Vita hardware press specification](https://sonyinteractive.com/en/press-releases/playstationvita-launches--february-22-2012-in-the-united-states/) | Public hardware baseline for the feasibility budget. |

## 3. Evaluated / research-only (not linked into the current app)

These repositories were cloned read-only under `research/upstreams` during
feasibility and debugging. They are not part of the GitHub-ready build and
none of their code is compiled into the app:

- **psp2-tooling**, **DMR**, **CapUnlocker** — memory-growth/clock/debug
  possibilities were reviewed; none was adopted for the stable stock-333 build.
- **PSVshell** — used only during early clock experiments through its installed
  plugin/profile; the stable app does not use its code and 444/500 MHz is not
  supported.
- **vitaGL** (beyond the audio-call sample above) — evaluated as a renderer and
  rejected due to the `libshacccg.suprx` runtime compiler dependency.
- **vitaShaRK**, **libvf**, **libvile**, **vita4g-accessory-probe**,
  **VitaShell OTG PR #11**, **psp2-tooling** — reviewed for shader, USB host,
  or tooling ideas; no code incorporated.
- **rtl-sdr-ps-vita** — an existing fork found to be byte-identical to upstream
  rtl-sdr 2.0.3; not used as an additional source.
- **vita-agent-use / vita-agent-bridge v1.1** — the sibling bridge used for
  screenshots, installs, logs and input during development; not linked into the
  app. The bridge itself is MIT-licensed and lives outside this repository.

## 4. Project-owned code

Everything under `app/src`, `firmware/live`, `shared`, `tests` and `tools`
that is not listed above is original project code. Project-owned functions use
camelCase; third-party/vendored tuner and OS APIs retain their upstream names.
