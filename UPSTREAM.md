# UPSTREAM: как отправить наработки SM-T220 в Omamobile kernel, pmaports и Cheip OS

Дата подготовки: 2026-12-23. Планшет не трогался; всё сделано в отдельных
git worktree от базы.

## 0. База и проверка

- База: `rlf3iii/android-kernel-mt6765-rabbitr1`, ветка
  `gta7litewifi-as-tested`, commit `4736e31b1fb712f8486a85a1bcd069be74f603e1`
  (он же `HEAD` дерева `/root/cheip-smt220/kernel-7.3.5`).
- Чистый worktree: `git -C /root/cheip-smt220/kernel-7.3.5 worktree add
  --detach /tmp/cheip-upstream-wt 4736e31b1fb7`.
- Каждая серия собрана коммитами через `git format-patch` (13 патчей в 6
  сериях) и проверена на чистом worktree:
  `git am --3way <серия>/*.patch` — все 6 серий по отдельности **OK**;
  последовательное применение всех 13 патчей — **OK** (13 коммитов);
  внешние 3 GPU-патча — **OK** (см. `upstream-mbox/VERIFY.txt`).
  `patch -p1 --dry-run` также принимает mbox-файлы (проверено на патче touch).
- Не проверено: полная сборка ядра из чистого worktree только с этими
  сериями (в test19 собран вариант с дополнительными локальными обходами,
  см. §4) и `pmbootstrap`-сборка pmaports (checkout pmaports отсутствует).
  Код драйверов в сериях побайтно совпадает с проверенным в test19, кроме
  исправленного комментария panel (не функционально) и удалённого
  неиспользуемого SPI1_B pinctrl в DTS (см. §4).
- Автор/подпись наших коммитов: `cheipstudio-cmyk <cheipstudio@gmail.com>`;
  три патча взяты из коммитов rlf3iii (`microSD pull-up`, `gen4m wake IRQ`,
  `AF6133E`) — у них сохранён `From: rlf3iii`, но в исходных файлах не было
  `Signed-off-by` rlf3iii. Перед отправкой в upstream попросите rlf3iii
  добавить свою подпись (checkpatch ругается на missing Signed-off-by by
  nominal patch author) либо отправьте их как есть из ветки rlf3iii.

## 1. Что лежит в `upstream-mbox/`

| Серия | Патчей | Темы | Кому |
|---|---:|---|---|
| `01-arm64-dts-gta7litewifi-fixes` | 3 | board DTS: I2C5 100 kHz push-pull; MT6370 IRQ GPIO3 + TCPC IRQ pinctrl; microSD CD pull-up | Omamobile kernel, Cheip OS, pmaports |
| `02-drm-panel-hx83102-gx-hsd` | 2 | DRM panel: GX/HSD HX83102E variant (FT8201AB timings); DTS выбирает его | Omamobile kernel, Cheip OS, pmaports; в mainline Linux — DRM panel + DTS |
| `03-input-touchscreen-ft8201ab` | 2 | Input: новый драйвер FocalTech FT8201AB SPI (+Kconfig/Makefile); DTS touchscreen SPI1_A/MODE_0/6 МГц + pull-up | Omamobile kernel, Cheip OS, pmaports; в mainline Linux — Input + DTS |
| `04-iio-magnetometer-af6133e` | 2 | IIO: новый драйвер Voltafield AF6133E (+Kconfig/Makefile); DTS magnetometer@0c | Omamobile kernel, Cheip OS, pmaports; в mainline Linux — IIO + DTS |
| `05-pmdomain-mt6765-conn` | 1 | pmdomain: MT6765 не держать CONN default-off, чтобы probe снял bus-protection CONSYS | Omamobile kernel, Cheip OS, pmaports; в mainline Linux — pmdomain |
| `06-staging-mtk-connectivity` | 3 | gen4m: обновление EMI base в wlanProbe; WMT: отложить autolaunch до userspace; gen4m: Wi-Fi IRQ wake только при WoWLAN | Omamobile kernel, Cheip OS, pmaports (staging); в mainline — только если ветка staging принята |
| `07-external-drm-imagination-pending` | 3 (не наши) | leow149: system sleep PM ops, in-flight jobs before VM unmap, v1 parameter format | **не подписывать нами**; отдельно автору/в drm-misc; копия только как зависимость для GPU |
| `pmaports-flat/` | 13 | те же 01..06, перенумерованы `0001..0013` для одной директории APKBUILD | postmarketOS pmaports |

Итого наших: **6 серий / 13 патчей**. Внешних GPU-патчей: 3 (leow149).

Каждый патч — одно логическое изменение, subject в формате
`subsystem: ...`, в теле «почему» и «что», `Signed-off-by`; mbox пригоден для
`git am --3way` и `git format-patch`-совместим.

## 2. Куда и в каком виде отправлять

### 2.1. Omamobile kernel (`rlf3iii/android-kernel-mt6765-rabbitr1`)

- Куда: PR (или письма) в `https://github.com/rlf3iii/android-kernel-mt6765-rabbitr1`
  относительно ветки `gta7litewifi-as-tested` (база `4736e31b1fb7`).
  Это тот же fork, на котором построен Omamobile/Rabbit R1 mainline-порт
  SM-T220; ветка `gta7litewifi-features-pr` (`b422b27…`) и
  `gta7litewifi-features` (`cb1614d…`) уже содержат исходные коммиты
  microSD / gen4m wake / AF6133E — их можно взять оттуда, либо использовать
  наши очищенные патчи (в сериях 01/04/06 они разбиты по файлам и
  переоформлены).
- Что: серии `01..06` (13 патчей) одним PR или отдельными PR по темам
  (DTS / panel+touch+iio / pmdomain+connectivity). Серии независимо
  применяются на `4736e31`, но естественный порядок — `01..06`.
- GPU: `07-external-drm-imagination-pending` не наш; если ветка
  `gta7litewifi-gpu-exp` ещё не влита, приложите внешние патчи **с их
  авторством leow149** отдельным PR/WIP, плюс отдельно решите судьбу
  локального GPU DT/DVFS (`&gpu`, OPP, `pvr_devfreq`) — сейчас это
  эксперимент, в апстрим не идёт.
- Что приложить к PR:
  - `upstream-mbox/0[1-6]-*/*.patch`, `upstream-mbox/VERIFY.txt`;
  - `README-7.3.5-test19.txt` (test19: ядро `#15 SMP PREEMPT_DYNAMIC`,
    `7.3.5-android17-0-r1-itskenny0+`) и `sha256sums-7.3.5-test19.txt`;
  - логи test19: `test19-dmesg.txt`, `test19-proc-config.txt` (в
    `out/smt220-mainline/`), ключевые факты: FT8201AB firmware `0x12`,
    AF6133E IIO device3 raw 605/431/284, Wi-Fi ASUS wlan0, USB gadget
    configured, DRM plane allocated by cheip-shell, OVL/RDMA=0; boot
    recovery image SHA `b5a2180e…`;
  - оговорку, что физический палец/глаза не проверены `[Н]` (IRQ25
    зарегистрирован, но без касаний счётчик 0), GPIO1 CMD8/CMD55=0.
- Не отправлять сюда: локальные обходы LK/recovery (`clk_ignore_unused`,
  `lk-dtbo-sink`/`i2c5` rename), `himax_hx83102e_spi.c` отладочные правки,
  `spi1b` pinctrl, экспериментальный GPU devfreq/DT, старые 6.18.9 патчи.

### 2.2. postmarketOS pmaports

- Состояние на 2026-12-23 (проверено по GitLab `postmarketOS/pmaports`
  master; локального checkout нет):
  - существует **vendor**-пакет
    `device/testing/linux-samsung-gta7litewifi/APKBUILD`:
    `pkgname=linux-samsung-gta7litewifi`, `pkgver=4.19.191`, source —
    архив `codeberg.org/lowendlibre/kernel_samsung_gta7litewifi` commit
    `d7b62c296e4b021c1d3d278034038518a5d88d8c`, `config-samsung-gta7litewifi.aarch64`
    и четыре `fix_*.patch`; патчи лежат рядом с APKBUILD, перечислены в
    `source=`, применяются `default_prepare`.
  - `device/testing/device-samsung-gta7litewifi/APKBUILD` зависит от
    `linux-samsung-gta7litewifi`, `deviceinfo` имеет
    `deviceinfo_dtb="mediatek/mt6765"`.
  - **mainline-пакета для 7.3.5 / mediatek-mt6765 в pmaports сейчас нет.**
- Что и куда кладётся для mainline:
  1. Создать/согласовать новый kernel-пакет, например
     `device/testing/linux-postmarketos-mediatek-mt6765/` (имя и flavor
     согласовать с pmOS; не путать с vendor `linux-samsung-gta7litewifi`).
  2. В его директорию положить **плоские** `upstream-mbox/pmaports-flat/0001..0013-*.patch`
     (или те же файлы без mbox-заголовков; GNU `patch -p1` проверен и с
     mbox-заголовком). Добавить их имена в `source=` APKBUILD и
     `sha512sums` (генерируется `pmbootstrap checksum <pkgname>` или
     `abuild checksum`); `prepare()` использует `default_prepare`, который
     применит `*.patch` по порядку. База тарбола — тот же fork commit
     `4736e31`, иначе перебазировать.
  3. Пример скелета (стиль как у `linux-postmarketos-qcom-sm4450`):
     ```apkbuild
     pkgname=linux-postmarketos-mediatek-mt6765
     _flavor=postmarketos-mediatek-mt6765
     pkgver=7.3.5
     pkgrel=0
     arch="aarch64"; _carch="arm64"
     options="!strip !check !tracedeps pmb:cross-native pmb:kconfigcheck-community"
     makedepends="bash bc bison devicepkg-dev findutils flex openssl-dev perl
       gmp-dev mpc1-dev mpfr-dev xz zstd python3 dtc"
     source="
       android-kernel-mt6765-rabbitr1-4736e31b1fb7.tar.gz::https://github.com/rlf3iii/android-kernel-mt6765-rabbitr1/archive/4736e31b1fb712f8486a85a1bcd069be74f603e1.tar.gz
       config-7.3.5-test19
       0001-arm64-dts-mediatek-mt6765-samsung-gta7litewifi-run-I2C5-at-100-kHz.patch
       ... 0013-staging-mtk-connectivity-gen4m-arm-Wi-Fi-IRQ-as-wake-source-only-for-WoWLAN.patch
     "
     builddir="$srcdir/android-kernel-mt6765-rabbitr1-4736e31b1fb7"
     prepare() {
       default_prepare
       install -Dm644 "$srcdir/config-7.3.5-test19" .config
     }
     ```
     (точные `build()`/`package()` — по образцу существующего pmaports
     mainline пакета; `config-7.3.5-test19` — **вся** конфигурация test19,
     включая локальные изменения HZ/ZRAM/AF6133E/LOGO=n — для upstream
     конфиг можно сократить до `omamobile-kernel.config` + фрагмент, но
     тогда перепроверить сборку).
  4. Для mainline-устройства нужен новый/обновлённый device-пакет
     (`device-samsung-gta7litewifi` сейчас тянет vendor kernel);
     `deviceinfo_dtb` должен указывать на
     `mediatek/mt6765-samsung-gta7litewifi`, а не vendor `mediatek/mt6765`.
     Это отдельный PR в pmaports, не входит в kernel mbox.
  5. Firmware: `focaltech_ts_fw_inx.bin` (74 516 Б) и WMT/PowerVR
     firmware — отдельные device/firmware пакеты pmaports; в kernel mbox
     их нет. Для проверки touch на mainline firmware обязан быть доступен
     в `/lib/firmware` (в initramfs test19 он уже лежит).
- Чего нет в mbox для pmaports: initramfs RNDIS/SSH-скриптов, p51 runtime
  tune, `gpu-prime`/Cheip shell; LK/recovery-обходы (`clk_ignore_unused`,
  `lk-dtbo-sink`) остаются вне pmaports-ядра (см. §4).
- Не проверено: `pmbootstrap` сборка/установка и `abuild checksum`; нет
  локального pmaports checkout.

### 2.3. Cheip OS

- Куда: внутренний репозиторий `cheip-os`, каталог
  `devices/samsung-gta7litewifi/kernel/mainline-7.3.5/`.
- Что: `upstream-mbox/` уже лежит в этом каталоге; серии `01..06` (13
  патчей) + `UPSTREAM.md` + `upstream-mbox/VERIFY.txt`. Для Cheip OS это
  тот же набор, что и для Omamobile kernel, плюс сохраняются существующие
  локальные патчи/обходы из `patches/test*.patch` (их не удалять: они нужны
  для загрузки recovery на Samsung LK). Если Cheip OS использует
  pmaports-путь — брать `pmaports-flat/` и config `config-7.3.5-test19`.
- Что приложить: те же test19 артефакты/логи/медиа-пакет
  (`out/smt220-mainline/`), sha256.
- В mainline Linux (если понадобится отдельно от fork): драйверные серии
  (panel, touch, iio, pmdomain, staging-connectivity) идут профильным
  мейнтейнерам (dri-devel, linux-input, linux-iio, linux-arm-msm/
  linux-pm, netdev/linux-wireless для staging); DTS — после появления
  базового board DTS/драйверов в mainline; `lk-dtbo-sink`/`clk_ignore_unused`
  и GPU-эксперимент не отправлять. Это не проверялось и не оформлялось
  отдельно, приоритет — три площадки выше.

## 3. Что именно вошло в каждую серию (файлы и смысл)

1. `01-arm64-dts-gta7litewifi-fixes`
   - `arch/arm64/boot/dts/mediatek/mt6765-samsung-gta7litewifi.dts`:
     I2C5 `clock-frequency=100000` + push-pull; MT6370 IRQ GPIO3 + pinctrl
     GPIO3/GPIO41; microSD CD GPIO1 `bias-pull-up`.
2. `02-drm-panel-hx83102-gx-hsd`
   - `drivers/gpu/drm/panel/panel-himax-hx83102.c`: variant
     `samsung,gta7lite-hx83102e-gx-hsd` (init table + final FT8201AB VDO
     timings 83.667 МГц, 6/8/7, 8/8/248);
   - DTS compatible панели `samsung,gta7lite-hx83102e-liansi` →
     `samsung,gta7lite-hx83102e-gx-hsd` (fallback `himax,hx83102`).
3. `03-input-touchscreen-ft8201ab`
   - новые `drivers/input/touchscreen/focaltech_ft8201ab_spi.c`,
     `Kconfig`/`Makefile` (`CONFIG_TOUCHSCREEN_FOCALTECH_FT8201AB_SPI`);
   - DTS: SPI1_A pull-up, touchscreen node на `focaltech,ft8201ab` /
     `focaltech,fts`, 6 МГц, MODE_0 (без cpha/cpol), reset GPIO172,
     IRQ GPIO10, прошивка `focaltech_ts_fw_inx.bin`.
4. `04-iio-magnetometer-af6133e`
   - новые `drivers/iio/magnetometer/af6133e.c`, `Kconfig`/`Makefile`
     (`CONFIG_AF6133E`);
   - DTS `magnetometer@c` (`voltafield,af6133e`) на I2C1.
5. `05-pmdomain-mt6765-conn`
   - `drivers/pmdomain/mediatek/mt6765-pm-domains.h`: у CONN убран
     `MTK_SCPD_KEEP_DEFAULT_OFF`, чтобы `scpsys_power_on()` выполнился на
     probe и снял `INFRA_TOPAXI_PROTECTEN` (CONSYS).
6. `06-staging-mtk-connectivity`
   - `gen4m/.../gl_init.c`: обновление `gConEmiPhyBaseFinal/SizeFinal` в
     `wlanProbe()`;
   - `wmt/.../wmt_autolaunch.c`: отложить `wmt_klaunch_start()` до late
     init/userspace (`wmt_drv.launch=1`), не вызывать BT ready callback;
   - `gen4m/.../gl_cfg80211.c`, `hif/axi/axi.c`, `hif/axi/include/hif.h`:
     arm/disarm Wi-Fi IRQ как wake source только при WoWiFi/WoWLAN.

## 4. Что остаётся только у нас / не идёт в апстрим-серии

- **Samsung LK/recovery-обходы** (нужны только для загрузки с recovery и
  stock dtbo[0]; в серии 01 намеренно **не** включены):
  - `bootargs = "console=tty0 clk_ignore_unused"` (в тестовом дереве;
    в базе `console=tty0`);
  - `lk-dtbo-sink { i2c5: i2c5-sink { }; }` в board DTS и глобальное
    переименование метки `i2c5` → `i2c5_bus` в `mt6765.dtsi` и четырёх
    других board DTS (`mt6762g-xiaomi-dandelion`, `mt6765-lenovo-tb-x606f`,
    `mt6765-nokia-roo`, `mt6765-rabbit-r1`), чтобы stock overlay не попал
    на реальный контроллер. В 01 исправления I2C5/MT6370 применены к
    исходному `&i2c5`.
- **GPU/PVR эксперимент** (в серии не включён):
  - локальные `drivers/gpu/drm/imagination/pvr_devfreq.c/.h`,
    `pvr_device.h` (`vcore_vote`), `pvr_drv.c` (вызов devfreq),
    `Kconfig`/`Makefile` (`PM_DEVFREQ`), `clk-mt6765.c`
    (`CLK_SET_RATE_PARENT` для `CLK_TOP_MFG_SEL`);
  - board DTS `&gpu` → `img,img-rogue`, MFG PLL/power domains, OPP table
    (`400/500/680 МГц`) и комментарий `EXPERIMENT (not proposed)`;
  - `07-external-drm-imagination-pending` — три внешних патча leow149
    (author сохранён), не наши; без них и без ревизии `pvr_devfreq`
    GPU-режим не является готовым апстрим-кандидатом.
- **`drivers/input/touchscreen/himax_hx83102e_spi.c`**: отладочные правки
  test10/11 (HX_CHUNK 24, power reset, логи/чтения) относятся к другому
  BOM (Himax), текущая плата — FocalTech; в серию не включены.
- **Неиспользуемый SPI1_B pinctrl** (`gta7_spi1b_pins`,
  `pinctrl-names="default","spi1b"`, `pinctrl-1`) из тестового DTS убран:
  драйвер/плата используют SPI1_A (GPIO25–28).
- **Старые 6.18.9 патчи** `0001-board-dts-v8-dtb.patch`,
  `0002-drm-dts-backport.patch`, `0003-v17-mt6370-panel-power.patch` — не
  для 7.3.5; остаются только в архиве.
- **Не kernel**: initramfs RNDIS/SSH/udev/usb gadget scripts, `fix-alpha-fs`,
  runtime-tune p51 (`zram/lz4`, `schedutil rate_limit_us=4000`), Cheip shell
  и PRIME-патч из `gpu-prime/`, медиа-пакет; firmware blobs
  (`focaltech_ts_fw_inx.bin`, PowerVR `rogue_22.87.104.18_v1.fw`, WMT
  firmware) не распространяются в kernel mbox.
- **Конфиг**: `config-7.3.5-test19` (HZ=1000, ZSWAP=y default off, LOGO=n,
  audit §8.1 и т.д.) — локальный конфиг test19; для апстрима/нового
  pmaports-пакета решить отдельно (аудит §9 сам рекомендовал HZ=250,
  `ZSWAP=n`, а удаление deadweight §8.2 оставлено на test20).
- **checkpatch**: чистых ошибок нет, кроме missing Signed-off-by by nominal
  author у трёх патчей, унаследованных от rlf3iii (см. §0), и обычных
  предупреждений на длинные строки vendor-таблиц/`msleep<20` в новых
  панельном/тач-драйверах; при отправке в mainline Linux их стоит
  разобрать с мейнтейнерами.

## 5. Приложение: что приложить к любому запросу

- Серии: `upstream-mbox/01..06/*.patch`, `upstream-mbox/VERIFY.txt`,
  `upstream-mbox/pmaports-flat/` (для pmaports).
- Тестовая база/логи: `out/smt220-mainline/README-7.3.5-test19.txt`,
  `sha256sums-7.3.5-test19.txt`, `test19-dmesg.txt`,
  `test19-proc-config.txt`, `test19-pstore-console.txt`, метаданные
  `test19-fps-trace.txt`.
- SHA test19: recovery `b5a2180ec79b5f9098b1b5958ff8323805c776a92fcca0e0ac6dc1e3451e7d8b`;
  Image `9ed116f51664b53a7b005e433a1f6d2cb42d43a546d08a604c9b6e344e4275b0`;
  DTB `f15ef02521dd536b2406ab5aea32ca16759e170d1419c60a594ca06492b1f1b8`;
  initramfs `6b556ee189ba49da1706e36c33e327742ab4b87efd1f9851e10f28ed719e2e99`.
- Тестовое железо/условия: Samsung Galaxy Tab A7 Lite Wi-Fi (SM-T220),
  boot с recovery (`mmcblk0p39`), Wi-Fi ASUS, USB RNDIS, touch FT8201AB
  (IRQ25), панель GX/HSD HX83102E, GPU PowerVR GE8320 (PRIME, Skia) —
  **физический палец/глаза `[Н]`**, проверено через uinput/DRM scanout.
  Для mainline Linux дополнительно нужны DT bindings для новых
  touch/AF6133E (в серии их пока нет) и ревизия staging-драйверов
  мейнтейнерами.
