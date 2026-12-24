# Third-party notices

This repository includes or links against the following third-party code:

- **osmocom rtl-sdr 2.0.3** - `app/src/rtlsdr/tuner_r82xx.c`,
  `tuner_r82xx.h` and `rtlsdr_i2c.h` are taken from rtl-sdr 2.0.3
  (GPL-2.0-or-later). The license text is in `app/src/rtlsdr/COPYING`.
  The RTL2832U control layer in `app/src/rtlsdr_vita.c` is a Vita-specific
  adaptation of the upstream rtl-sdr flow.
- **VitaGXM** - vendored under `third_party/vitagxm` (MIT). Its LICENSE,
  THIRD_PARTY.md and UPSTREAM.txt are kept there.
- **font8x8** - under `third_party/font8x8` (public domain); used only by the
  archived gate0 probe build, not the live app.

The project as a whole is distributed under GPL-2.0-or-later because it
incorporates the GPL-2.0-or-later R820T tuner driver. See `COPYING`.

The LiveArea art is an edited project screenshot with the developer portrait
supplied by **acoffeefox420** (`assets/art/developer-logo.jpg`); it is not a
third-party library asset.
See `docs/SOURCES.md` for the ordered derivation list.
