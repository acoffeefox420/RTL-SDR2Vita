# RTL-SDR on PlayStation Vita — feasibility and architecture gate

Research date: **2026-12-23**. This records the sources read before any application
code was written, the working hardware model, and the decisions still needed from
the project owner. Measurements below are budgets or calculations, not hardware
results. No RTL-SDR data has been received on this Vita yet.

## Verdict

**Conditional go for a spectrum-analyzer MVP.**

The FFT, UI, memory and display work fits comfortably in a Cortex-A9 / SGX543MP4+
envelope. The uncertain part is not DSP or rendering: it is getting a high-speed,
sustained bulk stream from the RTL2832U through the Vita's USB host stack.
Mainstream VitaSDK USB examples are USB *device* code. Host-mode support exists,
but it is model-specific, partly undocumented and has not been demonstrated on
this console with an RTL-SDR.

The first build must therefore be a USB bring-up probe. The project is a no-go
for claiming working RF reception until that probe negotiates **high speed**,
reads the RTL2832U descriptors, and sustains test-mode bulk traffic at the chosen
sample rate without loss. If that fails, the fallback is a small kernel-side
SceUsbd host driver; if neither path enumerates the dongle, there is no honest
on-device path to the requested application.

## Provenance of the research

Upstream repositories were cloned read-only under `research/upstreams` at these
commits:

| Source | Commit | Date |
|---|---|---|
| osmocom/rtl-sdr 2.0.3 | `797f8143266d983c56d8f35d2d442527529dd8a5` | 2026-08-12 |
| vitasdk/vita-toolchain | `b91658c16525fde0f3ec1f86c7f5be97bc7d1be7` | 2026-12-13 |
| vitasdk/vita-headers | `c00157c2abd6dfa05c126e7f2f4efb29e8431ba6` | 2026-11-11 |
| Rinnegatamante/vitaGL | `0346b5fb3c2dbaef4cc8ab55073a4bf8dbdd2c9c` | 2026-12-18 |
| DrDecki/vkvita | `a20c565761ae8a90f96b5264f2b10865fcd83a60` | 2026-11-17 |
| Grarak/psp2-tooling | `a6100cf00d63e6a4c6afe198c541786bfbe7f1ce` | 2026-11-30 |
| shoui520/vita-agent-use | `9f2ef155d05a3b488fdf6e140696ab2bbbf84f7c` | 2026-11-25 |
| GrapheneCt/DMR | `e73f6149f4173f9840f773d28a5a103815c76ff0` | 2026-11-05 |
| GrapheneCt/CapUnlocker | `5698ad6d06ab1a694702db0fd6df3927de6b1df5` | 2021-11-16 |

Supplied manuals, reviewed in full by text extraction:

- [RTL2832U.PDF](../RTL2832U.PDF) — 53 PDF pages; title page Rev. 1.4, “for V4L”.
  SHA-256 `B09274DC19323FC3CF4C8E344004996F0F043584EA23247E28126ECA5092775B`.
- [R820T_datasheet-Non_R-20111130_unlocked.pdf](../R820T_datasheet-Non_R-20111130_unlocked.pdf)
  — 26 PDF pages; revision 1.2, dated 2011-11-30, preliminary/confidential.
  SHA-256 `D2FFA3316404A524CC74E42FC0E5446CC0447ED1EE4D546D03332182FBEF324F`.

## Working hardware model

### CPU and vector unit

- Four ARMv7-A little-endian **Cortex-A9 r2p10** cores (MIDR `0x412FC09A`),
  each with 32 KiB L1 instruction cache, 32 KiB L1 data cache, and a 2 MiB shared
  L2. Each core has a media processing engine supporting **NEONv1** and
  **VFPv3**. There is no ARMv8, 64-bit mode, NEONv2, or GPU compute.
- Source: [Vita wiki, Main Processor](https://wiki.henkaku.xyz/index.php?title=Main_Processor),
  [Kermit](https://wiki.henkaku.xyz/index.php?title=Kermit), and the
  [Sony product specification](https://sonyinteractive.com/en/press-releases/playstationvita-launches--february-22-2012-in-the-united-states/).
- Consequence: float32 NEON butterflies, windows and magnitude conversion are a
  good fit. Do not rely on double-precision SIMD. Keep working sets small enough
  to stay in the private 32 KiB caches; the FFT twiddle table is the largest
  repeatedly read structure.

### GPU and sceGxm

- Imagination **PowerVR SGX543MP4+**, four USSE cores, tile-based deferred
  rendering. GXM clips to 32×32 tiles and consumes GXP shader programs produced
  from Sony's Cg dialect. The display surface is 960×544 at nominally
  59.94 Hz. There is no compute shader stage and no Vulkan 1.1-class feature set.
- Sources: [Vita wiki, SGX543](https://wiki.henkaku.xyz/index.php?title=SGX543),
  [SceDisplay](https://wiki.henkaku.xyz/index.php?title=SceDisplay),
  [vkvita COVERAGE](https://github.com/DrDecki/vkvita/blob/main/docs/COVERAGE.md),
  [VitaSDK SceGxm API](https://docs.vitasdk.org/group__SceGxm.html).
- Consequence: compute the FFT on the CPUs, then submit simple 2D geometry in
  one GXM scene. Avoid offscreen passes, GPU readback, and multisampling unless
  a measurement shows they help. The GPU is not the likely bottleneck.

### Memory

- Physical map: 128 MiB CDRAM at `0x20000000` and 512 MiB DRAM at `0x40000000`
  on retail hardware. The game CDRAM budget is 112 MiB. DMR documents a 381 MiB
  maximum MAIN budget on 3.65 and is a kernel plugin; the application must ask
  for growth with `sceAppMgrGrowMemory`.
- We will allocate through VitaSDK memory-block APIs and budget against **381 MiB
  RAM / 112 MiB VMEM**, not raw physical addresses or the devkit's extra RAM.
- Planned footprint is small: about **5 MiB CDRAM** (two 960×544 RGBA8 display
  buffers = 3.98 MiB, a double-buffered vertex ring, font atlas, small textures)
  and **under 8 MiB MAIN** including the upstream-sized 15×16 KiB transfer set,
  FFT planes, thread stacks and logging. These are allocation targets and will
  be replaced by measured peaks. The app should leave >100 MiB VMEM and >370 MiB
  MAIN untouched and log that headroom. Any planned allocation above either cap
  is a build error, not a runtime warning.
- Sources: [Physical Memory](https://wiki.henkaku.xyz/index.php?title=Physical_Memory),
  [Memory budget](https://wiki.henkaku.xyz/index.php?title=Memory_budget),
  [DMR](https://github.com/GrapheneCt/DMR).

### Clocks and cores

- Defaults are 333 MHz CPU / 166 MHz GPU; the requested target is **500 MHz CPU /
  222 MHz GPU**, which is an **overclock the owner must apply**. It adds heat and
  can shorten hardware life. 444/166 with Wi-Fi and Bluetooth off conflicts with
  the Wi-Fi-based Vita bridge during remote testing; 333/166 remains compatible
  with the bridge if the overclock is not applied.
- CapUnlocker enables the fourth core for game applications. The previous port
  reports it already installed; we will log core availability at boot and must
  not assume all four until checked. The worker layout is main/GXM/input on core
  0, USB ingest on core 1, and two DSP workers on cores 2–3, with per-thread
  timing and per-core activity. If synchronization costs more than the work it
  splits, that will be measured and reported before changing the layout.
- Sources: [CapUnlocker](https://github.com/GrapheneCt/CapUnlocker), VitaSDK
  [`sceKernelGetThreadRunStatus`](https://docs.vitasdk.org/group__SceThreadmgrUser.html).

### USB host: the real gate

- The Vita SoC has OHCI/EHCI host blocks. PCH-1000 models have a proprietary
  multi-use connector plus an accessory port; PCH-2000 has micro-USB with an OTG
  ID pin. Host mode requires the right cable/ID wiring and power. The PCH-1000
  upper accessory port's VBUS is documented as 3.3 V: do not connect it to a 5 V
  USB device without a verified adapter.
- VitaSDK exposes a host-like `SceUsbd` user API (`sceUsbdInit`,
  `sceUsbdGetDeviceList`, `sceUsbdGetDescriptor`, `sceUsbdGetDeviceSpeed`,
  `sceUsbdOpenPipe`, `sceUsbdTransferData`) and a kernel host API including
  `ksceUsbdRegisterDriver`, `ksceUsbdHostStart`, `ksceUsbdOpenPipe`,
  `ksceUsbdControlTransfer` and `ksceUsbdBulkTransfer`. SceUsbServ has accessory
  activation calls. These APIs are sparsely documented; `sceUsbd` structs still
  contain fields named `unk*`.
- `libvile` demonstrates a real kernel-side host-driver pattern:
  `ksceUsbServMacSelect(2, 0)`, `ksceUsbdRegisterDriver`, probe by descriptor,
  open bulk pipes and async transfers. The VitaShell OTG patch (2025-11) changes
  SceUsbServ OTG power handling and loads the USB mass-storage kernel driver.
  A 2026 probe repository calls `sceUsbServAccessoryActivate` + `sceUsbdInit` in
  user mode, but explicitly does not prove electrical signaling or data flow.
- Sources: [EHCI](https://wiki.henkaku.xyz/index.php?title=EHCI),
  [UDC](https://wiki.henkaku.xyz/index.php?title=UDC),
  [SceUsbd](https://wiki.henkaku.xyz/index.php?title=SceUsbd),
  [VitaSDK USB docs](https://docs.vitasdk.org/group__USB.html),
  [SceUsbdForDriver header](https://github.com/vitasdk/vita-headers/blob/master/include/psp2kern/usbd.h),
  [libvile](https://github.com/isage/libvile),
  [VitaShell OTG PR #11](https://github.com/theheroGAC/VitaShell/pull/11),
  [vita4g-accessory-probe](https://github.com/albertogferrario/vita4g-accessory-probe).
- A repository named `acoffeefox420/rtl-sdr-ps-vita` was found. Its only commit
  is byte-identical to upstream rtl-sdr 2.0.3; it contains no Vita changes and
  is not evidence that a port works.

## What the two radio ICs require

The upstream driver, not the old datasheet, is the compatibility reference.

- **RTL2832U:** embeds a USB 2.0 HS interface with a control pipe and one data
  pipe configurable as bulk or isochronous; vendor requests read/write its
  registers (PDF pp. 42–44, §11). The RTL-SDR raw mode streams interleaved 8-bit
  unsigned I/Q from bulk IN endpoint `0x81`. Upstream rtl-sdr documents sample
  rates 0.225–0.300 MS/s and 0.9–3.2 MS/s, warning of loss above 2.4 MS/s.
- At 2.048 MS/s the stream is 4.096 MB/s (32.77 Mbit/s); at 2.4 MS/s it is
  4.8 MB/s (38.4 Mbit/s); at 3.2 MS/s it is 6.4 MB/s (51.2 Mbit/s). Those rates
  fit USB high-speed easily in theory. USB full speed (12 Mbit/s) gives at best
  ~1.5 MB/s raw, i.e. below 0.75 MS/s before overhead, so it cannot support the
  usable RTL-SDR range. Gate 0 must report `SCE_USBD_DEVICE_SPEED_HS`.
- **R820T:** I²C-controlled low-IF tuner; the supplied 2011 manual specifies
  42–1002 MHz, a 3.57 MHz DVB-T IF example (Table 4-1), a typical 16 MHz crystal,
  and <178 mA typical at 3.3 V. The manual is preliminary/confidential and must
  not be treated as proof of later R820T2/R860 silicon. Upstream `tuner_r82xx.c`
  covers the R820T/R828D family and drives the tuner through the RTL2832U's I²C
  repeater. RTL-SDR Blog V4 is different: R828D tuner, custom input switching,
  and driver detection; the generic quick-start advice does not apply unchanged.
- Power: the two raw ICs alone sum to roughly 0.3 A at 5 V before regulator
  losses (RTL2832U states 202 mA from 1.2 V and 7 mA from 3.3 V in its worst-case
  DVB-T row; R820T states 178–195 mA at 3.3 V). Plan to power the dongle from
  an externally powered OTG hub/cable, not the Vita rail. The RTL-SDR blog
  reports unstable operation and overheating when a dongle is underpowered or
  draws over 0.3 A. A faulty/high-current clone is a hardware fault, not
  something firmware should mask.
- Sources: supplied manuals, [rtl-sdr 2.0.3 source](https://github.com/osmocom/rtl-sdr/tree/797f8143266d983c56d8f35d2d442527529dd8a5),
  [RTL-SDR Quick Start Guide](https://www.rtl-sdr.com/rtl-sdr-quick-start-guide/).

## Proposed architecture (for approval)

**Transport, library, DSP and UI are separate; no single library owns the frame.**

1. **rtl-sdr Vita fork.** Start from upstream 2.0.3 (GPL-2.0-or-later) and keep
   its public `rtlsdr_*` API, RTL2832U register/init code, and `tuner_r82xx.c`.
   Replace only the libusb boundary with a small transport interface
   (enumerate, open/close, claim, control transfer, submit/cancel bulk, events).
   Keep the Windows/Linux libusb backend for host-side regression tests. Limit
   the first release to generic RTL2832U VID/PID `0bda:2832` and `0bda:2838` with
   R820T/R820T2/R860 or R828D, selected only after descriptor and I²C probing.
   Do not expose EEPROM writes in the UI.
2. **USB on Vita, in two attempted layers.**
   - *Preferred, lower risk:* use the VitaSDK user-mode SceUsbd host API. It
     avoids installing another kernel plugin. A minimal probe will first see
     whether host mode can be started for the connected port and whether the
     endpoint transfer API can queue enough async bulk requests.
   - *Fallback after evidence:* a small `rtlsdr_host.skprx` registered as an
     SceUsbd logical device driver, modelled only on the documented host driver
     API. It owns only enumeration, control transfers and the double-buffered
     bulk-IN ring; all DSP and UI stay in user mode. This requires a kernel
     install and reboot, so it is a separate approval point.
   Upstream's 15×16 KiB transfer geometry is the starting point, but the actual
   number, size and ownership of transfer buffers will follow measured callback
   latency and throughput. No raw EHCI register programming is proposed.
3. **DSP: CPU + NEON.** Unsigned I/Q → float32, remove DC mean, apply a Hann or
   Blackman-Harris window, run a radix-2 real/complex FFT, compute power in dB,
   and expose a small ring of latest windows. Start with 2048/4096-point FFT and
   snapshots at the display cadence; the sample clock is independent of the
   frame clock. Scalar and NEON versions must produce matching results within a
   stated tolerance; keep NEON only where before/after timing shows a win.
   The UI's “bandwidth” is the complex sample rate (RF span); report actual
   hardware rate and RBW = sample-rate / FFT-size. Changes to rate are applied
   on release, not on every touch sample, and flush the old-rate ring.
4. **UI: native sceGxm.** One 2D scene per frame: spectrum polyline/grid,
   threshold marker, and controls as colored quads plus bitmap text. A vertex
   shader maps pixel positions to clip space; a fragment shader passes color or
   samples the font atlas. Use deliberately: `highp` positions to keep pixel
   placement exact, `mediump` texture coordinates, `lowp` colors. Prefer
   pre-baked GXP shaders so runtime does not need `libshacccg.suprx`; if a
   development-only runtime compile is used, that is a build step, not a product
   dependency. No per-frame FBOs, GPU readbacks, or multisample targets.
5. **Audio is not in the first slice.** It is a spectrum analyzer; “squelch” is
   a measured channel-power threshold with a visual open/closed indicator. If
   FM/AM audio is added later, it is a separate DSP/audio-output design with
   measured audio-thread cost under 1 ms/frame. No audio claim is made now.

### Why not vitaGL or vkvita

- **vitaGL** was fetched and its current README/flags reviewed. It is an
  OpenGL-to-GXM wrapper for existing GL applications and requires a decrypted
  `libshacccg.suprx` for runtime shader compilation. This project has no OpenGL
  source, and the spectrum is naturally line/quad geometry. The wrapper adds a
  dependency and runtime shader-compiler path without buying a needed feature.
- **vkvita** was fetched; `COVERAGE.md`, `SHADERS.md` and `ARCHITECTURE.md` were
  read. It exposes a Vulkan-1.0-style subset with a 960×544 swapchain, no compute
  pipelines, one in-order queue, CPU-side copies for many operations and a stub
  for compute. It is GPL-3.0-or-later and is intended for projects already on
  Vulkan or SDL3's GPU API. This is not one.
- Native sceGxm therefore gives the least code and the smallest runtime surface.
  The optional MIT `VitaGXM` helper may be inspected for a pre-baked shader
  bank or a 2D batcher, but it is not needed to justify a wrapper dependency.

### “Togsvik” anti-aliasing

No “Togsvik” filter exists in the graphics literature. The likely intended term
is **Toksvig** anti-aliasing: it uses shortened filtered normal vectors as a
measure of normal variation and reduces specular sharpness to suppress sparkling
highlights on normal-mapped surfaces ([Toksvig, “Mipmapping Normal
Maps”](https://www.tandfonline.com/doi/abs/10.1080/2151237X.2005.10129203)).
This app has no shaded normal maps or specular BRDF, so it will not be added just
to satisfy the name. For the actual spectrum, a 1-pixel polyline or a vertical
coverage quad per bin is the tile-friendly control; if severe aliasing is seen,
measure a low-cost per-vertex vertical ramp before considering anything that
adds a render pass.

## Budgets before hardware measurement

Allocation plan (to be replaced by measured peaks):

| Area | Planned allocation | Limit |
|---|---:|---:|
| CDRAM display buffers (2×960×544 RGBA8) | 3.98 MiB | 112 MiB game CDRAM |
| Vertex ring, font atlas, small textures | ~1 MiB | shared with above |
| Raw USB transfer set (15×16 KiB) | 240 KiB | 381 MiB MAIN |
| FFT planes, windows, twiddles, spectrum snapshots | <0.5 MiB | shared with above |
| Code, libraries, stacks and logging | measured at boot | shared with above |

Frame work at the two proposed caps, assuming the user-applied 500 MHz CPU
clock. These are arithmetic checks, not measured promises:

| Quantity | 30 FPS | 60 FPS |
|---|---:|---:|
| Frame period | 33.33 ms | 16.67 ms |
| Core cycles per frame, one 500 MHz core | 16.67 M | 8.33 M |
| Total four-core cycles per frame | 66.67 M | 33.33 M |
| USB bytes/frame at 2.048 MS/s | 136.5 KiB | 68.3 KiB |
| USB bytes/frame at 2.4 MS/s | 160.0 KiB | 80.0 KiB |
| 4096-point complex FFT arithmetic (5N log₂N) | ~0.246 MFLOP/frame | same per frame |

A 4096-point FFT is about 0.25 MFLOP before windowing and magnitude work; even
one FFT per frame is only ~7.4 MFLOP/s at 30 FPS, negligible for four A9 cores.
NEON and cache effects still need measuring. Display work is a few thousand 2D
vertices and no full-screen multi-pass effects. This is why 30 FPS is the
conservative first target and 60 FPS is a plausible later lock, not yet a
promise. The display is 59.94 Hz; a 30 FPS cap must present each completed frame
once per two vblanks, and a 60 FPS cap uses every vblank.

## Gate 0: the first code, only after approval

1. Build a minimal native-GXM probe with the available VitaSDK 2026.08
   toolchain, package as VPK, install and launch through the existing bridge.
   Start with user-mode SceUsbd calls and log every result, including
   `sceUsbdInit`, device slots, descriptors, VIDs/PIDs, endpoint addresses and
   negotiated speed. No kernel plugin changes in this step.
2. Connect the actual dongle through the correct OTG/powered cable and repeat.
   An empty device list with an unrecognized cable is not failure; a missing
   host start or missing kernel driver is the likely diagnosis. Propose the
   smallest fix and wait for approval before any `*_KERNEL` change.
3. Use RTL2832U test mode (internal counter) to validate sustained bulk traffic
   at 1.024, 2.048 and 2.4 MS/s. Record bytes/s, transfer sizes/counts, callback
   gaps, overruns and battery/thermal status. Passing means HS plus stable
   throughput without hand-waving about “480 Mbps”.
4. Only then run upstream register/I²C init for RTL2832U + R820T, verify tuner
   detection, and build the single-window FFT view. Each change gets a bridge
   screenshot and a labelled log line; after that, widen tests to controls,
   tuning, drop/replug, rate changes and frame-rate independence.

## Tool and bridge status

| Tool | Status on this host | Fallback / decision |
|---|---|---|
| VitaSDK | Fetched current toolchain and header sources. A previously verified 2026.08 Windows SDK is present in the sibling project (GCC 15.2.0, `vita-elf-create`, `vita-make-fself`, `vita-pack-vpk`). WSL Ubuntu 24.04 has cmake/gcc. Build smoke test is part of Gate 0. | Use the known-working 2026.08 toolchain now; refresh from current sources if it fails or a new API is needed. |
| vitaGL | Fetched current source and README/issues reviewed; `libshacccg.suprx` is still a runtime prerequisite. | Not selected; no extra runtime compiler dependency. |
| vkvita | Fetched; COVERAGE, SHADERS, ARCHITECTURE read. GPL-3.0-or-later, experimental, 960×544 swapchain, no compute. | Not selected; no Vulkan/SDL3 GPU source API. |
| psp2-tooling | Fetched current source. Linux-only; retail-cp needs user-supplied decrypted DevKit 3.65 OS modules and alters the USB/debug path. Not runnable end-to-end here. | Use in-app timing/per-core counters and bridge captures first. If deeper PMU/Razor data is needed, run its Linux tools separately once those modules are made available. |
| vita-agent-use | Fetched current source. Its MCP/Python client expects a pairing config and `cryptography`; no configured install was found. | The sibling project's installed `vita-agent-bridge` v1.1 (MIT) is reachable. `status` returned OK; battery 98%, 30.10 °C, not charging; `ux0:` has ~75.5 GiB free. Its token was found locally and is not reproduced in this document. |
| DMR | Fetched source; not installed according to the prior port's README. Requires `*KERNEL` install and app call to `sceAppMgrGrowMemory`. | Budget against 381/112 and log growth failure without assuming DMR. Owner must install/approve the plugin for the 381 MiB target; this app should fit far below it either way. |
| CapUnlocker | Fetched source; prior port reports it installed and core 3 used. | Check at boot; run with available cores and report the fourth-core status rather than assuming it. |
| rtl-sdr upstream | Fetched 2.0.3; libusb calls, async transfer defaults, RTL2832U probe, r82xx tuner driver and sample-rate limits inspected. | Port the transport boundary, keep tuner/DSP-facing API and host-side tests. |

## Decisions needed before code

1. **Frame cap:** 30 FPS (recommended for bring-up) or 60 FPS? A single locked
   rate is required; 45 FPS is not an option.
2. **Hardware identity:** exact Vita model (PCH-1000 or PCH-2000) and exact
   RTL-SDR dongle/tuner (R820T, R820T2, R860, or R828D; any label/model number).
   The supplied R820T manual points to the R820T family but does not prove the
   silicon in the unit.
3. **USB cabling:** do you have a verified OTG adapter and an externally powered
   hub/cable for the dongle? Please do not use an unverified 3.3 V accessory-port
   cable to supply a 5 V dongle.
4. **Architecture:** approve the upstream-2.0.3 transport fork, native sceGxm
   renderer, NEON/CPU FFT, and user-mode-first / kernel-LDD-fallback USB plan.
5. **“Offset” meaning:** choose ppm frequency correction, LO offset tuning, or a
   display pan offset (I recommend exposing the first two as separately labelled
   controls and leaving display pan out of the MVP unless you want it).
6. **Owner-controlled setup:** confirm that you will apply 500/222 MHz yourself
   (heat/lifetime risk) or choose 333/166. Confirm whether you want DMR installed
   for the 381 MiB ceiling; the current MVP budget does not require it.

Once these are answered, the next deliverable is Gate 0 code and a Vita-side
probe log, not a premature claim of working SDR reception.
