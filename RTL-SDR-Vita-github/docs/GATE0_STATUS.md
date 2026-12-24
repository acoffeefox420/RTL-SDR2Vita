# Gate 0 hardware status — 2026-12-23

Status: **High Speed enumeration and register init proven; zero-loss stream not
yet proven.** The console needs a physical reboot after the 24-request test
stalled it.

## Confirmed on the actual console

- Console: PS Vita handheld (`sceKernelGetModel = 0x00010000`), PCH-2000 per
  owner, firmware **3.74** (`sceKernelGetSystemSwVersion raw = 0x03740000`).
  The earlier project README described 3.65; the console is now reporting 3.74.
- NooElec NESDR Nano 3: **VID `0BDA`, PID `2838`**, USB 2.00, configuration 1,
  two interfaces, bulk IN endpoint **`0x81`**, `wMaxPacketSize = 512`.
- Negotiated speed: **`sceUsbdGetDeviceSpeed = 2` (`SCE_USBD_DEVICE_SPEED_HS`)**.
- `sceUsbdSetConfiguration(1)` completed with result 0; pipe `0x20002` opened
  for bulk IN `0x81`.
- The upstream RTL2832U baseband init, 2.048 MS/s ratio (`0x03840000`), test
  mode register sequence and endpoint reset sequence all completed through
  vendor control transfers with no first failure.

## What did not work

- User-mode `sceUsbdInit` returns success, but the first
  `sceUsbdGetDeviceList` call never returns. A worker thread and timeout were
  not tried; the kernel host path succeeded, so this is now a fallback only.
- The working route is a small on-demand kernel SceUsbd driver, loaded by
  taiHEN from user space:
  - `ksceUsbServMacSelect(2, 0)` changed the port from client (mode 1) to host
    (mode 0), returning 0.
  - `ksceUsbdRegisterDriver` returned 0 and delivered probe/attach callbacks.
  - `taiLoadStartKernelModule` returned a non-negative module UID when given a
    `ux0:` path. `app0:` in kernel context returned `0x80010013` (ENODEV).
  - The helper is loaded on demand; no `config.txt` change or boot plugin was
    needed for the probe. The kernel port remains in host mode until reboot or
    the module is stopped.

## Stream measurements

All runs used RTL2832U test mode (8-bit incrementing counter), 16 KiB buffers
unless noted, and counted non-incrementing adjacent bytes as gaps. `xfers_err`
is submission/completion errors, not counter gaps.

| In-flight buffers | Duration | Bytes | Measured rate | USB errors | Counter gap bytes |
|---:|---:|---:|---:|---:|---:|
| 4 × 16 KiB | 6.02 s | 24,707,072 | 4,105,412 B/s | 0 | 72,385 (0.293%) |
| 8 × 16 KiB | 6.12 s | 25,116,672 | 4,105,580 B/s | 0 | 36,294 (0.144%) |
| 12 × 16 KiB | 6.09 s | 25,116,672 | 4,123,095 B/s | 0 | 24,195 (0.096%) |

The rates exceed the 4,096,000 B/s required for 2.048 MS/s, and the failures
fall roughly in proportion to 1 / in-flight-buffer-count. Remaining gaps have
not yet been localized to startup versus steady state.

Unsafe experiments, now rejected for the next build:

- 15 × 16 KiB stalled before producing a result. This run predates submission
  logging, so the exact blocking point is unknown.
- 8 × 32 KiB submitted, completed 17 transfers, then left eight requests in
  flight and stalled; the console Wi-Fi disappeared and later recovered.
- 24 × 16 KiB made the console unreachable. It has not yet been power-cycled.

## Clock state

- Before the app's request: CPU **333 MHz**, GPU **41 MHz**, BUS **222 MHz**,
  GPU XBAR **111 MHz**.
- `scePowerSetGpuClockFrequency(222)` succeeded; `scePowerSetBusClockFrequency(166)`
  returned 0 but BUS stayed 222 MHz.
- `scePowerSetArmClockFrequency(500)` returned **`0x802B0000` (invalid value)**;
  CPU stayed 333 MHz. The console's `ur0:tai/config.txt` lists old
  `psvshell.skprx` and `nopowerlimits.skprx` under `*KERNEL`. The 500 MHz
  profile has not been applied or verified. This is unresolved and must not be
  reported as 500/222 operation.

## Immediate recovery step

The console has the **24-buffer helper** at
`ux0:data/rtlsdr-vita/gate0_host.skprx` waiting to be loaded; do not launch
`RTLV00001` before replacing it.

Local safe replacement built from the current source (12 × 16 KiB, with a 1 s
warm-up phase separated from a 5 s measured phase):

- `dist/gate0_host.skprx`
- SHA-256 `933C2020058AAF8AA6115A8BCCDD5C70D42560930893E21DF4AFF974340AF8A4`
- Local VPK from the same build:
  `dist/rtlsdr-vita-gate0-0.1.0.vpk`, SHA-256
  `4ade00af209286573b88b4428ff468d5a268d23af6debfd1a512c0af9ff4e306`

After a physical reboot and the Wi-Fi bridge coming back, upload the safe
helper to `ux0:data/rtlsdr-vita/gate0_host.skprx` **before** launching
`RTLV00001`, then read `ux0:data/rtlsdr-vita/gate0-kernel.log`.
