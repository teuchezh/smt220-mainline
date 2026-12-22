# Восстановление Linux 6.18.9, DRM/KMS-бэкпорт Rabbit R1 → SM-T220 и offline-образы v15/v16

**Дата:** 2026-12-21  
**Статус:** офлайн-работа. Планшет не трогали: прошивок, SSH, перезагрузок, звука не было. Образы v15-clean и v16-drm **не проверялись на железе**.

Каталог: `/root/cheip-os/out/smt220-research/mainline/`  
Исходное дерево: `/root/cheip-smt220/src/linux-6.18.9` (восстановлено)  
Build-каталог: `/root/cheip-smt220/kbuild-6.18.9` (out-of-tree, ~124 MiB)  
Артефакты v15/v16: `/root/cheip-smt220/` и share `/root/cheip-os/out/smt220-mainline/`.

---

## 1. Восстановление дерева и baseline-сборка

1. Скачан `linux-6.18.9.tar.xz` с `cdn.kernel.org` (sha256 `030115ff8fb4cb536d8449dc40ebc3e314e86ba1b316a6ae21091a11cc930578`), распакован в `/root/cheip-smt220/src/linux-6.18.9` (1.7 GiB); архив после распаковки удалён для экономии диска.
2. Все 26 патчей из `refs-mt6765/saved/samsung-gta7litewifi-maintained/device/samsung-gta7litewifi/patches/mt6765-mainline/` проверены по `patches.sha256` и применены `patch -p1 -F3` (все OK; `0007`/`0010` с fuzz 1; rejects нет; лог `restore/apply-26-patches.log`, список `restore/patches-applied.txt`).
3. Board DTS `mt6765-samsung-gta7litewifi.dts` скопирован из device-репо и приведён к текущей v8-базе (`restore/0001-board-dts-v8-dtb.patch`):
   - добавлен `chosen { bootargs = "console=tty0 ignore_loglevel"; }`;
   - у `framebuffer_reserved` удалён `no-map` (нужно для simplefb; 25 остальных no-map carve-out сохранены).
   Добавлена строка `dtb-$(CONFIG_ARCH_MEDIATEK) += mt6765-samsung-gta7litewifi.dtb` в `arch/arm64/boot/dts/mediatek/Makefile`.
4. Конфиг baseline: `/root/cheip-os/out/smt220-research/mainline/restore/config-v15-clean` = копия `/root/cheip-smt220/config-v7`. `olddefconfig` не изменил конфиг. Именно config-v7 соответствует коду v7–v14 (4K pages, VA_BITS=52/LPA2 fallback, PA_BITS=52, `RANDOMIZE_BASE=n`, `RELOCATABLE=n`, `KALLSYMS=n`, `DEBUG_INFO_NONE`, `PSTORE_RAM=y`, `DRM_SIMPLEDRM=y`, `FRAMEBUFFER_CONSOLE=y`, `DRM_MEDIATEK` выкл).
5. Сборка baseline:
   ```bash
   cd /root/cheip-smt220/src/linux-6.18.9
   make O=/root/cheip-smt220/kbuild-6.18.9 ARCH=arm64 \
        CROSS_COMPILE=aarch64-linux-gnu- -j8 Image.gz dtbs
   ```
   Результат сохранён: `restore/Image-v15-clean.gz`, `restore/mt6765-gta7lite-v8.dtb`, лог `restore/build-baseline.log`.

### Сверка baseline с существующими образами

- `Image-v15-clean` uncompressed: 4 268 040 байт (0x412008), как v7; sha256 `5dfea8f4cd700c5a69b43114180857d8fa50e017812408984ca1e0f399c39cc4`.
- От `Image-v7` отличается **48 байтами** — только строки timestamp/version (`0x2de266..`, `0x3190c8..` в `linux_banner`/utsversion и мелкие метаданные `0x3667..`, `0x41045a..`); все инструкции и адреса совпадают.
- От `Image-v12` отличается 51 байтом: те же 48 байт timestamp + 3 байта в заголовке `0x4..0x6` (в v12 заголовок ветвится на хвостовой probe `0x413000`; в чистом v15 — на `0x31a088`/`primary_entry`).
- Ключевые checkpoint-адреса (0x31a088, 0x31a5d8, 0x324994, 0x326cf0, 0x3205f0, 0x320644, 0x322d08, 0x322e04, 0x3209d4, 0x26a4fc) в v15 побайтно совпадают с v12: система checkpoint-диагностики из `README-RU.md` применима и к v15.
- DTB baseline побайтно равен `smt220-test-v8.dtb` (`8c4a9adae2413993b37baa839837017482e988f999c20702812daa6323209f0b`).
- Полная сводка: `restore/verify-results.txt`.

---

## 2. DRM/KMS-бэкпорт Rabbit R1 (7.3.9) → 6.18.9

Изменения сохранены отдельным патчем `restore/0002-drm-dts-backport.patch` (2129 строк, применим `patch -p1` поверх baseline-дерева с 26 патчами и v8-DTS). Снимки baseline-файлов до DRM — в `restore/baseline-files/`.

### 2.1. Что уже было в 26 патчах и не дублировалось

Патчи Rabbit R1 `0d90ab88668e` (mmsys MT6765) и `a93fc1739aac` (mtk_drm_drv MT6765) уже эквивалентно присутствуют в 26 патчах (0019 `mtk-mmsys.c` + `mt6765-mmsys.h`, 0021 `mtk_drm_drv.c`: `mt6765_mmsys_driver_data`, compatible mmsys/disp-mutex). Также уже были MT6765: mutex, pm-domains, SMI, M4U/IOMMU, GCE/CMDQ, pinctrl, clk, DTSI-узлы mmsys/ovl/rdma/dsi/etc.

### 2.2. Что портировано из Rabbit R1

| Патч Rabbit R1 | Что сделано в 6.18.9 |
|---|---|
| `7a4e0c9234b4` (OVL setup) | Применены hunks для `mtk_disp_ovl.c` (MT6765 data, GREQ/urgent/FIFO/IRQ quirk, 4 слоя OVL0 и 2 слоя OVL_2L) и `mtk_drm_drv.c` (compatible `mt6765-disp-ovl`/`-2l`). Один hunk применён с fuzz 1; компилируется. |
| `621a78eb5ff9` (RGB planes) | Применён к `mtk_disp_ovl.c` (RGB-плоскости/alpha/format). |
| `f50779f11ad4` (RDMA) | Применены `mtk_disp_rdma.c` (MT6765 FIFO расчёт/запись 384 слова, reset/config/dvfs quirks) и `mtk_drm_drv.c` (compatible `mt6765-disp-rdma`). |
| `7f7fdcedd58c` (DSI write length) | Применён hunk `mtk_dsi.c` (`recv_cnt = msg->tx_len` для non-read transfer). Kconfig/Makefile Rabbit-панели заменены на нашу панель (исходник `panel-rabbit-r1.c` не импортировался). |
| `3c9a0eaad187` (DSI timings) | Все hunks `mtk_dsi.c` и `mtk_drm_drv.c` применены (включая hunk с fuzz 3); добавлены `mt6765_dsi_driver_data`, `mt6765_dsi_phy_timing`, mode_valid, DSI PHY/D-PHY quirks, VDO timing config, host_attach lane check. |
| `af417bedbcc9` (DSI power/ULPS) | **Портирован вручную** под API 6.18.9, т.к. в 7.3.9 контекст опирается на более новые изменения ядра. Перенесены: `SLEEPOUT_START/SLEEP_MODE/DSI_TIME_CON0/ULS` defines, `LX_ULPM_AS_L0`, запрет `DSI_EN`/mask MODE для MT6765, `mtk_dsi_irq_done`, `mt6765_dsi_clear_irq`, `mt6765_dsi_enter_cmd_mode`, `mt6765_dsi_ulps`, int-возврат `mtk_dsi_lane_ready`, MT6765-ветки `mtk_dsi_poweron`/`mtk_dsi_poweroff`, unwind при ошибке lane wake-up. Сохранена модель 6.18.9 (`u32 irq_data`, `wait_event_interruptible_timeout`, без `dsi->lock`/`reset_control_reset`/отдельного `mt6765_dsi_transfer` из 7.3.9); добавлено forward-объявление `mtk_dsi_lane_ready`. |
| PHY `phy-mtk-mipi-dsi-mt6765.c` | Новый файл адаптирован под API 6.18.9: в `struct mtk_mipi_tx` добавлен `ref_clk` (заполняется в probe), коллбэки `mipi_tx_enable_signal`/`disable_signal` вместо prepare/unprepare, `.round_rate` вместо `.determine_rate`, snapshot калибровки из регистров при отсутствии nvmem, 4 lanes / PLL 260 МГц / lane order `{1,3,0,4,2}`. В `phy-mtk-mipi-dsi.c` добавлен compatible `mediatek,mt6765-mipi-tx`, в `Makefile` — объект. |
| Панель SM-T220 | Новый `panel-hx83102e.c` (структура по шаблону `panel-rabbit-r1.c`, но параметры и init-таблица SM-T220): 800×1340, 4 lanes, RGB888, sync-pulse VDO, hsync 12 / hbp 20 / hfp 20, vsync 4 / vbp 32 / vfp 212, pixel clock 86 667 кГц (= PLL 260 МГц DDR × 4 lanes / 24 bit), reset GPIO45 (active-low последовательность из vendor LCM), 48 записей vendor `init_setting_vdo` (включая задержки 70/20/5 мс). compatible `samsung,gta7lite-hx83102e`, Kconfig `DRM_PANEL_HX83102E`, объект в Makefile. |
| DTS | `mt6765.dtsi`: `dsi_phy` compatible только `mediatek,mt6765-mipi-tx`; `ovl0`/`ovl_2l0`/`rdma0` compatible только MT6765 + resets (`MT6765_MMSYS_DISP_*_RST`); `disp_mutex`/`color0`/`ccorr0`/`aal0`/`gamma0`/`dither0` — resets. Board DTS: `&dsi_phy`, `&dsi` okay; endpoint `dsi_out`/`panel_in`; `panel@0` с `reset-gpios = <&pio 45 GPIO_ACTIVE_LOW>`. |

### 2.3. Конфиг DRM-сборки и команда

`restore/config-v16-drm` = `config-v7` + через `scripts/config`:
- `CONFIG_DRM_MEDIATEK=y`
- `CONFIG_PHY_MTK_MIPI_DSI=y`
- `CONFIG_DRM_PANEL_HX83102E=y`
- подтверждены `DRM=y`, `DRM_KMS_HELPER=y`, `DRM_FBDEV_EMULATION=y`, `DRM_SIMPLEDRM=y`, `MTK_CMDQ=y`, `MTK_CMDQ_MBOX=y`, `MTK_IOMMU=y`, `MTK_SMI=y`, `RESET_CONTROLLER=y`.

Сборка:
```bash
cp restore/config-v16-drm /root/cheip-smt220/kbuild-6.18.9/.config
cd /root/cheip-smt220/src/linux-6.18.9
make O=/root/cheip-smt220/kbuild-6.18.9 ARCH=arm64 \
     CROSS_COMPILE=aarch64-linux-gnu- olddefconfig
make O=/root/cheip-smt220/kbuild-6.18.9 ARCH=arm64 \
     CROSS_COMPILE=aarch64-linux-gnu- -j8 Image.gz dtbs \
     > restore/build-drm.log 2>&1
```
Первая сборка упала только на отсутствии forward-декларации `mtk_dsi_lane_ready`; после добавления строка сборка прошла полностью (`build-drm.log`, RC=0).

### 2.4. Результат сборки v16-drm

- `Image-v16-drm`: 4 468 744 байт (0x443008), sha256 `159a484ccc7148c61862ba48c03b064e7dee68625dba012e9874a045d2e11e04`; ARM64 magic `ARMd`, gzip валиден, заголовок ветвится на `0x349088` (смещённый `primary_entry`).
- В `System.map` присутствуют: `mt6765_mipi_tx_pll_*`, `mt6765_mipi_tx_power_on_signal`, `mt6765_rdma_write_fifo`, `mt6765_rdma_calc_fifo`, `mt6765_dsi_ulps`, `mtk_dsi_probe`, `hx83102e_probe/prepare/get_modes`, `mt6765_mipitx_data`, `mtk_drm_bind`.
- DTB `mt6765-samsung-gta7litewifi.dtb`: 22 710 байт, sha256 `9b48a35e433151cf7b86d64bcc7b7de4a04e9bd44d6648ef00c8b8f9a0f0cf44`; `dtc` подтверждает `dsi-phy@11c80000 compatible="mediatek,mt6765-mipi-tx"`, `dsi@14014000 status=okay`, `panel@0 compatible="samsung,gta7lite-hx83102e"`, `reset-gpios=<&pio 45 GPIO_ACTIVE_LOW>`, resets у display-узлов.
- Сводка и хэши: `restore/verify-results.txt`.

---

## 3. Offline-образы v15-clean и v16-drm

Упаковка выполнена `tools/package_from_build.py` (использует проверенные константы/функции `tools/patch_bootimg.py`; self-test воспроизводит `boot-v12.img` байт-в-байт). Исходный `/root/cheip-smt220/build_boot.py` намеренно не использован: он ссылается на старую in-tree сборку и содержит little-endian `make_dtbo` (`<8I`), тогда как проверенный stock alpha и v12–v14 DTBO — big-endian; наш скрипт пишет корректный big-endian DTBO и валидирует все поля boot.img/tar. Патч `restore/0002-drm-dts-backport.patch` проверен обратным `patch --dry-run -R` (RC=0).
- boot header v2, page 2048, os_version `0x18000195`, kernel `0x40080000`, ramdisk `0x51b00000`, dtb/tags `0x47880000`;
- cmdline `console=tty0 ignore_loglevel` (как v8–v14), DTBO big-endian, ramdisk `initramfs-v9.cpio.gz`, USTAR tar с одним `boot.img` (32 MiB);
- Image пересжат `gzip.compress(level=9, mtime=0)` для детерминированности; payload проверен.

| Образ | Назначение | Boot sha256 | Tar sha256 |
|---|---|---|---|
| `v15-clean` | Чистый baseline 6.18.9 без probe/marker кода; проверка, что восстановленная сборка сама доходит до userspace (initramfs-v9 перезагружается через ~8 с после `/init`) | `38b4958afe441175d5218bb685c10fc5a8fcba458a79790d34dd28a7da4597a4` | `b05b75a2f03b48a5547dfe3ba43e56cf3e98cd561b2e37417a638f31214836bd` |
| `v16-drm` | Baseline + DRM/KMS MT6765 + PHY + панель HX83102E + DTS-узлы (`CONFIG_DRM_MEDIATEK=y`, `PHY_MTK_MIPI_DSI=y`, `DRM_PANEL_HX83102E=y`) | `8f9213c5c34d912514117d790a3fe43cebc72faa0e12c956cd26d8707bba09b7` | `b98925477dc666b8429a677c47de659112e4739ae44a9df86fbb11c582476cdd` |

Файлы:
- `/root/cheip-smt220/{boot-v15-clean.img, smt220-mainline-test-v15-clean.tar, Image-v15-clean, kernel-Image-v15-clean.gz, smt220-test-v15-clean.dtb, README-v15-clean.txt}`
- `/root/cheip-smt220/{boot-v16-drm.img, smt220-mainline-test-v16-drm.tar, Image-v16-drm, kernel-Image-v16-drm.gz, smt220-test-v16-drm.dtb, README-v16-drm.txt}`
- share `/root/cheip-os/out/smt220-mainline/`: `smt220-mainline-test-v15-clean.tar`, `README-V15-CLEAN.txt`, `sha256sums-v15-clean.txt`, `smt220-mainline-test-v16-drm.tar`, `README-V16-DRM.txt`, `sha256sums-v16-drm.txt`.

Ожидание: оба образа после достижения `/init` через 8 с перезагружаются (частый PreLoader = userspace достигнут). Для v16 панель/DRM могут не заработать с первого раза — это ожидаемо и не проверялось на железе.

---

## 4. Ограничения и риски v16-drm

1. **Питание панели и подсветка не описаны.** DSV ±6.0 В и MT6370 BLED не добавлены в DTS; `CONFIG_MFD_MT6370`/`BACKLIGHT_MT6370` выключены. Панель может остаться без питания/подсветки на холодной загрузке (vendor lcm вызывает `display_bias_enable` + Table 0x51; в mainline это пока не реализовано аппаратно). Для следующего шага нужно добавить MT6370 в DTS (i2c6), регуляторы DSV и backlight/BLED, pinctrl reset GPIO45/DSI и проверить с реальным железом.
2. **Панель/DSI не валидированы на железе.** Reset-последовательность и init-таблица перенесены из vendor LCM, но DSI PHY/ULPS/power sequence (портированные с Rabbit R1, у которого 2 lanes/другая панель) могут требовать отладки; возможен чёрный экран/таймауты DSI. Ошибки драйвера не должны портить флеш (eMMC не трогается).
3. **API-адаптации.** `af417` и PHY портированы на 6.18.9 вручную (без `atomic_t irq_data`, `dsi->lock`, `reset_control_reset`, `mt6765_dsi_transfer` из 7.3.9). Сборка проходит, но поведение этих веток на железе не проверено.
4. **pinctrl.** Mux для GPIO45 (reset) и DSI-пинов не добавлен в board DTS; используется состояние, оставленное загрузчиком.
5. **simplefb.** `DRM_SIMPLEDRM` и `simple-framebuffer` сохранены; при успешном DRM возможна смена fbdev/консоли; при неудаче DRM остаётся simplefb.
6. **PSCI/checkpoint-образы.** Все прежние ограничения диагностики (SMC, FDT x0, отсутствие UART) остаются; v15/v16 не прошивались.

---

## 5. Что дальше (после доступа к планшету)

1. Прошить безопасный `v15-clean` (AP only): если быстрый bootloop ~8–10 с — восстановленная сборка доходит до `/init`; если ~60 с — сравнить с v14/v15 checkpoint-кандидатами (адреса кода v15 совпадают с v12).
2. Прошить `v16-drm`: смотреть по таймингу сброса/экрану; при необходимости добавить в DTS MT6370 (i2c6, DSV, BLED), pinctrl и проверить `dmesg` через pstore/экран; при проблемах DSI — использовать checkpoint-кандидаты и/или отключать отдельные quirks.
3. Для реальной отладки без UART — вернуть pstore/ramoops метки или попробовать earlycon (R1 использует uart0 0x11002000 GPIO95/96; на T220 UART физически может быть недоступен).
4. При желании собрать DRM-вариант с R1 panel driver для сравнения DSI/PHY (в дерево не импортирован; можно взять `refs/.../rabbit-r1/tree/files/...`).

---

## 6. Обновление v17-drm-panel (2026-12-21): MT6370 DSV/BLED, pinctrl и питание панели

Подробности: **`PANEL-BACKLIGHT-RU.md`**. Кратко:

- В mainline 6.18.9 уже были `mfd/mt6370.c`, `regulator/mt6370-regulator.c`, `video/backlight/mt6370-backlight.c`, `i2c/busses/i2c-mt65xx.c`; в config-v7/v16 они были выключены. В `restore/config-v17-drm` включены `I2C_MT65XX`, `MFD_MT6370`, `REGULATOR`, `REGULATOR_MT6370`, `BACKLIGHT_CLASS_DEVICE`, `BACKLIGHT_MT6370` (плюс v16 DRM/panel/PHY).
- По `/tmp/alpha.dts` и vendor `ot8.dts`/`lcm_pmic.c`/`mt6370_pmu_*`: MT6370 на I2C5 (`GPIO48 SCL5` / `GPIO49 SDA5`, 0x34), IRQ GPIO3; DSV± = 6.0 В; BLED `chan_en=0x0e`, OVP 29 В, OCP 1.5 А, max 1501; reset панели — GPIO45 как GPIO (vendor reset sequence 9/5/10/50 мс). Всё это добавлено в board DTS: `&pio` pinctrl (`i2c5-pins`, `mt6370-irq-pins`, `lcm-reset-pins`), `&i2c5`/`pmic@34` с `adc`, `backlight`, `regulators` (`dsvbst/dsvpos/dsvneg/vibldo`), отключёнными `charger/indicator/flashlight/tcpc`; `panel@0` получил `vddp-supply`, `vddn-supply`, `backlight`, `pinctrl-0`.
- `panel-hx83102e.c`: добавляет `devm_regulator_get_optional("vddp"/"vddn")`, set 6.0 В и enable pos→neg в `prepare` (10 мс), vendor reset + init + DCS `0x51=0x0FFF`, `.disable` (0x28), `.unprepare` (suspend table + reset + disable neg→pos), `.enable`; backlight через `drm_panel_of_backlight`. Внешний PWM-путь stock (GPIO43/DISP_PWM) не включён — используется внутренний DIM2 MT6370 (документировано).
- Инкрементальный патч: `restore/0003-v17-mt6370-panel-power.patch` (325 строк, v16→v17), конфиг `restore/config-v17-drm`, лог `restore/build-v17.log`, проверка `restore/verify-v17.txt`.
- Собрано с RC=0: `Image-v17-drm-panel` 4 601 864 байт sha256 `01ce64b837627469b6098919a5261d530e9d9a1f41d91603ac47e0618d7b4a64`; DTB sha256 `a041bab627905b9968bc707789bcdb805322748df345107761d9e7204c031f92`. В `System.map` есть `mt6370_probe`, `mt6370_regulator_probe`, `mt6370_bl_probe`, `mtk_i2c_probe`, `hx83102e_probe`. `fdtget` подтверждает узлы/значения (dtc 1.7.2 местами печатает 4-байтные cell как строки — баг декодера, не DTB).
- Упакован `v17-drm-panel`: tar sha256 `aa0a7e57c21c60316eeead50c083d7f3cc61ba40af0243440dd4b40c6aa38943`, boot sha256 `349409982e106634ad986d79cf98740b724a92d68d314257acaa933212aab478`; файлы в `/root/cheip-smt220/` и share `/root/cheip-os/out/smt220-mainline/` (`README-V17-DRM-PANEL.txt`, `sha256sums-v17-drm-panel.txt`). v15/v16 не тронуты.
- Не проверено на железе; риски: I2C5/MT6370 probe, DSV/BLED, DSI PHY/ULPS/тайминги, возможный EPROBE_DEFER панели при сбое MT6370, отсутствие внешнего PWM и MT6357/DSI I/O регуляторов.
