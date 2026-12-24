# RF bring-up status — 2026-12-23

## Real R820T2/RF milestone reached

The first successful RF live boot on the PCH-2000 produced:

- `taiLoadStartKernelModule` helper load success;
- 1.024 MS/s RTL2832U test-mode helper start;
- a **serialized** control session over the shared-memory RPC;
- R820T2 chip-ID read `0x69`, upstream `r82xx_init`, gain selection and
  `r82xx_set_freq(100000000)` all returned 0;
- helper log: `stream paused inflight=0` then `stream resumed rc=0x00000000`;
- app log: `init rc=0x00000000 center=100000000 ppm=0`, `rf_live=1`;
- 30 FPS cap steady at **29.97 FPS**, about **1.11 ms** frame submission work,
  36 GXM draws, zero display errors;
- live ring continued after resume (`published_seq` 671 → 797 in the sampled
  log windows), battery 82%, 30.49 °C.

The screenshot `captures/rf-first.png` shows a real broadband noise floor
around −55 dBFS with a central tune/LO spike, no longer the RTL2832U
test-counter comb. The label reads `R820T2 100.000 MHZ - RF LIVE`.
This proves the tuner is initialized and ADC data is flowing; it does not by
itself prove reception of a particular broadcast station (the central spike
may be LO/DC).

## Failed path before the successful RF boot

The first tuner attempt sent an RTL2832U demod control transfer while six bulk
requests were active. It returned `0x80240003`. The helper worker stopped
publishing ring samples but the app and Wi-Fi stayed responsive. A reboot
cleared it.

The fix was to serialize control and bulk transfers:

- RPC op `PAUSE_STREAM`: stop resubmitting bulk, wait until `inflight == 0`;
- run all control transfers (tuner init/retune) while no bulk request is
  active;
- RPC op `RESUME_STREAM`: submit the six 16 KiB bulk requests again.

No console crash occurred for that failure.

## Console crash after switching apps while RF was streaming

After the successful RF run, the next build (center/gain/PPM controls wired)
was uploaded, then `launch VITASHELL force` was issued while the RF stream was
still active. The bridge connection reset and the console became unreachable
on Wi-Fi for more than two minutes. The previous recovery needed a manual
recovery-menu boot, so hardware work stopped.

**Operational rule:** never switch apps (including launching VitaShell) while
the live helper is streaming. Always reboot to the LiveArea first; wait for
bridge status; then launch VitaShell to install; then launch the app from a
clean boot. Do not use force-launch while a helper is loaded/active.

## Clean-stop work added after the crash (not yet hardware-tested)

- Shared RPC op `STOP_STREAM`.
- The helper stops bulk submission, waits for `inflight == 0`, exits its
  worker and unregisters the SceUsbd driver; host/USB mode is restored to the
  client (`ksceUsbServMacSelect(2, 1)`).
- The app calls this RPC at its normal `out:` cleanup path (including Start
  exit) and then waits 100 ms before exiting.
- The helper also attempts driver unregister / host-mode restore after a
  ring user-copy failure, to reduce the chance of a stuck host-controller
  state if the process dies.
- The latest source also preserves the R820T shadow registers during runtime
  PPM correction (only the crystal reference is updated); this has not been
  exercised on hardware.

## Current state of files and console

- Console: **unreachable on Wi-Fi at last check**; awaiting manual recovery.
  No further network probes or launches are being made.
- Installed app on console (before the crash): serialized-RPC RF-live build,
  built as 73,903 bytes, SHA-256
  `42540662d7a80ca977c7393c0b7a9e98db897dc6221655699ce4e84c4d589b14`.
  It initializes the R820T2 and shows the 100 MHz RF noise floor, but does not
  yet have live control wiring or the clean-stop RPC.
- Staged VPK on console: 74,419-byte build with live control wiring, SHA-256
  `dc45e422f79c06e7a8b7a639de851cd7c5a991cef4324353f61beb6100b5423b`;
  upload completed but installation did not run.
- Latest local build (includes control wiring, clean-stop, PPM fix):
  `dist/rtlsdr-vita-0.2.0.vpk`, 74,799 bytes, SHA-256
  `006cfa579de26452c1f84a98a855c6371d104a53824cf698deadf4cd447d294b`.
  Latest helper: `dist/rtlsdr_host.skprx`, SHA-256
  `2acee8a80936670bece9210e5152e7f6da94a8c4798a6149b363604aa9f6b398`.
  These are built only; they have not been installed or verified on hardware.

## Remaining work

1. Recover/reconnect console; install latest build only from a clean boot
   (reboot → VitaShell install → reboot or direct launch, never force-switch
   while the stream is active).
2. Hardware-test center frequency change (e.g. 100.0 → 100.3 MHz), manual gain
   and PPM via debounced apply; verify ring resumes and FPS returns to 29.97.
3. Hardware-test the new clean-stop RPC and normal Start exit.
4. Capture a real broadcast signal or known-symbol RF evidence (not merely
   noise + central spike).
5. Clock target 500/222 MHz remains unresolved; keep system clock read-only for
   stability. The locked 500/222 requirement is not met.
6. NEON before/after, sample-gap quality, unplug/replug recovery.

## 2026-12-23 later: center tuning verified, manual gain crash

After the user recovered the bridge and a clean boot, the 74,799-byte build
(clean-stop + live controls + PPM fix) was installed from a clean boot and
launched. On this fresh boot it again initialized the R820T2 successfully at
100 MHz, `rf_live=1`.

### Center tuning is now hardware-verified

- Three right presses on the selected CENTER field produced two debounced
  applies: 100.0 → 100.1 MHz and 100.1 → 100.3 MHz. Both returned
  `rc=0x00000000` in 101–103 ms.
- Back at 100.3 MHz the screen showed a broad elevated band left of center
  (roughly 99.9–100.15 MHz). It disappeared at 100.1 MHz on one capture, then
  a weaker central bump appeared at 100.1 on a later capture. This is
  consistent with real received RF changing with frequency, but is NOT yet
  proof of a named broadcast station.
- Each 100 ms tune blocked the main thread for one window: that 30-frame
  window measured **27.66 FPS**, then every subsequent window returned to
  29.97 FPS. Steady-state 30 FPS remains verified; the transient is real and
  needs an asynchronous tuner worker for truly glitch-free interaction.
- Screenshots: `captures/rf-100p3.png`, `captures/rf-100p1-signal.png`,
  `captures/rf-100p3-again.png`, `captures/rf-100p1-again.png`.

### Manual gain attempt produced another reset

After selecting the GAIN tile and pressing right once (AUTO → 0.0 dB),
`host.log` recorded `stream paused inflight=0` for the gain RPC but never a
resume. The bridge timed out, and the shell PID changed: the console had
auto-rebooted to the LiveArea. No manual gain apply logged a result.

The console was responsive after that auto-reboot, but a relaunch of the app
loaded the helper, published several buffers, paused for R820T2 init, then
the app exited during init (`user copy failed`). The helper's new cleanup did
run (`driver unregistered and client mode restored`) and the system stayed
up. This suggests the post-crash warm-boot USB state is not equivalent to a
full power cycle.

**Status:** hardware tests stopped. A full power cycle/recovery boot is
needed before any further RF test. Do not attempt manual gain or further
control tests on the warm-rebooted state. The clean-stop path (STOP_STREAM)
has still not been exercised end-to-end on hardware because the normal-exit
test was prevented by the init failure after the auto-reboot.

### Stability rules to follow from here

- One change domain at a time, logged result before the next.
- After any crash/reset, full power cycle before attempting RF again.
- Do not force-launch another app while the helper stream is active.
- Do not treat an auto-reboot as a clean USB-controller state.
- Disable manual gain at runtime until the crash is understood; keep AUTO
  gain for RF use. Center tuning is usable, with the 100 ms transient.

The source was updated accordingly after this test: while `rf_live` is active,
manual gain and PPM adjustments are reverted to their previous values, only
CENTER is forwarded to the tuner, and the sample-rate tile remains locked to
1.024 MS/s. Graph offset and squelch remain UI-only and safe. Local safety
latest local build: 74,429 bytes, SHA-256
`ba3e723173ea9392b008a079ae3f1badf41045f0ce7df4cdd90eba766600f32e`.
It is **not installed** on the console. The installed build still has manual
gain wired in; do not change the GAIN or PPM tiles in the currently installed
app.

The local safety build also fixes a misleading fallback observed after the
warm-reboot launch failure: when `live_mode` is active but no ring slot is
available, the graph now uses a blank/floor spectrum instead of drawing the
synthetic three-tone demo under a LIVE label.

## Later: bridge cold reset worked, clean-stop cleanup caused another hang

A bridge-initiated cold reset (after the helper had already unregistered and
returned to client mode) produced a clean-enough state. The 74,429-byte safety
build was installed and initialized the R820T2 successfully at 100 MHz
again (`rf_live=1`, steady 29.97 FPS).

Pressing START produced a genuine clean application exit:

- app log: `frames=404`, `clean stop request rc=0x00000000`, then the app
  returned to the LiveArea with the same shell PID.
- immediately after, the console was still responsive over the bridge.
- however, the console then became unreachable for >80 s and did not return.

The helper's stop handler had also called `ksceUsbdUnregisterDriver()` and
`ksceUsbServMacSelect(2, 1)` after replying to the stop RPC (and after
unregister, the worker logs `driver unregistered and client mode restored`).
This is the likely trigger; a similar concern is documented in the UAC host
reference (closing/unwinding SceUsbd objects can take the kernel down).

That unregister/host-restore cleanup was removed from the worker. A normal
stop now only sets `g_stop_requested`, waits for zero inflight transfers and
exits the worker. The helper and its SceUsbd driver stay resident, and the
console must be rebooted before reloading the app. `module_stop` still has the
unregister calls, but the app never invokes module stop.

Latest local rollback build (not installed):

- `dist/rtlsdr-vita-0.2.0.vpk`: 74,442 bytes, SHA-256
  `67002143b14d9df436f55e092aa044a3badaff3b47c7ccdcf880495c6cd4ea85`.
- `dist/rtlsdr_host.skprx`: SHA-256
  `b0449e0599929ad34c250771db7450c1932d6e941de0285122fc69be88613d3a`.

Do not claim the clean exit is safe until this rollback is tested after a
full recovery. The installed app on the console is the 74,429-byte safety
build and has the unsafe unregister path.

## Async tuner worker (built offline, not hardware-tested)

The 100 ms synchronous center-tune call was measured as one 27.66 FPS window.
To remove that render-thread block, main now posts center targets to a small
worker thread; the worker is the only runtime caller of `sdr_vita_tune()`.
Main keeps the previous valid spectrum on screen while the helper's stream is
paused and labels the screen `TUNE`, then returns to LIVE when new samples
arrive. Results are logged by main after the worker hands them back; the
worker does no file logging itself. Exit sets a quit flag and joins the
worker before sending the stop-stream RPC.

Latest local build: `dist/rtlsdr-vita-0.2.0.vpk`, 75,226 bytes, SHA-256
`85a2e26c4bc477b5f27849fde6987b6b19bfe6472acfcfd7885657af14a36d24`.
Helper: SHA-256 `b0449e0599929ad34c250771db7450c1932d6e941de0285122fc69be88613d3a`.
Neither is installed. Hardware testing is still blocked on console recovery.

### Async worker launched after recovery and crashed — reverted

After the user recovered the console (new shell PID), the 75,226-byte async
build and its helper were installed from the recovery boot and launched. The
bridge stayed silent after launch; the console became unreachable. No app or
host log could be read after this launch. This is the first change between the
last working safety launch and this crash: the newly added tuner worker.

The async tuner worker was fully reverted from main.c and the extra
SceKernelThreadMgr link removed. Rebuilt local rollback (synchronous
center-only tuning, manual gain/PPM/sample-rate locked, blank no-stream
display, helper worker does not unregister its driver):

- VPK: 74,471 bytes, SHA-256
  `1bd80eaeaa60c609cabf6398d9625c4405eb23f0a2e961323d483342673887f0`.
- helper: SHA-256
  `b0449e0599929ad34c250771db7450c1932d6e941de0285122fc69be88613d3a`.

These are not installed. The console currently has the async build installed;
do not launch it. After recovery, reinstall the rollback build before any RF
test. The synchronous 100 ms tune will still cause the one-window 27.66 FPS
dip; do not add a thread again without a separately reviewed, incremental
hardware test.

## Later: normal exit is unsafe; the working build now refuses START in live mode

The console auto-recovered after the async-build crash. From that fresh boot
the synchronous rollback (74,471 bytes) was installed and initialized the
R820T2 successfully again: `init rc=0`, `rf_live=1`, steady 29.97 FPS.

Pressing START then produced the same failure even though the helper no
longer unregisters its driver or changes USB mode:

- app log: `frames=352`, `clean exit`, `clean stop request rc=0x00000000`;
- the app returned to the LiveArea and the console stayed responsive for about
  six seconds, including successful log reads;
- then the bridge connection reset and the console became unreachable.

So the driver-unregister call was not the sole cause. The common factor in the
app-switch crash and the normal-exit hang is **leaving the user app after the
kernel SceUsbd helper has been used**. It remains unsafe to exit the app or
switch apps while/after streaming.

The console auto-recovered again. A guarded build was installed and launched:

- while `g_live_mode` is active, START is ignored; a one-time log records the
  reason, and the footer reads `REBOOT CONSOLE TO CLOSE` in LIVE/TUNE mode;
- START still exits normally in the synthetic DEMO mode (no helper used);
- this guard build uses the synchronous center-only RF path (no async tuner
  worker, helper stops without unregistering).

Hardware verification of the guard:

- launch: R820T2 init `rc=0`, `rf_live=1`, steady 29.97 FPS;
- after pressing START: same app PID remained foreground, status stayed
  healthy, app log contained `normal exit disabled in live mode ... START
  ignored`, and the subsequent frames continued at 29.97 FPS;
- seven seconds later the console was still responsive, battery 78%, 30.46 °C;
- screenshot: `captures/guard-rf-live.png`.

**Installed working build:** 74,507 bytes, SHA-256
`85274dc9ba91d8db89507ef9a07ebae6397593bc252f817dae0b22fc138f5741`.
Helper unchanged: SHA-256
`b0449e0599929ad34c250771db7450c1932d6e941de0285122fc69be88613d3a`.

To close the app, reboot the console (power cycle, or the bridge's reboot
command when available). Do not use the PS/home app switcher or START.

## Honest completion state

Verified on hardware: native-GXM FFT UI, 30 FPS cap at steady state, on-demand
USB host helper, 1.024 MS/s ring, R820T2 init, center-frequency tuning
(synchronous 100 ms, one window at 27.66 FPS), real RF noise-floor spectrum.

Not verified / not met: 500/222 MHz clocks (never achieved; clocks read-only
333/CPU and low GPU at idle), manual gain and PPM at runtime (UI-locked in
the live build; manual gain preceded a reset), bandwidth changes (locked at
1.024 MS/s), a confirmed broadcast signal, normal in-app exit (deliberately
disabled), unplug/replug, repeat-launch without reboot, NEON benchmark.
Therefore the objective is not complete.

## Clock-target experiments: PSVshell 500/222 breaks live USB

Installed PSVshell profiles are 28 bytes:

```
char   ver[8]           "PSVS0100"
uint8 mode[4]           per-device: 0 default, 1 manual
int    manual_freq[4]   CPU, GPU-ES4, BUS, GXBAR
```

The existing `main` profile has `mode={1,1,0,0}` and
`manual_freq={500,222,222,166}`. Copying that 28-byte file to
`ur0:data/PSVshell/profiles/RTLV00002` (title profile) made PSVshell apply
the requested clocks at app startup, with **no clock-setting calls in our app**.
Hardware evidence (`captures/clock-profile-app.log`):

- readback `arm=500 gpu=222 bus=222 xbar=111`;
- UI steady 29.97 FPS, submission work **0.67 ms** (vs ~1.05 ms at stock);
- but live USB was not functional:
  - run 1: tuner init returned 0, `rf_live=1`, ring stopped at
    `published_seq=14` after the tuner pause/resume (6 completions before init,
    none after resume); helper logged `resumed rc=0`;
  - run 2: tuner init returned `0x80240003` at the first control transfer
    after pause; ring stopped at `published_seq=6`, `rf_live=0`.

A diagnostic **444/222** profile (`captures/clock444-app.log`) behaved the
same: readback 444/222, 29.97 FPS, 0.79 ms work, init rc=0, ring stopped at
seq 14 after pause/resume.

A paused-first helper variant was built to avoid the first pause/resume: the
helper armed with `g_paused=1` and submitted no bulk transfers until the app's
first RESUME after tuner init (`host.log` line `USB helper armed paused`). At
500/222 this did not get through tuner init: helper accepted the pause RPC then
stopped; app was unresponsive; log ended after helper load. The experiment was
reverted.

**Conclusion so far:** CPU overclock above stock 333 MHz (PSVshell 444 or 500)
destabilizes this SceUsbd host path — control transfers after the pause return
`0x80240003`, or bulk completion simply stops after resume. 500/222 MHz is not
achievable with the current helper architecture. This is a concrete conflict
with the approved target for the user to decide on (e.g. accept 333 MHz for RF,
or review an alternative transport/clock strategy).

Restoration:

- PSVshell title profile overwritten with all-default modes:
  `PSVS0100`, `mode={0,0,0,0}`, `manual_freq={333,222,222,111}`;
  readback after reboot was `arm=333 gpu=41 bus=222 xbar=111`.
- That run still failed tuner init with `0x80240003` after the preceding
  overclock attempts, showing the warm-boot host state can remain flaky; a
  full power cycle is recommended before the next RF launch.
- The paused-first helper change was reverted; rebuilt guard build (same
  behavior as the hardware-verified stock guard) is 74,507 bytes, SHA-256
  `a903b534fca8e5cf756f4f85779a821e3b82129f5f8aeb8d2c50be5d804c5bea`
  (VPK hash differs from the earlier build only because of archive metadata;
  helper SHA-256 is identical `b0449e05…`). It was installed from a clean
  LiveArea after restoring the default-mode profile; it was not launched again
  after this final reinstall.

## User correction and spectrum smoothing (later)

**Correction from direct user testing:** the PS button exits the app normally
without crashing the console. The earlier statements that leaving the app
after using the helper is inherently unsafe, and that the console must be
rebooted to close the app, were wrong. The hangs we observed were with our
bridge-driven `START`/cleanup path (which called a stop RPC and then vgxm
shutdown); they do not apply to the normal PS-button system exit. The UI
footer now reads `PS BUTTON: EXIT`; START is still ignored in live mode only to
avoid the path that hung under bridge testing. The docs no longer require a
reboot to exit the app (rebooting may still be needed to reload a fresh helper
after an exit).

**User feedback:** the RF spectrum was shifting too fast and peaks appeared/
vanished frame to frame. Cause: the old display took the single strongest FFT
bin in each of 432 columns from a fresh single-shot FFT each frame, with no
temporal smoothing.

Changes:

- column power is now the **average power of its 4–5 FFT bins** instead of the
  maximum;
- asymmetric temporal smoothing on displayed columns: rise alpha 0.35, fall
  alpha 0.10 at 30 FPS (signals rise in a few frames and decay over ~10
  frames);
- `peak_db`/`mean_db` stay raw values for calibration tests; the UI squelch
  indicator uses the smoothed visible columns;
- 2 dB squelch hysteresis avoids OPEN/CLOSED toggling on threshold noise.

Host DSP tests passed after the change (`DSP HOST TESTS PASSED`). Hardware
confirmation of the smoothing build (74,655 bytes, SHA-256
`a582e7521d959a2ba7bc8fc63ac2f81eccac1803d62400fe0e72754ce14f4d4e`) at stock
clocks: `rf_live=1`, ring advancing 669→794→920 over three logged windows,
29.97 FPS, work 1.04–1.06 ms. Two screenshots 0.7 s apart
(`captures/smoothing-frame1.png`, `captures/smoothing-frame2.png`) show an
almost identical noise floor with a stable central peak; the old build showed
large random peaks in every screenshot.

The added 2 dB squelch hysteresis is in the newest build (74,661 bytes,
SHA-256
`3d160ced38b7313a80e752ca46a1f82ff5554c76e8a2b8d60caf2d8eb7bdb434`), which
was installed. Its first warm-boot launch stalled at `published_seq=15` and a
single reboot then failed tuner init with `-1001` (RPC timeout) at stock
333/41 clocks after the preceding 444/500 overclock experiments. That is the
same warm-boot SceUsbd flakiness seen earlier; a full power cycle is needed
before reading that as a smoothing-build failure. The DSP smoothing itself was
already verified live on the immediately preceding 74,655 build.

## User decision: stock 333 MHz path only (final clock policy)

The user confirmed: “keep the stock 333MHz path then. 444 and 500 are not
needed.” The goal objective was edited to stock 333 MHz and the 500/222 MHz
overclock requirement was removed. Do not spend further time on CPU
overclocking or PSVshell tuning.

PSVshell cleanup:

- `ur0:data/PSVshell/profiles/RTLV00002` now contains all-default modes:
  `PSVS0100`, `mode={0,0,0,0}`, `manual_freq={333,222,222,111}` (read back).
- App clock readback after the final reboot: `arm=333 gpu=41 bus=222 xbar=111`.
- No clock-setting calls are present in the app.

After all the clock experiments, two more stock-clock bridge reboots still
gave tuner init `rc=0x80240003` after pause (app remained responsive, falling
back to a blank no-stream display). This is the same warm-boot SceUsbd
flakiness; a full power cycle is required before another RF launch. The
smoothed+hysteresis build (74,661 bytes, `3d160ced…`) is installed and its
DSP behavior was already verified live in the preceding 74,655-byte build.

## Round-7 retry at stock 333 (software reboot only)

The console was still on the same warm boot after the clock experiments, so
one more bridge reboot was attempted with the PSVshell title profile left at
all-default modes. Result after launching the installed 74,661 build:

- clock readback remained stock (`333/41/222/111` in the previous identical
  boot; no overclock profile is active);
- R820T2 init returned success and `rf_live=1`, FPS 29.97, work 1.00–1.01 ms;
- the live ring still stopped at `published_seq=20`, `live_reads=1`.

So software reboot does not restore the SceUsbd host path after the clock
experiments. A physical power cycle is required. No further bridge reboot or
launch was attempted after this result.

## Power cycle did not clear it; reliable test-pattern rollback

The user physically power-cycled both the console and the RTL-SDR. The
installed 74,661-byte smoothing+hysteresis build was launched from the fresh
boot (new shell PID 0x11945) and still failed R820T2 init with
`0x80240003`; ring stopped at `published_seq=6`. So the failure was not just
warm-boot residue.

Two rollback attempts followed:

1. **Paused-first helper at stock**: helper armed with `g_paused=1` and no
   bulk requests, processed the pause RPC, R820T2 init succeeded and the
   resume RPC returned 0. The ring then stopped at `published_seq=12`.
   Control-before-bulk did not fix the post-resume stream stall.
2. **Pure Gate-1 baseline, no tuner RPC at all** (current installed state):
   helper does baseband init and immediately submits the 6 x 16 KiB test-mode
   bulk stream; app compiled with `RTLV_TEST_PATTERN_BASELINE=1` skips
   `sdr_vita_init_rf` and all pause/resume RPCs.

Baseline hardware result (stock clock readback 333/41/222/111):

- ring advancing normally: `published_seq` 711 -> 836 -> 961 over consecutive
  logged windows;
- 29.97 FPS, frame submission 1.06-1.11 ms, no display errors;
- battery 73%, 30.26 C;
- screenshot `captures/baseline-fallback.png`: UI correctly labelled
  `USB HS - TEST PATTERN 1.024 MSPS`.

The test-pattern SceUsbd host path is therefore reliable again. The tuner/RF
path is **not** restored: any pause/resume of active bulk (or resuming the
first bulk after a control session) leaves the stream stalled in this state.
A future RF path must avoid that transition (e.g. helper-side tuner setup or
reopening the bulk pipe on resume), or the tuner feature stays disabled.

Installed baseline artifacts:

- VPK `dist/rtlsdr-vita-0.2.0.vpk`: 67,346 bytes, SHA-256
  `a2e3345ac68c71a12c0d199bd1e55b786308d2aee3477c45ad1ede8165e2feaf`.
- helper `dist/rtlsdr_host.skprx`: 9,214 bytes, SHA-256
  `865ffbecf207e002e45a22470e7a2ba1c66d0e08e2d4e36de2af034a990cf367`.
- app build uses the same smoothing + squelch hysteresis + PS-button footer;
  tuner control code is still present in source but bypassed by
  `RTLV_TEST_PATTERN_BASELINE 1` in main.c.

## Round-9 fix: start_stream flag handshake restores live RF at stock 333

After the power cycle, the old tuner build still failed R820T2 init with
`0x80240003`. The test-pattern baseline confirmed the basic SceUsbd ring was
reliable. The working fix was to stop using the pause/resume RPC state
transition for the initial stream start:

1. Helper runs RTL2832U baseband init, then arms with `g_stream_on=0`,
   `g_paused=1` and **no bulk requests**.
2. App waits for the helper ready state, calls `stream_pause` (idempotent),
   then initializes the R820T2 through all the control RPCs.
3. On success, app sets a plain shared-memory `start_stream` flag (in
   `RtlvControl`, no RPC) instead of calling the RESUME RPC.
4. Helper's paused poll loop sees the flag, clears it, sets paused=0 and calls
   its first `submit_initial_bulk()`. Normal completions resume from there.

Result on fresh power-cycled console, stock clocks
(`arm=333 gpu=41 bus=222 xbar=111`):

- R820T2 init `rc=0x00000000`, center 100 MHz, ppm 0, `rf_live=1`;
- ring continuously advancing: `published_seq` 914 → 1039 → 1164 in three
  consecutive logged windows (`samples_seen == published_seq`);
- 29.97 FPS, frame work 1.06–1.12 ms, zero display errors;
- two screenshots 0.8 s apart (`captures/startflag-rf-live.png`,
  `captures/startflag-rf-live2.png`) show a smoothed noise floor and the same
  `SQUELCH OPEN` state (hysteresis working);
- battery 72%, temp 30.25 °C.

Installed working RF build:

- VPK: 75,001 bytes, SHA-256
  `efc74f13b3d5177bbd5aae83034d37a8516beab0f20f2b7fe3d543efec79eb9b`.
- helper: 9,524 bytes, SHA-256
  `074a62108985b96bf375105b53b975384529d277464f20602da738f6c8b0d648`.

This build is RF-live at 100 MHz with AUTO gain and PPM 0. **Runtime center
retune is still on the old pause/resume RPC and has not been validated in
this build** — the start-flag conversion should be applied to
`sdr_vita_tune()` before pressing left/right on CENTER. Manual gain, PPM and
bandwidth remain locked.

## Round-10: runtime center retune converted to start-flag handshake

`sdr_vita_tune()`, `sdr_vita_set_gain()` and `sdr_vita_set_ppm()` now use a
new `stream_request_start()` that sets the shared `start_stream` flag after
the control transfers, instead of issuing the RESUME RPC. The helper's
paused loop performs the first bulk submit after the flag. (`set_gain` and
`set_ppm` remain UI-locked in the app for now.)

Hardware result after a new build (VPK 75,019 bytes, SHA-256
`3857a6270f35b44f00f79b163b2f4e6c06ec7ed767eba24cb6e77d593a082497`;
same helper `074a...`):

- startup start-flag handshake: RF live, ring 788 -> 913, 29.97 FPS;
- after sending one bridge `press right` on CENTER, five tune events were
  logged: 100.0 -> 99.9 -> 99.1 -> 99.2 -> 99.3 -> 99.4 MHz. This
  input-repeat anomaly (not replicated with prior builds) needs review; the
  exact cause was not established. Each step came from the normal debounced
  `sdr_vita_tune()` path;
- all five R820T2 tune calls returned `rc=0` in 93-99 ms;
- after every retune the helper logged `start_stream flag ... first bulk
  submit rc=0x00000000` and the ring resumed: 1556 -> 1686 -> 1811 -> 1936;
- one 30-frame window measured 27.66 FPS during the 93-99 ms synchronous
  tune, then 29.97 FPS returned; smoothing/hysteresis UI stayed live.

So the runtime center-frequency control is functional again on the start-flag
path. Manual gain, PPM and bandwidth are still UI-locked and not verified on
this build.

### Later observation: tuning input repeated; RTL-SDR re-enumerated

After the runtime retune test, with no further button commands from the
bridge, `hw_applies` continued from 5 to **23** and the center moved through
99.9 -> 99.1 -> 99.2 -> 99.3 -> 99.4 -> 99.2 -> ... -> 98.3 MHz. Each event
was still a normal debounced `sdr_vita_tune()` with rc=0. The exact cause of
the repeated/alternating adjustments was not established (possible held input
or repeat-timer interaction while the main thread blocks in tune).

Then the helper log showed:

- an additional pause/start-flag cycle at the end;
- `stream stopped intentionally`;
- a new device attach: **device 00020003**, new bulk pipe 0x20006 (the earlier
  device was 00020001, pipe 0x20002).

So the RTL-SDR detached and re-enumerated after the rapid tuning burst. The
worker loop had exited on detach, and host_attach on the new device did not
restart it, leaving the ring stopped at `published_seq=13265`. The app stayed
responsive at 29.97 FPS with `rf_live=1` stale.

This may be a USB power/brown-out observation or a device reset caused by the
rapid tuning burst; it is not explained by the FFT. Remaining work: rate-limit
or fix the repeat input path, make the helper survive device re-enumeration,
and verify manual gain/PPM/bandwidth (still locked).

## Round-11 correction: repeated tuning was a stuck bridge-injected button

An input-instrumented build (75,188 bytes, SHA-256
`0ab7a36d6196c5160d6e391d98fd2b806ec38117610b28eb3255a59f54288f36`,
helper unchanged) logged each raw controller value whenever CENTER changed.
After one bridge `press right`:

- initially exactly one input edge: `buttons=0x20`, center 100.1 MHz, one
  tune rc=0;
- then, with no further bridge input, the injected button remained active:
  more input edges arrived with `buttons=0x20` (RIGHT) and later
  `buttons=0x80` (LEFT), reaching 23 input edges / 15 tunes and center
  98.3 MHz. The app was obeying real held inputs (its normal auto-repeat),
  not inventing tuner calls;
- a raw bridge `hold 0 100` zero-mask release stopped the events immediately
  (input/tune counts stayed at 23/15 for >3 s). The ring continued advancing
  (12256 -> 12381) at 29.97 FPS. This run had only device id 00020001 and
  zero idle-diagnostics, so the earlier re-enumeration did not recur.

Conclusion: the earlier “input repeat anomaly” was a test-harness fault —
the bridge-injected button state sometimes failed to clear. Normal physical
D-pad use (with release) works; the app's repeat behavior is expected while a
button is held. User-facing UI could still rate-limit CENTER repeat to avoid
long automatic sweeps if desired.

Installed diagnostic build is live at stock 333 MHz; RF streaming continues at
the tuned frequency (98.3 MHz after this test). Manual gain, PPM and bandwidth
remain UI-locked and unverified.

## User correction: repeat was a physically held RIGHT, fixed edge-trigger

The user clarified they had pushed RIGHT with the Vita buttons during the
test. The earlier claim that the bridge injected a stuck button was wrong and
is withdrawn. The real cause of the rapid shift was CENTER's auto-repeat:
holding RIGHT applied a new 100 kHz step every 80 ms after 320 ms, while
each tune blocks the main thread for ~93 ms. That swept the frequency and
made signals slide out of the spectrum.

Fix in `ui_handle_buttons` (`app/src/ui.c`): **CENTER is now edge-triggered
only** - one step per physical press, no hold-repeat. Other controls keep
their existing repeat. The input diagnostics stay in the app for now.

Hardware verification of the fix (VPK 75,101 bytes, SHA-256
`c59108944dd76fc3e1fe754ed279ccb56b5c43008d195aede14fb4992ec82815`;
helper still `074a...`):

- raw bridge hold RIGHT for 600 ms followed by explicit release;
- only **one** input edge (`buttons=0x20`) and **one** tune: 100.0 -> 100.1 MHz,
  rc=0 in 93 ms;
- after more than 5 s, input count = 1, tune/hw_applies count = 1;
- ring continued 2295 -> 2420 -> 2545 -> ... -> 3672 at 29.97 FPS
  (work 1.07 ms);
- no repeat, no USB re-enumeration in this run; battery 70%, 30.26 C.

This should address the user-visible “spectrum shifting too fast” when
holding RIGHT. Manual gain, PPM and bandwidth remain UI-locked and untested.

## Round-12: PPM control enabled and hardware-verified

The PPM tile is now unlocked. Main applies `sdr_vita_set_ppm()` through the
same pause/control/start-flag path; center and PPM may share a pending batch
(PPM first, center afterwards). Manual gain and sample-rate bandwidth stay
locked.

Build (installed): VPK 75,379 bytes, SHA-256
`4d16d316f750dd68925eb3c7b26819d7e334f1cce2fdeae057e22df7d1447b80`
(helper unchanged `074a...`). Note: the first launch immediately after
install died after R820T2 init; helper got 9 buffers, then one idle
diagnostic (`inflight=6 xfer_err=0 last_result=0`). One reboot cleared it and
the same installed build came up live (ring 790 -> 915) — the SceUsbd
flakiness can still happen after repeated reboots/installs.

Hardware test after the reboot:

- five DOWN presses moved selection from CENTER to PPM (with explicit
  zero-mask release after the bridge sequence);
- one RIGHT press -> `mask=0x20 rc=0x00000000 ms=114 center=100000000 ppm=1`;
- ring resumed after the pause: 1791 -> 1921 -> 2046 -> ... -> 3547;
- one 30-frame window at 27.25 FPS during the 114 ms synchronous PPM apply,
  then 29.97 FPS;
- battery 69%, 30.23 C; screenshot `captures/ppm-plus1-live.png`.

Verified controls at stock 333 MHz: center frequency, PPM, graph offset,
squelch, field selection. Still locked: manual gain and instantaneous
bandwidth (fixed at 1.024 MS/s).
