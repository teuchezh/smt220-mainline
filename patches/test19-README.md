# test19 patch series (mainline Linux 7.3.5, SM-T220)

Applied to `/root/cheip-smt220/kernel-7.3.5` on 2026-12-23 on top of the
test18 state. Apply from the kernel tree root:

```sh
patch -p1 < test19-0001-arm64-dts-microsd-cd-pullup.patch
patch -p1 < test19-0002-gen4m-wifi-wake-irq.patch
patch -p1 < test19-0003-iio-af6133e-magnetometer.patch
```

- `test19-0001-arm64-dts-microsd-cd-pullup.patch` — Omamobile commit
  `b422b27ebe1d`: GPIO1 (microSD card detect) `bias-pull-down` → `bias-pull-up`
  (stock ot8.dws pull-up), stops empty-slot msdc1 CMD8/CMD55 timeout spam.
- `test19-0002-gen4m-wifi-wake-irq.patch` — Omamobile commit
  `2b99d8e3eccc`: do not arm the gen4m Wi-Fi IRQ as a system wake source at
  probe; arm/disarm it only from cfg80211 suspend/resume when WoWLAN is
  configured. Prevents Wi-Fi IRQs aborting s2idle without WoWLAN.
- `test19-0003-iio-af6133e-magnetometer.patch` — Omamobile commits
  `a7b51fc6a429` (+ vendor register sequence content from `cb1614d19e06`):
  DTS magnetometer@0c (`voltafield,af6133e`), Kconfig/Makefile and polled IIO
  driver `drivers/iio/magnetometer/af6133e.c`. Enabled as built-in
  `CONFIG_AF6133E=y`; raw uncalibrated readings only.

## Skipped

- **ACCDET** (`0b65250b8090`): not applied. It touches the MT6357/MT6765 ASoC
  sound machine driver (adds a deferred-probe dependency on the PMIC ACCDET
  child in `mt6765-mt6357.c`) and the task explicitly forbids sound changes
  and sound tests. Revisit separately with a headset/hardware test plan.

## Config delta vs test18

`configs/config-7.3.5-test19`:
- `CONFIG_HZ_250` → `CONFIG_HZ_1000` (`CONFIG_HZ=1000`)
- `CONFIG_ZRAM=m` → `CONFIG_ZRAM=y`, default compressor `lz4`
  (`CONFIG_ZRAM_DEF_COMP_LZ4=y`, `CONFIG_ZRAM_DEF_COMP="lz4"`)
- `CONFIG_ZSWAP=y` (built-in support; `ZSWAP_DEFAULT_ON` remains off so zram
  is the primary swap device; enable via `zswap.enabled=1` if ever needed)
- `CONFIG_PSI=y` was already enabled (unchanged)
- `CONFIG_LOGO` disabled (`# CONFIG_LOGO is not set`): no kernel boot logo,
  including Rabbit R1 `logo_rabbit_r1_clut224.ppm`; logo data is not linked.
- `CONFIG_AF6133E=y` added by the magnetometer patch.

## Kernel-config audit fragment (2026-12-23, applied to test19)

From `/root/cheip-os/out/smt220-research/kernel-config/REPORT-RU.md` §8.1
(mandatory performance/functionality fragment) applied on top of config:
- `CONFIG_ZRAM=y`, `CONFIG_ZSMALLOC=y`, default compressor `lz4`;
- `CONFIG_TRANSPARENT_HUGEPAGE_MADVISE=y` (ALWAYS off);
- `CONFIG_NUMA` off (single-node SoC; NUMA_BALANCING/EMBLKS gone);
- `CONFIG_PREEMPT=y`, `CONFIG_PREEMPT_DYNAMIC=y`, `CONFIG_PREEMPT_LAZY` off;
- `CONFIG_SCHED_CLUSTER=y`, `CONFIG_SCHED_SMT` off;
- `CONFIG_CPU_IDLE_GOV_TEO=y`, `CONFIG_CPU_IDLE_GOV_MENU` off;
- `CONFIG_BT_LE=y`;
- `CONFIG_BLK_DEV_LOOP_MIN_COUNT=8`.

Not applied in test19: §8.2 deadweight removal (optional sets of unused
PCI/ATA/MTD/SCSI/panel/PMIC/debug options; kept for a later test20) and
REPORT §9's recommendation to return HZ to 250 (test19 keeps `HZ=1000`
from the explicit task-2 request; ZSWAP support is `=y` but default off, also
per explicit task-2 request).
