# Gate 1 status — live USB ring to native-GXM spectrum

Date: 2026-12-23. This supersedes the recovery note in `GATE0_STATUS.md` for
the current installed application.

## What is now working on the PCH-2000

- **Live USB path:** user-mode app → on-demand kernel `rtlsdr_host.skprx` →
  SceUsbd host driver → RTL2832U bulk IN → kernel completed queue → shared
  user-memory ring → FFT → native-GXM UI.
- The helper accepted its user ring/control addresses through taiHEN module
  arguments (`pid`, 32-bit ring address, 64-slot ring, control address). The
  1,053,696-byte shared block uses 64 slots of 16 KiB plus 16-byte headers.
- The user app reads only the newest complete slot; the helper marks a slot
  invalid (`seq=0`) before rewriting, copies the 16 KiB payload, and writes
  the final `seq` last. The app copies the newest 4,096 bytes for a 2,048-point
  complex FFT and validates `seq` before/after.
- The helper copied completed buffers to a 16-entry kernel queue from the
  USB completion callback, resubmitted the USB request immediately, and a
  worker thread copied queued buffers to the user ring with
  `ksceKernelCopyToUserProc`. This keeps bulk scheduling out of user memory.
- **Continuous live ring:** the app log showed consecutive 30-frame windows
  with `published_seq` advancing by roughly 250 per second (`6429 → 6680`,
  `6680` observed) and `samples_seen == published_seq`; no gaps in sequence
  were observed in this read path. `live_reads` advanced one per frame (801 at
  the last sampled line).
- **Rendering:** native sceGxm through the vendored MIT VitaGXM 1.4 helper
  (pre-baked GXP shaders, no runtime `libshacccg` dependency, no OpenGL or
  Vulkan wrapper). One scene per frame.
- **Performance on hardware (33.3 ms cap):** 29.97 FPS steady, 1.0–1.2 ms of
  average frame submission work for demo/live test-mode, 36 GXM draws,
  ~5,300 vertices, 0.12 ms `end_scene`, zero display errors.
- **Memory observed:** after GXM init: free user 223,346,688 bytes, free CDRAM
  81,788,928 bytes, free phycont 26,214,400 bytes (the latter not re-read in
  last log); VitaGXM CDRAM pool 16,560 / 25,165,824 used, LPDDR pool 0 / 8 MiB.
  App allocated ~1.0 MiB shared ring + ~4 KiB control.
- **Controls tested:** D-pad up/down selects one of six tiles; left/right
  changes the value with a delta-time delay/repeat (`0.32 s` initial, then
  80 ms). Graph offset (+5 dB screenshot), bandwidth (2.048 → 1.500 MSPS),
  center frequency and selection were exercised in the synthetic build; the
  UI updated while staying at 29.97 FPS.

## Important caveats

- **RF is not live yet.** The helper currently leaves the RTL2832U in its
  8-bit test-counter mode. The screenshot labelled `USB HS - TEST PATTERN
  2.048 MSPS` is the FFT of that counter, not antenna RF. Spectrum shape
  (sawtooth harmonics) is expected for a counter.
- **Controls are not yet applied in LIVE mode.** With the test-mode helper,
  center frequency, bandwidth, gain and PPM only alter UI state; the helper
  still streams test mode at 2.048 MS/s. Applying them needs the R820T2/
  RTL2832U tuning RPC, which is the next implementation step.
- **Clock target remains unmet.** `scePowerSetArmClockFrequency(500)` still
  returns `0x802B0000`; app readback is 333 MHz CPU / 222 MHz GPU. 500 MHz was
  NOT active for these measurements. The installed `psvshell.skprx` profile
  path / kernel power API still needs to be exercised.
- **Sample-loss caveat:** independent counter-gap measurements from Gate 0
  found ~0.096% gaps with 12 buffered 16 KiB transfers (USB completion count
  was exact and error-free). The live ring does not repair lost device bytes;
  this remains a quality caveat for RF.
- **Helper lifecycle:** after the app exits, the loaded helper sees user-copy
  failure and stops publishing, but stays resident. Relaunching may require a
  reboot until helper re-arm/unload is implemented. Development used a reboot
  between helper revisions.
- **Controls/offset wording:** “Offset” is the vertical graph offset in dBFS.
  PPM correction is a separate tile. No LO-offset control is shown: upstream
  rtl-sdr 2.0.3 `rtlsdr_set_offset_tuning()` explicitly rejects R820T/R828D
  (returns -2); offering it for the R820T2 would be a fake control.
- Absolute power is uncalibrated: the UI labels dBFS relative and does not
  claim dBm.

## Build artifacts

- VPK: `dist/rtlsdr-vita-0.2.0.vpk`, SHA-256
  `d3770a9f46e3c001bc7eadb5eec50ba696488befbd6b53c371ba71e0841376eb`.
  Title ID `RTLV00002`.
- Helper: `dist/rtlsdr_host.skprx`, SHA-256
  `28b60c129eb9c2ee925a43d89d48c0bbd874a60f6c741c879fc5325aa6913b2a`.
- DPAD/demo screenshots: `captures/ui-demo-updated.png`,
  `captures/ui-demo-offset-plus5.png`, `captures/ui-demo-bandwidth-1p5.png`.
- Live test-mode screenshot: `captures/live-ring-first.png`.
- Live logs: `captures/live-ring-app2.log`, `captures/live-ring-host.log`.

## Next steps

1. Port/use upstream `tuner_r82xx.c` in user mode and add a shared-memory
   control-request loop so the helper performs RTL2832U vendor control
   transfers for tuning. Turn test mode off and initialize the R820T2 at a
   safe center frequency; verify real RF and SNR before calling RF live.
2. Apply center frequency, sample rate, gain, and PPM changes to hardware with
   coalescing; keep graph offset and squelch UI-only.
3. Get a verified 500/222 MHz CPU/GPU state (PSVshell profile or helper kernel
   power path) and repeat measurements.
4. Implement helper re-arm/unload and test app exit/relaunch, USB unplug/replug,
   and rate changes.
5. Exhaustive frame-rate/delta-time checks and NEON before/after benchmarks.

## Stability update after console recovery (2026-12-23, later)

The console had to be recovered through Safe Mode after a live test. The next
build crashed again before loading the USB helper: `app.log` ended in the
middle of the explicit clock-readback line, while the old `host.log` was
untouched. The build that had worked previously only called
`scePowerSetArmClockFrequency(500)` (returned `0x802B0000`, no change),
`scePowerSetBusClockFrequency(166)` and `scePowerSetGpuClockFrequency(222)`.
The crash build had changed those calls to 333/166/166. The correlation is
strong but not proof of a unique cause.

All calls to `scePowerSet*` were removed. The app now **only reads** clocks
for logging and leaves clock control to system/PSVshell. Do not add power
clock mutation back without a separately approved, tested path.

The stability-first live configuration is now:

- **1.024 MS/s** RTL2832U test mode (`rsamp_ratio = 0x07080000`).
- **6 × 16 KiB** bulk requests, **8** completed-queue slots, **32** user ring
  slots; shared block size `0x82000` bytes.
- **No explicit clock request** and **no GPU overclock request**.
- Scalar 2048-point FFT, same 30 FPS native-GXM UI; still 432 two-pixel
  spectrum columns. At 1.024 MS/s the effective span is ±0.512 MHz
  (1.024 MHz total), RBW = 500 Hz before display binning.

Measured after a clean AutoPlugin/Safe-Mode recovery boot:

- App ran continuously for ~40 s and remained responsive over the bridge.
- 29.97 FPS, submission work 1.09–1.15 ms, 36 GXM draws / 5,346 vertices,
  `end_scene_ms ~0.11`, 0 display errors.
- USB ring `published_seq` advanced 125 per 30-frame window (125 × 16 KiB/s =
  2,048,000 bytes/s = 1.024 MS/s × 2 bytes/sample); `samples_seen` matched
  `published_seq`; `live_reads` advanced by 30 per window (one per frame).
- Battery 84%, 30.35 °C at the latest check. Clock readback before helper load:
  CPU 333 MHz, GPU 41 MHz (idle), BUS 222 MHz, XBAR 111 MHz.
- Screenshot: `captures/clockfree-live-first.png`; logs:
  `captures/clockfree-live-app2.log`, `captures/clockfree-live-host.log`.

This is still **test-pattern transport**, not RF. Tuner port and control RPC
remain the next functional step. Keep new hardware runs incremental and keep
the helper unloaded (clean reboot) between experimental builds.
