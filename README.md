# SM-T220 (gta7litewifi) mainline kernel work

Mainline bring-up for the Samsung Galaxy Tab A7 Lite Wi-Fi (SM-T220,
MT6765/MT8768T) on a Linux 7.3.5 Android fork.

## Upstream base

- Kernel: https://github.com/rlf3iii/android-kernel-mt6765-rabbitr1
- Branch: `gta7litewifi-as-tested`
- Commit: `4736e31b1fb712f8486a85a1bcd069be74f603e1`
- (upstream of that: https://github.com/TMartinPPC/android-kernel-mt6765-rabbitr1, `achilles6`)

## Status (test31, kernel #25, 2026-12-24)

Verified on hardware:

- Boot from `recovery` (p39); alpha 4.19 fallback stays in `boot`.
- Display: DRM/KMS `mediatek-drm`, 800x1340 DSI panel, MT6370 backlight.
- Touch: FocalTech FT8201AB over SPI1.0, IRQ GPIO10.
- GPU: upstream `drm/imagination` (`powervr`) on PowerVR GE8320, firmware
  `rogue_22.87.104.18_v1.fw`, Mesa `pvr` + Zink; GPU DVFS OPP 400/500/680 MHz.
- CPU turbo OPPs: 2.3/2.4 GHz big, 1.7/1.8 GHz little, off by default
  (`/sys/devices/system/cpu/cpufreq/boost = 0`); 2.4 GHz stress-tested.
- Wi-Fi: MTK connectivity/WMT 5 GHz WPA2, DHCP; firmware/NVRAM via initramfs.
- Bluetooth: `hci0` + BlueZ userspace in the alpha chroot, scanning; physical
  pairing/audio untested.
- Audio: `mt6357-sound`/UCM2, speakers + ACCDET headset detection.
- Sensors: LIS2DW12 accelerometer, AF6133E magnetometer, MN29005 ambient light
  (raw counts, calibration pending).
- Battery: `mt6357-battery` capacity/status (charger/fuel gauge).
- Camera: GC8054 rear 8 MP (CSI1/SENINF3/CAMSV2) and GC02M1 front 2 MP
  (CSI0/SENINF1/CAMSV1); raw V4L2 capture + host-side softISP + AE/AF
  (`camera/`); real frames obtained, not stock-Android quality and not
  integrated into libcamera/PipeWire.
- Suspend: s2idle 4/4 cycles (long soak pending).
- Hardware H.264 decode: `/dev/Vcodec` via 32-bit chroot (H.264 1080p60
  bit-exact); HEVC not working.
- See `HARDWARE-STATUS.md` and `docs/MAINLINE-STATUS-RU.md` for details.

Known gaps: camera flash, GPS, FDE/USB-OTG host untested, Hall/haptics,
long-term suspend/battery, camera pipeline integration, HEVC.

## Contents

- `patches/` — board/kernel changes by bring-up stage (display, touch, GPU,
  Wi-Fi, BT, audio, sensors, suspend, camera probe, OPP).
- `upstream-mbox/` — 6 clean series / 13 patches prepared for upstream
  (`VERIFY.txt`, `SHA256SUMS`).
- `config/` — kernel configs per test and GPU config fragments.
- `camera/` — camera reports, patches, driver sources, helper sources and
  capture scripts (`softisp.c`, `stream-cam.c`, `gta7-cam-capture.c`, ...).
- `overclock/` — CPU turbo-OPP report and logs.
- `vcodec/` — hardware video decoder report.
- `docs/` — detailed build/bring-up/status reports (mostly Russian).
- `gpu/` — Mesa pvr / drm/imagination reference patches.
- `scripts/` — run helpers.
- `tools/`, `notes/` — image packaging/audit tools and provenance notes.

Built images (`recovery-7.3.5-*.img`, `smt220-7.3.5-*.tar`) and proprietary
firmware are not committed; they live in the workspace share/releases.
