# Zerda-Q kernel branches (One UI 2.0 / Android 10 for the Galaxy Tab 3 Lite)

Fork of `samsung-goya/android_kernel_samsung_goyawifi` (ack-linux-4.19). GPL-2.0, like Linux.
The ROM that uses it: Zerda-Q, One UI 2.0 (Android 10) on SM-T110 goyawifi.
ROM tools and sources: https://github.com/as999X/zerda-q

Branches (all start at upstream `ack-linux-4.19`):

| Branch | Used by |
|---|---|
| `zerda-0.1` | Zerda-Q (One UI 2, Android 10). Everything below on top of upstream |
| `oneui-goya-0.2.1` | the earlier One UI 1.1 build (patches 1-9) |
| `oneui-v8emu` | only the v8emu patch |
| `ubuntu-touch` | Ubuntu Touch 1.5 (kexec start) |

Debian: use `ack-linux-4.19` / `ack-linux-7.3` as before; these branches do not change them.

Changes for Android (see `git log ack-linux-4.19..zerda-0.1`):
- v8emu: emulates ARMv8 AArch32 user instructions (SDIV/UDIV, VFPv4, NEON FP) on the Cortex-A9
- eMMC at 52 MHz, DDR52 at 3.3 V, no secure erase (ideas from LineageOS 24 for the Tab 3)
- etnaviv: cache maintenance only for cached buffers; GPU 624 MHz profile by chip voltage
- SMB328: 1200 mA wall charging, rest after the 6 h timer, input fault handling
- 88pm80x RTC wakeup fix, ICU mask fix, sensor and Wi-Fi supplies, mwifiex address parameter
- memory: two compressed swap areas per memory group, freezer thaw on binder, netfilter fixes

Credits: samsung-goya (run4r-ses and others), the LineageOS 16.0 goyawifi work,
SoftFloat 3e (Berkeley, BSD), and lt02-port patches (eMMC, etnaviv, coda).
