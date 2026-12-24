# RTL-SDR Vita

A native sceGxm spectrum analyzer for PlayStation Vita, built around a ported
osmocom rtl-sdr/R820T2 control path and an on-demand SceUsbd host helper.
Target: PCH-2000, firmware 3.74, NooElec NESDR Nano 3 (RTL2832U + R820T2).
The supported speed is the stock 333 MHz CPU clock.

## Powering the RTL-SDR: Y-cable order matters

When using the externally powered Y-split cable, **order is critical**:

1. **Connect:** plug the Vita micro-USB lead in first, then plug the power or
   battery lead into the power source. If the battery lead is connected first,
   the RTL-SDR can power up but may never enumerate with the Vita.
2. **Disconnect:** unplug the Vita micro-USB lead first, then unplug the
   battery or power supply.

Unplugging the battery/power lead while the Vita micro-USB lead is still
connected can reset or crash the console. Treat hot-plug crashes as this
power-order problem first; the app cannot make hot-switching the power rails
safe. Reconnect recovery handles a clean re-enumeration, not a power sag.

## Current features

- High-speed RTL2832U baseband init, R820T2 setup, and 1.024 MS/s IQ into a
  32-slot user ring using six 16 KiB bulk requests.
- 2048-point FFT with 432 smoothed columns, 30 FPS cap, squelch hysteresis.
- Spectrum color is a signal-strength gradient relative to the spectrum mean:
  blue for noise/weak bins, yellow for moderate bins, red for strong signals.
- Vertical rails mark the tuned demodulator bandwidth around the center
  frequency: 200 kHz in the FM broadcast band and 12 kHz for AM.
- Center tuning in 100 kHz steps from the D-pad, PPM correction, and TRIANGLE
  numeric entry (1 kHz resolution, 25-1750 MHz).
- Audio demodulation through `sceAudioOut` at 48 kHz, mono duplicated to stereo.
  Demodulation is automatic: **FM in 88-108 MHz, AM everywhere else**.
  SQUARE toggles audio on/off; audio starts enabled when RF is live.
- Session-based reconnect is experimental: the helper waits for a new attach,
  reruns baseband init, increments `usb_session`, and the app reinitializes
  the tuner. A hot attach can still stop after a few buffers with one transfer
  error; cold-boot enumeration is the reliable path.
- LiveArea background/startup art is the working 98.300 MHz gradient
  spectrum capture (`assets/art/rtlsdr-vita-98.3-spectrum.png`), with a small
  square developer portrait at the right and **acoffeefox420** beneath it.
  The bubble icon is a reduced gradient crop from the same capture. The
  optional 960x544 `pic0.png` splash is included. Artwork by
  **acoffeefox420**.

## Controls

- UP / DOWN: select one of the six settings fields.
- LEFT / RIGHT: adjust the selected field. CENTER changes by 100 kHz per press
  (edge-triggered only; holding does not sweep). PPM, graph offset and squelch
  repeat while held.
- TRIANGLE: open numeric frequency entry. LEFT/RIGHT chooses one of the seven
  digits, UP/DOWN changes the digit, CROSS applies, CIRCLE cancels.
- SQUARE: toggle audio on/off while RF is live. The demodulator automatically
  follows the tuned band (FM 88-108 MHz, AM elsewhere).
- PS button: exit. START is ignored in live mode.

## Known limits

- Manual tuner gain and sample-rate/bandwidth selection remain locked (AUTO
  gain, 1.024 MS/s).
- FM is mono with 75 us de-emphasis; stereo, RDS and calibrated dBm are not
  implemented. AM uses a 6 kHz channel biquad and envelope detector.
- Reconnect is for a clean USB re-enumeration. It does not protect against the
  Y-cable power-order crash described above.
- Hot-attach reconnect is not reliable yet: it can start streaming and then
  fail with `xfer_err=1` / `inflight=5` after four buffers. Reconnect remains
  experimental.
- Debug telemetry in `RtlvStatus` reports helper heartbeat, in-flight requests,
  transfer errors, done-write count and last transfer result in the app log.

## Build

Requirements: VitaSDK (2026.08 used here), PowerShell, and WSL/gcc for host
DSP tests. The scripts expect a nearby VitaSDK path; inspect
`tools/build_app.ps1` before building elsewhere.

```powershell
powershell.exe -NoProfile -ExecutionPolicy Bypass -File .\tools\build_app.ps1
```

Outputs: `dist/rtlsdr-vita-0.2.0.vpk` (title ID `RTLV00002`) and
`dist/rtlsdr_host.skprx`. Install the VPK from VitaShell; the VPK contains the
helper and the LiveArea assets. If updating only the helper, copy
`dist/rtlsdr_host.skprx` to `ux0:data/rtlsdr-vita/rtlsdr_host.skprx` before
launching.

LiveArea assets are regenerated from the 98.3 MHz gradient capture and
developer JPEG (Python 3 + Pillow):

```powershell
python tools\make_livearea_assets.py
```

LiveArea asset checklist (all PNGs are 8-bit indexed, verified from the VPK):

| Path | Size | Format |
|------|------|--------|
| `sce_sys/icon0.png` | 128x128 | 8-bit indexed PNG |
| `sce_sys/livearea/contents/bg.png` | 840x500 | 8-bit indexed PNG |
| `sce_sys/livearea/contents/startup.png` | 280x158 | 8-bit indexed PNG |
| `sce_sys/livearea/contents/template.xml` | - | UTF-8 XML, references `bg.png` / `startup.png` |
| `sce_sys/pic0.png` | 960x544 | 8-bit indexed PNG (optional splash) |

Host DSP test:

```sh
gcc -std=c11 -O2 -Wall -Wextra -Iapp/src tests/test_dsp.c app/src/dsp.c -lm -o build/test_dsp
./build/test_dsp
```

## Layout

- `app/src` - user app: `main.c`, native-GXM `ui.c`, FFT `dsp.c`, automatic
  FM/AM audio worker `audio.c`, RTL2832U/R820T2 adaptation `rtlsdr_vita.c`,
  upstream tuner under `rtlsdr/`.
- `firmware/live/host/rtlsdr_host.c` - SceUsbd helper, worker and ring/pipes.
- `firmware/gate0`, `tools/build_gate0.ps1` - archived first bring-up probe.
- `shared/rtlv_shared.h` - user/kernel shared ABI.
- `assets/art` - developer JPEG and a reference 98.3 MHz spectrum screenshot;
  `assets/livearea/contents` - gradient-spectrum LiveArea background, startup
  image and template; `assets/icon0.png` - screenshot-crop gradient bubble
  icon; `assets/pic0.png` - 960x544 splash.
- `tools`, `tests`, `docs` - build/asset support, host tests and engineering
  notes.
- `third_party` - vendored VitaGXM (used) and font8x8 (legacy gate0 only).

## Sources and licenses

`docs/SOURCES.md` lists the upstream sources in approximate order of how much
this project uses or derives from them. `THIRD_PARTY_NOTICES.md` lists bundled
third-party components. GPL-2.0-or-later; see `COPYING` and the tuner's
license in `app/src/rtlsdr/COPYING`.
