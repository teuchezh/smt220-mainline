# SM-T220 (gta7litewifi) mainline kernel work

Mainline bring-up for the Samsung Galaxy Tab A7 Lite Wi-Fi (SM-T220,
MT6765/MT8768T) on a Linux 7.3.5 Android fork.

## Upstream base

- Kernel: https://github.com/rlf3iii/android-kernel-mt6765-rabbitr1
- Branch: `gta7litewifi-as-tested`
- Commit: `4736e31b1fb712f8486a85a1bcd069be74f603e1`
- (upstream of that: https://github.com/TMartinPPC/android-kernel-mt6765-rabbitr1, `achilles6`)

## What works (verified on hardware)

- Display: DRM/KMS `mediatek-drm`, panel HX83102E 800x1340, MT6370 backlight.
- Touch: FocalTech FT8201AB over SPI1.0 (driver `focaltech_ft8201ab_spi.c`), IRQ GPIO10.
- GPU: upstream `drm/imagination` (`powervr`) on PowerVR GE8320, firmware
  `rogue_22.87.104.18_v1.fw`, Mesa `pvr` + Zink. Vulkan GE8320, GLES 3.1.
- Plasma Mobile on GPU: UI 22-38 fps (llvmpipe: 6-15), glmark2 94 vs 46.
- Battery/charger read-only: MT6357 gauge, MT6370 charger.

## Contents

- `patches/` - kernel changes (DRM backport, panel/MT6370 power, touch FT8201AB,
  GPU enablement, initramfs fixes).
- `config/` - kernel configs and GPU config fragments (OPP, DT node, env).
- `gpu/` - Mesa pvr / drm/imagination reference patches (see upstream reports).
- `scripts/` - run helpers.
- `docs/` - detailed Russian reports (build, DRM backport, panel).

## Not in git (see the smb share or GitHub Releases)

Built images (`recovery-7.3.5-*.img`, `smt220-7.3.5-*.tar`), the Mesa/Zink
overlay (`smt220-gpu-test14-overlay.tar.gz`) and proprietary firmware are
published as release assets, not committed.

## Known gaps

Wi-Fi (CONSYS bus protection), DVFS above 400 MHz, Xwayland, suspend,
camera, hardware video decode. The vendor 4.19 track (Bluetooth HCI kernel
rebuild, Vcodec) lives in the `cheip-os` device package
`devices/samsung-gta7litewifi/`.
