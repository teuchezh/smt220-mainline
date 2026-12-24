SM-T220 mainline 7.3.5-test20 kernel patches (final build #18 / test20d)
========================================================================

Base: test19 kernel tree (patches test19-0001..0003 already applied) and
`configs/config-7.3.5-test19` + `CONFIG_SND_SOC_MT6357_ACCDET=y`
(`configs/config-7.3.5-test20d`). The §8.2 deadweight removal was NOT
kept: its 212-symbol list removed required options including
`CONFIG_SND_SOC_AW87390`, `CONFIG_MTK_LVTS_THERMAL`,
`CONFIG_COMMON_CLK_MT6765_MIPI*`, `CONFIG_PSTORE_BLK` and `CONFIG_MAC80211`.

Patches:
- test20-0001-ASoC-mt6357-add-ACCDET-headset-jack-detection-for-the-SM-T220.patch
  ACCDET driver (mt6357-accdet), DTS accdet node, MFD cell, card jack +
  speaker mute on headphones. Probe creates `samsung-gta7litewifi Headset
  Jack` (input2). Physical jack/headphones not physically tested [Н].
- test20-0002-mtk-dvfsrc-mt6765-fix-level-decode-and-timeout.patch
  - `dvfsrc_is_idle`: skip target==0 check for mt6765 legacy SPM (target
    stays a non-zero one-hot value).
  - `dvfsrc_get_current_level_mt6765`: MT6765 packs TARGET_LEVEL in
    bits [9:0] and CURRENT_LEVEL in bits [29:20] (both 10-bit one-hot
    fields; the generic [31:16] mask shifts the bit by 4 -> invalid
    level 6). Decode bits [29:20] and map via
    `dvfsrc_level_bits_mt6765 = {0,1,3,4,8,9}` to the 6 OPPs.
  - `.poll_timeout_us = 250000` (transitions measured up to ~180 ms;
    old 10 ms caused -ETIMEDOUT at boot and on GPU VCORE votes).
  Result: `10012000.dvfsrc:dram` devfreq probes (2392 MT/s),
  GPU devfreq 400/500/680 MHz votes `dvfsrc-vcore` 650000->800000 uV at
  680 MHz with no `VCORE vote failed` and no dvfsrc timeout logs.
- test20-0003-staging-mtk-connectivity-register-BT-after-Wi-Fi.patch
  schedule delayed work (5 s) in `wmt_klaunch_start()` after Wi-Fi launch
  so btmtk registers HCI only after CONSYS/Wi-Fi is up. Verified:
  `Bluetooth: hci0: BT function on (chip 0x6765 hw 0x8a00 fw 0x8a00)` at
  ~7.19 s, ~2 s after `WMT turn on WIFI success` (4.12 s).
