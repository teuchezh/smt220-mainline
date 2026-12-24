# Mainline Linux 7.3.5: build notes

Bring-up of mainline Linux on the SM-T220 using the Omamobile/Rabbit R1
MT6765 fork. The source tree, build directory and boot images are not stored
in this repository.

## Source

- Repository: `https://github.com/rlf3iii/android-kernel-mt6765-rabbitr1`
- Branch: `gta7litewifi-as-tested`
- Commit: `4736e31b1fb712f8486a85a1bcd069be74f603e1` (2026-12-05)
- Local tree used for the builds: `/root/cheip-smt220/kernel-7.3.5`
  (shallow single-branch clone, ~2.1 GiB). See `notes/omamobile-source.txt`.
- The fork already carries
  `arch/arm64/boot/dts/mediatek/mt6765-samsung-gta7litewifi.dts`
  (sha256 `75d43df4...`) with `samsung,gta7litewifi` and
  `Samsung Galaxy Tab A7 Lite Wi-Fi (SM-T220)`.

## Toolchain

Debian clang 19.1.7 + LLD 19.1.7, built with `LLVM=1`. `pahole`, `openssl`,
`lz4` and `zstd` were present, so BTF built as well.

## Config and build

```sh
cd /root/cheip-smt220/kernel-7.3.5
B=/root/cheip-smt220/kbuild-7.3.5
make ARCH=arm64 LLVM=1 O=$B rabbit_r1_defconfig
KCONFIG_CONFIG=$B/.config scripts/kconfig/merge_config.sh -m $B/.config \
     <omamobile kernel.config>          # see configs/omamobile-kernel.config
make ARCH=arm64 LLVM=1 O=$B olddefconfig
make ARCH=arm64 LLVM=1 O=$B -j8 Image.gz \
     mediatek/mt6765-samsung-gta7litewifi.dtb
```

- Config snapshot of the tested build: `configs/config-7.3.5-tested`.
- Config of the GPU test14 build: `configs/config-7.3.5-test14-gpu`.
- The 6.18.9 DRM backport used `configs/config-v15-clean`, `config-v16-drm`
  and `config-v17-drm`; those belong to the older 6.18.9 track, not 7.3.5.

## Boot image

Packed from `Image.gz`, the board DTB and an initramfs with
`tools/package_from_build.py` (uses `tools/patch_bootimg.py`; both are copied
here from the research output):

- Android boot header **v2**, page 2048, `os_version=0x18000195`,
  `header_size=1660`;
- addresses `0x40080000` (kernel), `0x51b00000` (ramdisk),
  `0x47880000` (tags/DTB);
- DTB inside the `dtb` field as a MediaTek/AOSP **DT table**, big-endian,
  magic `0xd7b7ab1e`, one entry;
- **empty `recovery_dtbo`** (`recovery_dtbo_size=0`), the stock overlays are
  not mixed in;
- cmdline includes `bootopt=64S3,32N2,64N2 console=tty0 clk_ignore_unused
  mem_sleep_default=s2idle ignore_loglevel` plus the ramoops/debug options
  used during bring-up. `clk_ignore_unused` is required: without it the kernel
  hangs at "Disabling unused clocks".

## Flashing

The verifier in the LK bootloader applies the stock `dtbo` when an image is
flashed to `boot`, which is why the bring-up image is flashed to **recovery**
(AP tar with a single `recovery.img`) and why the DT table has an
`lk-dtbo-sink` for the conflicting I2C5 overlay. See the top-level README for
the full procedure.

Return to alpha after a test (manual fallback): `echo boot > /sys/module/gta7_reboot/parameters/next; reboot` (the bootloader then boots the `boot` partition, alpha), or flash an alpha tar from `out/smt220-alpha/`.

Since test20e (2026-12-23) the default is **mainline**: the recovery image cmdline has `gta7_reboot.next=recovery`, so a plain `reboot` (and panic/watchdog) stays in recovery/mainline. To return from alpha to mainline use `reboot-recovery` (syscall `RESTART2` `"recovery"`, static aarch64 binary in `out/smt220-mainline/reboot-recovery`). Do not move the mainline kernel to `boot`: the stock `dtbo` is a full vendor DTB (not an overlay) and LK would replace the mainline DT with it. See `out/smt220-mainline/README-7.3.5-test20e.txt`.

## What has been proven on the device

- 7.3.5 boots to userspace from `recovery`; kernel log in pstore, DRM/panel
  path, MT6370, FT8201AB touch driver, SSH/RNDIS initramfs.
- GPU: upstream `drm/imagination` PowerVR GE8320, Mesa pvr + Zink, full
  Plasma Mobile session in a tmpfs overlay (test14).
- Touch: FT8201AB driver probed and `input2/event2` created; **physical touch
  was not verified** (IRQ count 0, no touch events).
- Wi-Fi: not yet. WMT probes to the chip ID but CONSYS bus protection is not
  released, so `echo 1 > /dev/wmtWifi` is deliberately not attempted.
- Sound, suspend and camera: not verified on mainline.

Details, hashes and the full test history: `docs/7.3.5-BUILD-RU.md`.

## GPU stack (test14)

Kernel:

- `gpu/patches/kernel-drm-imagination/` - three upstream patches (v1 parameter
  format, system sleep PM, finish in-flight jobs before VM unmap);
- `gpu/patches/kernel-dts/` - `&gpu` as `img,img-rogue`, MFG_SEL on MFGPLL
  400 MHz, power domains;
- `gpu/configs/gpu-node-mt6765.dtsi`, `gpu-opp.dtsi` - DT node and OPP;
- `gpu/configs/powervr.fragment` - Kconfig fragment;
- `gpu/configs/modprobe-powervr.conf` - `options powervr exp_hw_support=1`.

Userspace:

- `gpu/patches/mesa/` - 11 Mesa pvr patches, apply in `APPLY-ORDER.txt`
  order; base commit and build recipe in `gpu/configs/mesa-pvr-build.sh`;
- `gpu/configs/env-zink.sh`, `env-kwin.sh` - Zink/KWin environment;
- firmware `rogue_22.87.104.18_v1.fw` is proprietary and **not stored here**.
  Its hash is in `gpu/firmware-SHA256SUMS.txt`; the file lives on the tablet /
  in the research output and is loaded from `/usr/lib/firmware/powervr/`.

The 17 MiB Mesa/Plasma overlay is not stored in the repository. It is in the
share at `/root/cheip-os/out/smt220-mainline/smt220-gpu-test14-overlay.tar.gz`,
and `gpu/run-plasma-mobile-gpu-overlay.sh` (same file as
`out/smt220-mainline/run-plasma-mobile-gpu-overlay.sh`) starts Plasma Mobile
from the recovery initramfs (mounts `mmcblk0p51` read-only, tmpfs upper).
`gpu/INTEGRATION-NOTES-RU.md` has the manual steps, the tested results and the
quirks.

## Patches from the 6.18.9 track

`patches/0001-board-dts-v8-dtb.patch`, `0002-drm-dts-backport.patch` and
`0003-v17-mt6370-panel-power.patch` are against **Linux 6.18.9**, not 7.3.5.
`0001` needs the board DTS from the device repo; `0002`/`0003` are the DRM,
panel and MT6370 backport. They are kept for the record and do not apply to
the 7.3.5 tree. The 7.3.5 patches are `test3-dts.patch`,
`test4-changes.patch`, `test12-ft8201ab.patch` and `test14-gpu.patch`.
