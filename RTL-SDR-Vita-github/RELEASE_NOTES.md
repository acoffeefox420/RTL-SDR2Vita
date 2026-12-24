# RTL-SDR Vita 0.2.0 release notes

Release date: 2026-12-24. This is a development-preview release for
PCH-2000 on firmware 3.74, built for stock 333 MHz and tested with a
NooElec NESDR Nano 3 (RTL2832U + R820T2).

## Release artifact

- `dist/rtlsdr-vita-0.2.0.vpk` (title `RTLV00002`)
- SHA-256: `337825a9eba943b982dcabee047763383fa40309686c8a1500f90e5821bb42ef`
- The helper `rtlsdr_host.skprx`, LiveArea assets and optional `pic0.png` are
  bundled in the VPK. `dist/rtlsdr_host.skprx` is also provided separately.

## Included

- 1.024 MS/s R820T2 live RF path, 2048-point FFT, smoothed 432-column
  gradient spectrum (blue -> yellow -> red), 30 FPS cap.
- FM/AM bandwidth rails around the tuned center frequency.
- TRIANGLE numeric frequency entry with 1 kHz resolution; D-pad 100 kHz
  tuning; PPM correction.
- Automatic audio demodulation: FM in 88-108 MHz, AM elsewhere. SQUARE
  toggles audio; audio is enabled when RF is live.
- Gradient-capture LiveArea background with a small developer portrait and
  `acoffeefox420` credit, gradient-crop bubble icon, startup and splash art.
- Source cleanup, ordered source list (`docs/SOURCES.md`), GPL notices.

## Install

1. Copy `dist/rtlsdr-vita-0.2.0.vpk` to the Vita and install it with VitaShell.
2. For a Y-split externally powered RTL-SDR: connect the Vita micro-USB lead
   first, then the battery/power lead. When disconnecting, remove the Vita lead
   first, then the power lead. The wrong order can crash/reset the console or
   prevent enumeration.
3. Launch **RTL-SDR Vita** from the Home bubble. The app exits with the PS button.

## Known issues / caveats

- **Hot-attach reconnect is unreliable.** The receiver can enumerate and show
  a spectrum briefly, then stop after a few buffers with `xfer_err=1` /
  `inflight=5`; the helper then stops answering tune RPCs. Cold-boot with the
  receiver already enumerated is the reliable path. This is documented in
  README and is not an image-format problem.
- Custom LiveArea background could not be confirmed on the test console after
  install (SceShell showed the theme background), although all packaged images
  meet the Vita size and 8-bit indexed palette requirements. Bubble icon,
  icon0, and system install work.
- Manual gain and sample-rate/bandwidth remain locked; FM is mono with 75 us
  de-emphasis; RDS, stereo and calibrated dBm are not implemented.
- Do not use 444/500 MHz overclocks; the tested stable target is stock 333 MHz.

## Checks

- VPK archive contains `sce_sys/icon0.png` (128x128), `bg.png` (840x500),
  `startup.png` (280x158), `template.xml`, and `pic0.png` (960x544), all PNGs
  bit depth 8, color type 3 (indexed palette).
- Host DSP tests: `DSP HOST TESTS PASSED`.
