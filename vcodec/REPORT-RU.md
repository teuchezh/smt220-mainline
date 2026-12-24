# SM-T220 (MT6765/MT8768T) — аппаратный видеодекодер Vcodec: осуществимость и порт

**Дата:** 2026-12-21  
**Каталог:** `/root/cheip-os/out/smt220-research/vcodec/`  
**Статус:** 2026-12-23 — **§8: mainline test21 H.264 декодер работает**
(bit-exact 720p, 133 fps; ядро прошито, chroot на планшете). **2026-12-24 —
§11: 1080p60 H.264 достигнут на экране (vplay_drm + DRM/KMS YUYV).** Разделы 1–7 —
исходное офлайн-исследование 2026-12-21 (до сборки/прошивки).

---

## 1. Короткий вердикт

| Путь | Вердикт | Объём/срок (оценка) | Главные риски |
|---|---|---|---|
| **(a) Vendor 4.19 alpha kernel** (уже прошит) | **Осуществимо уже сейчас.** Драйвер `/dev/Vcodec` встроен, пробился и отвечает на ioctl; не хватает только device-нод и 32-битного Android chroot с vendor-библиотеками. H.264 на том же MT6765 (TCL30SE) доведён до bit-exact 720p 105 fps. | 1–2 дня: chroot + тест `vdtest`/`vdpipe`, без пересборки ядра | 32-битные system-libs (в `vendor.img` их нет; нужен system T220 или TCL Android 12 VNDK31); проприетарные блобы; 5 МБ contiguous/ION; живой LOCKHW ещё не запускался |
| **(b) Mainline 6.18.9** | **Реалистично, но это отдельный проект среднего объёма.** Базовые IOMMU/clock/pmdomain/DT-узлы уже есть; нужны staging `mtk-ion-compat` + `mtk-vcodec-compat`, SMI larb1 gen2/arbiter, DTS-узел vcodec, `CONFIG_COMPAT/CMA/DMABUF_HEAPS/MFD_SYSCON/STAGING`, 32-битный chroot. Патчи готовы (0001–0005), но **не собраны**. | 3–6 рабочих дней после того, как DRM/IOMMU стабильны; R1-стек ~3000 строк + 100 строк SMI | larb1 gen2/NONSEC_CON + IOMMU (без IOMMU R1-стек не работает); CMA (сейчас `CONFIG_CMA=n`); 32-битный bionic/системные libs; API 6.18.9 vs 7.3.9 (мелкие правки при сборке); координация с DRM-агентом (общий M4U/SMI) |
| **Альтернатива для mainline: TCL-lean `casper-vcodec` + `casper-ion`** | **Рекомендуемый первый шаг для mainline.** Уже проверен на TCL30SE (тот же MT6765) на mainline 7.1: H.264 720p bit-exact, 105 fps. Не требует IOMMU/SMI-патча (сам чистит NONSEC_CON и включает клоки), ~790 строк. | 1–2 дня на адаптацию/сборку под 6.18.9 + chroot-тест | только декодер H.264 (без энкодера/Codec2 HAL); нужны физически непрерывные буферы (CMA 32–64 МБ); TCL-код писался под 7.1, не 6.18.9 |

**Итог:** видео декодер на SM-T220 реален через 32-битные stock-библиотеки
MediaTek. Для быстрого результата на текущем ядре — путь (a); для mainline —
сначала lean-путь `casper-vcodec`, затем при необходимости полный R1-стек ради
энкодера/Codec2 HAL. VP9 аппаратно **нет** (vendor `libvp9dec_sa.ca7.so` —
ARM32 software, `VP9SwDec*`); VP8 в конфиге T220 закомментирован. H.264 —
подтверждён на TCL; HEVC — библиотека и `driverIntf="proprietary"` есть, но
bit-exact на TCL/R1 не подтверждён, требует отдельной проверки.

---

## 2. Собранные факты

### 2.1 Планшет (vendor 4.19.191, postmarketOS rootfs)
- `/proc/devices`: `160 Vcodec`, `126 ion`, `499 binder`, `107 ashmem`.
- `/sys/class/Vcodec/Vcodec/dev = 160:0`, `/sys/class/Vcodec2/Vcodec2/dev = 160:1`;
  `/sys/class/misc/ion/dev = 10:126`.
- Платформенный драйвер `Vcodec` привязан к `17000000.venc_gcon`; в
  `/proc/interrupts` два `MT_SYSIRQ Vcodec` (SPI 230 и 233).
- `CONFIG_MTK_VIDEOCODEC_DRIVER=y`, `CONFIG_COMPAT=y`, `CONFIG_MTK_M4U=y`,
  `CONFIG_MTK_SMI=y`, `CONFIG_MTK_ION=y`; **`CONFIG_DEVTMPFS` не установлен**,
  `/dev` — tmpfs 10 МБ, поэтому ноды `/dev/Vcodec`, `/dev/ion`, `/dev/binder`
  не созданы (initramfs pmOS создаёт только фиксированный набор).
- **Безопасный живой тест:** создал/удалил в `/dev` временную ноду
  `/dev/Vcodec c 160 0`; `VCODEC_GET_CORE_NUMBER` (`0x40044d31`) вернул
  `8` (syscall ret 255 = штатный `0xFF` вендорного драйвера); `VCODEC_MB`
  принят; `MFV_TEST_CMD` не реализован (default case). `runtime_status`
  оставался `suspended` до и после, dmesg только `vcodec_open/release`,
  без oops. Подробно: `evidence/safe-tablet-test.txt`,
  скрипт `evidence/vcodec_probe.py`.
- LOCKHW/реальное декодирование на планшете **не запускалось** (включает
  питание VPU/клоки — только в следующий сеанс с согласия пользователя).
- `/vendor` не смонтирован, 32-битных библиотек/NDK на rootfs нет; `/` —
  21.4 ГБ, свободно 16.4 ГБ, `python3` есть.

### 2.2 Vendor image SM-T220 (`/root/vendor.img`)
- ext2 588 МиБ, sha256 `afc88aed…a42452`, Android 12 / SDK 31 / VNDK 31
  (T220XXSAEYE4), ABI `arm64-v8a,armeabi-v7a,armeabi`.
- В `/etc/init/android.hardware.media.c2@1.2-mediatek.rc` запускается
  **32-битный** HAL `android.hardware.media.c2@1.2-mediatek` (64-битный
  `-64b` бинарь есть, но не используется).
- `/etc/mtk_platform_codecs_config.xml`: `driverIntf="proprietary"` для
  `c2.mtk.avc.decoder`, `c2.mtk.hevc.decoder`, `c2.mtk.mpeg4/h263.decoder`,
  `c2.mtk.avc.encoder` и др.; VP8/VP9 там не включены.
- Ключевые 32-битные библиотеки в `/lib`: `libvcodecdrv.so` (1.1 МБ, только
  32-бит), `libvcodec_utility.so`, `libvcodec_oal.so`, `libh264dec_{sa,sd,se}.ca7.so`,
  `libHEVCdec_sa.ca7.android.so`, `libvp8dec_sa.ca7.so`, `libvp9dec_sa.ca7.so`,
  `libh264enc_sa.ca7.so`, `libhevce_sb.ca7.android.so`, `libcodec2_mtk_vdec.so`,
  `libion_mtk.so`, `libion_ulit.so` и др. 64-битного `libvcodecdrv.so` нет;
  64-битный `libcodec2_mtk_vdec.so` содержит V4L2-путь.
- `libvp9dec_sa.ca7.so` экспортирует `VP9SwDecOpen/Destroy/ThreadWaitDone/...`
  — это ARM32 **software** VP9. `libvcodecdrv.so` dlopen-ит
  `/vendor/lib/libh264dec_sa.ca7.so`, `libHEVCdec_sa.ca7.android.so`,
  `libvp8dec_sa.ca7.so`, `libvp9dec_sa.ca7.so` и др.
- Полный dependency closure: `evidence/vendor-libs-closure.tsv`,
  `evidence/vendor-deps-closure.txt`, разбор —
  `evidence/vendor-image-analysis.md`. Кратко:
  * `libvcodecdrv.so` (32): 16 vendor-библиотек + 11 system-библиотек
    (`libc.so`, `libm.so`, `libdl.so`, `liblog.so`, `libcutils.so`, `libion.so`,
    `libc++.so`, `libbase.so`, `libutils.so`, `libhidlbase.so`, `libunwindstack.so`);
  * `libcodec2_mtk_vdec.so` (32/64): 16 vendor + 24 system-библиотеки
    (`libui.so`, `libcodec2.so`, `libstagefright_foundation.so`,
    `libdmabufheap.so`, `libhidlbase.so`, `libion.so`, ...);
  * **системных библиотек в `vendor.img` нет** (это vendor-раздел), нужен
    system-раздел T220 Android 12 или совместимый бандл TCL30SE Android 12
    (VNDK 31, `/srv/android/system/lib`), либо сборка из AOSP.
- В `vendor.img` есть симлинки `/lib/libmtk_drvb.so -> mt6765/libmtk_drvb.so`,
  `libdpframework.so`, `libpq_prot.so` — при копировании в chroot их нужно
  сохранять.
- Все ELF — проприетарные Samsung/MediaTek; в этот каталог они **не
  копировались** (только манифест размеров/хэшей/зависимостей).

### 2.3 Что уже есть в mainline 6.18.9
- `clk-mt6765-vcodec.c`, PM-домен `MT6765_POWER_DOMAIN_VCODEC`,
  `mtk_iommu.c` с `mt6765_data` (`mediatek,mt6765-m4u`), `mtk-smi` common
  для MT6765, `mt6765.dtsi` с `vcodecsys`, `smi_larb1`, `iommu`,
  `mt6765-larb-port.h` — всё присутствует в shared-дереве.
- Чего не хватает в 6.18.9:
  1. staging `mtk-ion-compat` (legacy `/dev/ion`, 32-bit compat, M4U IOVA,
     DMA-heaps `mtk_mm`/`mtk_mm-uncached`);
  2. staging `mtk-vcodec-compat` (`/dev/Vcodec`, ABI 4.19, encoder+decoder);
  3. SMI `mt6765-smi-larb` сейчас указывает на старый `mtk_smi_larb_mt8167`
     (неверный MMU_EN) и не имеет MT6765 ostd/arbiter — нужен патч 0003;
  4. DTS-узел `video-codec@17020000` (disabled в dtsi + `status="okay"` в board);
  5. конфиг: сейчас `CONFIG_COMPAT=n`, `CONFIG_CMA=n`, `CONFIG_MFD_SYSCON=n`,
     `CONFIG_DMABUF_HEAPS=n`, `CONFIG_STAGING=n`.
- Shared-дерево уже содержит 26 MT6765-патчей (DRM/M4U/SMI/clock), но
  staging-совместимости и vcodec-узла нет.

---

## 3. Путь (a): vendor 4.19 alpha — что делать
1. `mknod /dev/Vcodec c 160 0; chmod 666 /dev/Vcodec` (и при необходимости
   `/dev/Vcodec2 c 160 1`, `/dev/ion c 10 126`) — на vendor-ядре ноды
   создаются вручную (DEVTMPFS=n); проверено безопасно.
2. Собрать 32-битный chroot `/srv/android`:
   - распаковать `vendor.img` (с симлинками) в `/srv/android/vendor`;
   - положить system-библиотеки Android 12 (T220 system или TCL `/srv/android/system/lib`)
     и `/system/bin/linker` (32-битный bionic linker);
   - взять готовые `vdtest`/`vdpipe` (TCL, NDK r27c API31) или собрать
     `patches/tcl-lean/*.c` с NDK; добавить `logshim.so` и тестовый H.264
     (`plan/sample-320x240.h264`).
3. Запустить `vdtest` в chroot (см. `plan/run-t220-chroot-test.sh`), без
   звука; сырые кадры сравнить с ffmpeg `framemd5` на планшете (не гнать raw
   по Wi-Fi). Затем `vdpipe` + 720p, замерить fps/CPU.
4. Аудио/дисплей не трогать; `hwplay`-обвязку и mpv подключать после
   успешного `vdtest`.
- Ограничения: ядро 4.19 alpha, не mainline; 32-битный chroot — костыль,
  но рабочий (так сделано на TCL). Для 64-битного плеера — pipe от
  32-битного `vdpipe` к 64-битному mpv (`rawvideo`), как на TCL.

## 4. Путь (b): mainline 6.18.9 — патчи и план
Артефакты:
- `patches/0001-staging-add-mtk-ion-compat.patch` — R1 `mtk-ion-compat`
  (5 файлов), адаптация: `kzalloc_obj` → `kzalloc(sizeof, GFP_KERNEL)`,
  `MODULE_IMPORT_NS("DMA_BUF_HEAP")`.
- `patches/0002-staging-add-mtk-vcodec-compat.patch` — R1 `mtk-vcodec-compat`
  (актуальная версия с фиксом 8b6176ad; `kzalloc_obj` заменён).
- `patches/0003-memory-mtk-smi-mt6765-gen2-larb-arbiter.patch` — SMI larb1
  gen2 (`mtk_smi_larb_mt6765`, ostd, `cmd_thrt=0x370223`) + common init
  таблица (12 пар).
- `patches/0004-arm64-dts-mt6765-add-vcodec-node.patch` — узел
  `video-codec@17020000` (venc/vdec reg, IRQ 230/233, clocks, iommus 9 портов,
  power-domain, `mediatek,vcodecsys`, `status="disabled"`).
- `patches/0005-iommu-mt6765-native-faults.patch` (опционально) — внятные
  сообщения о fault'ах MT6765 IOMMU.
- `plan/config-fragment.txt`, `plan/t220-vcodec-enable.dtsi`,
  `plan/PLAN-R1-PORT.md`, `plan/PLAN-TCL-LEAN-ALT.md`,
  `plan/wrapper-test-plan.md`, `plan/run-t220-chroot-test.sh`.
- `patches/tcl-lean/` — исходники TCL `casper-vcodec.c`, `casper-ion.c`,
  `vdtest.c`, `vdpipe.c`, `logshim.c` (рекомендуемая lean-альтернатива).

Проверка применимости: патчи 0001→0005 последовательно применились `patch -p1`
на копии затрагиваемых файлов 6.18.9; **сборка не выполнялась** (нельзя
собирать в shared-дереве, а отдельное дерево не разворачивалось). Перед
прошивкой собрать в своей копии/`O=` каталоге, устранить возможные мелкие
ошибки API 6.18.9 vs 7.3.9.

Зависимости/условия:
- **IOMMU/SMI обязательны для R1-стека**: `mtk-ion-compat` отдаёт IOVA через
  IOMMU-привязанный vcodec-девайс; SMI gen2 выставляет `F_MMU_EN` в
  `NONSEC_CON` для портов. Если IOMMU не поднимется — R1-стек не заработает
  (в отличие от casper-lean, который сам чистит NONSEC_CON и работает без
  IOMMU).
- **CMA**: `CONFIG_CMA=y`, 32 МБ минимум (5 МБ bitstream + кадры в ION);
  при 1080p/нескольких инстансах `cma=64M/128M`. Сейчас в config-v7 CMA=n.
- **32-битный userspace**: `CONFIG_COMPAT=y` обязателен для 32-битных
  ioctl'ов и запуска 32-битного chroot; system libs и linker — те же, что в
  пути (a). R1 для Android Codec2 HAL дополнительно патчил 5 библиотек
  (`patchelf --add-needed libr1_codec2_shim.so`) из-за трёх изменившихся
  символов Android 12 → 13+; для прямого `libvcodecdrv` (TCL-подход) это не
  нужно, только `logshim`.
- **H.264** — основной подтверждённый кодек; **HEVC** — библиотека и
  `driverIntf="proprietary"` есть, но нужен bit-exact тест; **VP9/VP8** —
  не аппаратные, оставить software ffmpeg (4 потока ~90 fps 720p на TCL).
- **Энкодер** — R1-стек поддерживает H.264 VENC, но на T220 не проверялся.

## 5. Рекомендуемые следующие шаги (когда вернётся пользователь)
1. **Сейчас, без прошивки:** собрать на хосте chroot-бандл с T220 vendor
   libs + Android 12 system libs (TCL bundle как база), скопировать на
   планшет, запустить `vdtest` на vendor 4.19 (с нодами `mknod`, без звука) —
   это проверит железо/библиотеки/ION/драйвер за один сеанс. Риск: включается
   питание VPU; делать под присмотром, иметь запасной boot.img (не требуется,
   ядро не меняется).
2. Если нужен mainline: сначала портировать `casper-vcodec` + `casper-ion`
   (TCL-lean) как внешние модули на 6.18.9, включить `CONFIG_COMPAT/CMA`,
   проверить H.264; это даёт быстрый рабочий декодер без IOMMU/SMI-зависимости.
3. Параллельно/потом — применить патчи 0001–0004 (и 0005) на своей копии
   6.18.9, собрать, проверить `dmesg` IOMMU/SMI/vcodec, `r1-vcodec-test32`,
   `vdtest`/`vdpipe`; при желании — полный Android Codec2 HAL (R1 commit
   4042e1937621 как референс) и 64-битный mpv через pipe.
4. HEVC/энкодер тестировать отдельно после стабильного H.264; VP9 не ждать.

## 6. Риски и ограничения (сводно)
- **Vendor blobs**: проприетарные, лицензионно не распространяются; в
  результатах только манифест/хэши/зависимости. Копировать только локально.
- **32-bit bionic/system libs**: главный практический барьер; `vendor.img`
  самодостаточен только частично. Нужен system T220 или совместимый TCL
  Android 12 VNDK31; возможны несовпадения символов (для прямого
  `libvcodecdrv` минимальны).
- **larb1 gen2/NONSEC_CON**: на TCL bootloader оставлял все 11 NONSEC_CON
  bit0=1 → «Fail to Fetch Barrel shifter»; casper чистит их, R1-стек
  полагается на gen2 SMI+IOMMU. Ошибка здесь даёт фолты/зависание.
- **CMA/фрагментация**: 5 МБ contiguous bitstream; без CMA/высоких order
  возможно `ENOMEM`/flaky; поднять CMA.
- **6.18.9 vs 7.3.9**: патчи не компилировались; возможны мелкие правки
  dma-buf/ioctl compat/структур; сборка только в своей копии.
- **DRM/panel-агент**: общий M4U/SMI и power-domain VCODEC; изменения
  `mt6765.dtsi` (0004) и `mtk_iommu.c` (0005) применять после согласования,
  не ломая текущую DRM-работу.
- **VP9**: аппаратного нет — не тратить бюджет; **HEVC/encoder**: не
  подтверждены на T220.
- **Безопасность теста**: живой LOCKHW/декодирование на планшете не
  выполнялось; всё, что запускалось, ограничено открытием `/dev/Vcodec` и
  metadata-ioctl (runtime PM остался suspended).

## 7. Артефакты
- `evidence/safe-tablet-test.txt`, `evidence/vcodec_probe.py`
- `evidence/vendor-image-analysis.md`, `evidence/vendor-libs-closure.tsv`,
  `evidence/vendor-deps-closure.txt`
- `evidence/kernel-config-relevant.txt`, `evidence/source-audit.md`
- `patches/0001..0005*.patch`, `patches/README.md`, `patches/r1-ion-ged-test.c`,
  `patches/tcl-lean/*`
- `plan/PLAN-R1-PORT.md`, `plan/PLAN-TCL-LEAN-ALT.md`,
  `plan/wrapper-test-plan.md`, `plan/config-fragment.txt`,
  `plan/t220-vcodec-enable.dtsi`, `plan/run-t220-chroot-test.sh`,
  `plan/sample-320x240.h264`

---

## 8. 2026-12-23: mainline 7.3.5-test21 — рабочий аппаратный H.264 декодер

**Статус:** декодер работает на mainline, H.264 320x240 и 720p — bit-exact
против ffmpeg; 720p 120 кадров: **133.1 fps** (без вывода в pipe) / 55.5 fps
через `vdpipe | md5sum`, 0 ошибок декодирования. Ядро test21 (#19) собрано,
прошито в p39, обычный `reboot` остаётся в mainline recovery
(`gta7_reboot.next=recovery`), Wi-Fi/USB/SSH/cheip GPU живы. Звук не
тестировался; p51 не менялся; up_param не трогался.

### 8.1 Что оказалось в дереве и что реально собрано

При осмотре `/root/cheip-smt220/kernel-7.3.5` выяснилось, что **полный
R1-стек из 0001–0005 уже присутствует в базовом коммите** дерева и
скомпилирован в текущем `.config`:
- `drivers/staging/mtk-ion-compat` и `mtk-vcodec-compat` (в `drivers/staging`
  и `System.map` как initcalls `mic_init`, `vcodec_driver_init`);
- `drivers/memory/mtk-smi.c` — `mtk_smi_larb_mt6765` (gen2 general + ostd +
  `cmd_thrt=0x370223` + `mtk_smi_common_mt6765_init`);
- `drivers/iommu/mtk_iommu.c` — `mt6765_iommu_isr`;
- `mt6765.dtsi` — узел `vcodec: video-codec@17020000` (`status="disabled"`);
- `.config`: `CONFIG_COMPAT=y`, `CONFIG_CMA=y`, `CONFIG_DMABUF_HEAPS=y`,
  `CONFIG_MFD_SYSCON=y`, `CONFIG_STAGING=y`, `CONFIG_MTK_ION_COMPAT=y`,
  `CONFIG_MTK_VCODEC_COMPAT=y`, `CONFIG_MTK_SMI=y`, `CONFIG_MTK_IOMMU=y`.

На test20e `/dev/ion` уже создавался (`10:259`), но `/dev/Vcodec` не было,
т.к. узел был disabled. Поэтому отдельный лёгкий `casper-vcodec`/`casper-ion`
не собирался: `casper-ion` конфликтует с уже встроенным `/dev/ion` R1, а
R1-стек уже готов к включению. Это fallback, разрешённый планом; фактически
понадобились две правки:
1. board DTS `mt6765-samsung-gta7litewifi.dts`: `&vcodec { status = "okay"; };`;
2. `.config`: `CONFIG_CMA_SIZE_MBYTES=32 -> 64` (CMA 64 МБ; `CmaTotal=65536 kB`).

Сборка: `make ARCH=arm64 LLVM=1 O=/root/cheip-smt220/kbuild-7.3.5 -j8 Image.gz mediatek/mt6765-samsung-gta7litewifi.dtb` (test21, #19,
`Wed Dec 23 21:18:35 UTC 2026`). Initramfs и cmdline (с `gta7_reboot.next=recovery`)
взяты из test20e без изменений; ядро/DTB в recovery упакованы через
`make-test21-image.py` (копия в share).

### 8.2 Прошивка и загрузка

- `recovery-7.3.5-test21.img` sha256
  `44d85c4eaa4617b50078f5a195c5f93b1ba8a4069ac543c595fc1cdaa7fc4f31`,
  `smt220-7.3.5-test21-recovery.tar` sha256
  `4ead5509aa42bbb3224316a6491d0ed928af0f5d015e0e7a00800f72e893aad2`.
- Прошито p39 `dd bs=1M conv=fsync`, readback sha256 совпал.
- Обычный `reboot`: `uname -r` `7.3.5-android17-0-r1-itskenny0+` (#19),
  cmdline `gta7_reboot.next=recovery`, `/sys/module/gta7_reboot/parameters/next=recovery`.
- Новый DHCP IP: **192.168.1.227**; SSH root:<redacted> :22, wlan0 up, USB UDC
  `configured`, usb0 172.16.42.1, cheip-shell PID 664 (DRM plane allocated by
  cheip-shell), экран включался (brightness 1501, bl_power=0; cheip может
  погасить по таймауту).
- После старта: `/dev/Vcodec` (`10:262`), `/dev/ion` (`10:259`), драйвер
  `17020000.video-codec` привязан к `mtk-vcodec-compat`, runtime_status
  `suspended`; `/dev/dma_heap/{mtk_mm,mtk_mm-uncached,system,cma...}`.
  `dmesg` при загрузке: `platform 17020000.video-codec: Adding to iommu group 0`;
  старые boot-fault'ы `mtk-iommu ... larb=0 port=0` (были и на test20e);
  новых fault'ов/ошибок при тестах декодера нет.

### 8.3 32-битный Android chroot (без изменения p51)

Готовый chroot лежит на планшете в **`/tmp/android`** (RAM, ~12 МБ, 46
файлов; после ребута пропадает). Это 32-битный Android 12.1 runtime:
- vendor 32-bit libs — из `/root/vendor.img` (замыкание `libvcodecdrv` +
  `libh264dec_sa/sd/se.ca7`, `libHEVCdec_sa`, `libvp8dec_sa`, `libvp9dec_sa`,
  `libmtk_drvb` symlink на `mt6765/` и др., 23 vendor-библиотеки);
- system 32-bit libs, которых нет в `vendor.img` — из **phhusson
  treble_experimentations v416** `system-squeak-arm32_binder64-ab-vanilla.img.xz`
  (Android 12.1/SDK32, `armeabi-v7a`; sha256 xz
  `99491450941338287e7f2f2d5e4ad70da075f2421c97096fa625013092480074`):
  `/system/bin/linker` и `/apex/com.android.runtime/lib/bionic/{libc,libm,libdl,libdl_android}.so`
  из `com.android.runtime.apex`, а также `libbase`, `libc++`, `libcutils`,
  `libhidlbase`, `libion`, `liblog`, `libunwindstack`, `libutils`,
  `ld-android`, `libcgrouprc`, `libprocessgroup`, `liblzma`, `libvndksupport`
  из `/system/lib`;
- тесты — готовые TCL `vdtest`, `vdpipe`, `liblogshim.so` (NDK r27c API31,
  32-bit ARM); исходники TCL — `School-User/TCL30SE-Linux` (там же
  `mtk-ref/{val_types_public.h,vdec_drv_if_public.h}`).

Узлы в chroot: `mknod dev/Vcodec c 10 262`, `dev/ion c 10 259`, `dev/null`
(или bind `/dev`), `/proc` смонтирован внутрь chroot (без него bionic
падает: `unable to stat "/proc/self/exe"`). Рабочая команда:

```sh
env -i LD_LIBRARY_PATH=/vendor/lib:/system/lib:/apex/com.android.vndk.v31/lib:/apex/com.android.runtime/lib/bionic:/vendor/lib/hw \
  LD_PRELOAD=/data/liblogshim.so \
  chroot /tmp/android /data/vdpipe < /data/in.h264 > /data/out.nv12
```

Репозиторий `vcodec` не содержит проприетарных ELF; рецепт сборки chroot
(`test21/make_chroot.py`), манифест файлов/хэшей (`test21/chroot-manifest.txt`)
и логи лежат в `test21/`. Хост-архив chroot (с vendor libs) — только локально:
`/tmp/android_chroot.tar.gz`, sha256
`f1280f3a7c71ab5642f26d3f3d2bb8ce110497fae6b62e0fa84a7219724d7b92`.

### 8.4 Результаты теста H.264

| Тест | Результат |
|---|---|
| `vdtest` 320x240 (`sample-320x240.h264`, 20 кадров) | `create/init/deinit/release` = 0, 20 кадров, 196.9 fps; в логе vendor-библиотеки повторяются `Decode Error ... MC (19/19,14/14) 0x40` (см. примечание) |
| `vdpipe` 320x240 | 20 кадров NV12, **20/20 bit-exact** против ffmpeg; md5 `5c6035b7087e3e7d5bdca5d52edd254c` (hw = sw); 0 ошибок; 0.07 с = **306.8 fps** |
| `vdpipe` 720p (`test21/test720.h264`, 120 кадров, x264 main 3.1, 30 fps, без B) | NV12 165,888,000 байт; **md5 hw = sw = `d8741b9385f835799ed59371e97985ae`**; 0 ошибок; через `md5sum` pipe 2.16 с = **55.5 fps**, CPU ~2.22 с/2.21 с (≈100% одного ядра, включая md5sum); в `/dev/null` 0.90 с = **133.1 fps**, CPU 0.62 с/0.95 с (≈65% одного ядра) |
| `vdpipe` 1080p30 (`test21/test1080p30.h264`, 120 кадров, High 4.1, ~10.4 Мбит/с) | декодер отдаёт 1920x1088 (8 лишних строк); после кропа до 1080: **120/120 bit-exact** (md5 hw = sw `f91a9f4c...`), 0 ошибок; в `/dev/null` **71.4 fps** (1.68 с), CPU 0.93 с/1.73 с ≈54% одного ядра; с кропом+md5sum 39.5 fps; `vdpipe | md5sum` без кропа 29.2 fps |
| `vdpipe_hevc` 1080p (`test21/test1080_hevc.ivf`, 60 кадров Main, libx265) | **не работает:** decoder init 1920x1088, но 0 кадров, `Decode Slice Error -1`, `ion_custom_ioctl c0084906 ENOTTY`; software benchmark md5 `2acdd012...`; нужен отдельный разбор HEVC/ION |
| Kernel/runtime | после тестов `runtime_status=suspended`, новых iommu/smi/vcodec ошибок в dmesg нет; GPU/PVR не участвует |

Примечание: `vdtest` использует упрощённый разбор AU и на этом семпле
получает MC-ошибки, но `vdpipe` (тот же 32-битный `libvcodecdrv`) выдаёт
bit-exact кадры без ошибок; ориентироваться на `vdpipe`/сравнение md5.

### 8.5 Что осталось / ограничения

- `/tmp/android` — в RAM; для постоянного хранения нужен перенос chroot на
  p51/раздел (с бэкапом) или распаковка `android_chroot.tar.gz` при старте.
- Проверены H.264 320x240 и 720p (main profile, без B); 1080p, HEVC, энкодер,
  direct Codec2 HAL и mpv-пайплайн `vdpipe | mpv rawvideo` — не проверялись.
- `vdtest`-ошибки MC требуют отдельного разбора (вероятно, подготовка AU в
  самом `vdtest`, а не декодер).
- Логи `BWC: Open SMI(/dev/MTK_SMI)` — это опциональный bandwidth-контроллер,
  на декодирование не влияет.

### 8.6 Дополнение 2026-12-24: 1080p H.264 и попытка 1080p HEVC

Подробности и логи: `test21/md5-compare-1080p.txt`, `vdpipe-1080p*.log`,
`hevc-1080p*.log`, исходники тестов/фильтра кропа в `test21/`.

- **1080p H.264:** 120 кадров High-профиля, ~10.4 Мбит/с (30 fps) и
  ~12.1 Мбит/с (60 fps), libx264, без B-кадров. Вендорный декодер
  возвращает `PicHeight=1088`, поэтому штатный `vdpipe` выдаёт 1920x1088
  NV12; после кропа 8 лишних строк (`nv12crop.c`) оба потока **bit-exact
  120/120** против ffmpeg: md5 `f91a9f4c...` (1080p30) и
  `4e932bc2...` (1080p60), `Decode Error` = 0.
- **Скорость 1080p:** `vdpipe` -> `/dev/null` — **71.4 fps** (30-поток) и
  **73.6 fps** (60-поток), CPU ~0.93 с на 1.7 с wall (~54–55% одного ядра,
  ~7.8 мс CPU/кадр); с кропом+md5sum 39.5–39.6 fps; сырой
  `vdpipe | md5sum` упирается в md5sum/pipe (29.2–29.7 fps). Для 1080p60
  реального времени 73.6 fps достаточно; запас ~1.2x по кадрам, но
  пост-обработка/вывод в pipe может быть бутылочным горлышком.
- **1080p HEVC:** библиотека `libHEVCdec_sa.ca7.android.so` в chroot есть,
  `libvcodecdrv` инициализирует HEVC-декодер (1920x1088), но декодирование
  падает на каждом кадре: 0 кадров, `Decode Slice Error -1` и
  `ion_custom_ioctl c0084906 ... Inappropriate ioctl for device`
  (R1 `mtk-ion-compat` не обрабатывает нужный HEVC-пути ION custom
  subcommand; либо требует отдельной проверки упаковки IVF). Bit-exact
  HEVC не подтверждён.
- Планшет после тестов: mainline #19, `next=recovery`, Wi‑Fi/SSH/USB и
  cheip-shell живы, p51 не менялся; экран включался.


---

## 9. 2026-12-24: персистентный chroot на p51, полный 1080p-конвейер, HEVC-статус

### 9.1 Chroot на p51 (переживает ребут)

- `/opt/vcodec-chroot` на p51 (25 МБ): тот же 32-битный chroot, что был в
  `/tmp/android` (23 vendor-библиотеки + Android 12.1 system libs + `vdpipe`,
  `vdpipe_hevc`, `vdtest`, `nv12crop` + тестовые потоки). Создан из бэкап-архива
  `/opt/vcodec/backup/android-chroot-2026-12-24.tar`
  (sha256 `4f30391d2d1c4654a1ef06346cbcf492ba8ab0f67bfae665ab494ae2739df39a`),
  dev-ноды `Vcodec 10:262`, `ion 10:259`, `null 1:3` (0666) лежат на p51.
- `/opt/vcodec/`:
  - `rollback.sh` — удаляет только добавленные `/opt/vcodec-chroot` и
    `/opt/vcodec` (оригинальные файлы p51 не менялись: до работы в `/opt`
    был только `powervr-gpu`; см. `backup/2026-12-24/pre-opt.ls`);
  - `run-vcodec.sh` — запуск `vdpipe`/`nv12crop` из chroot с монтированием
    `/proc` и bionic `LD_LIBRARY_PATH`/`LD_PRELOAD=liblogshim.so`;
  - `README-RU.txt`, `backup/MANIFEST.txt`, `backup/2026-12-24/`.
- p51 после записи снова смонтирован `ro`; свободно 16.5 ГБ. Проверено
  выполнение из **read-only** p51: `chroot /mnt/alpha-ro/opt/vcodec-chroot
  /data/vdpipe` на 720p — 134.4 fps (как в RAM), после `mount -t proc`
  внутрь chroot. В overlay путь виден как `/mnt/alpha/opt/vcodec-chroot`
  (после ребута — `/opt/vcodec-chroot` в alpha). Реальный ребут для проверки
  не делался — достаточно проверено чтение/запуск прямо с диска p51.
- Важно: в текущем альфа-оверлее `/mnt/alpha/opt/vcodec-chroot` уже виден
  (overlay читает новый lower-каталог), так что после ребута chroot остаётся
  на месте; `/tmp/android` остаётся как временная RAM-копия до ребута.

### 9.2 Полный конвейер decode → crop → NV12→RGB (libswscale)

Рабочий путь выбран без DRM/окна, чтобы не трогать cheip-shell:
`vdpipe` (32-bit, vendor `libvcodecdrv`, выход 1920x1088 NV12) →
`nv12crop` (обрезка 8 строк → 1920x1080 NV12) → alpha ffmpeg 9.1 (64-bit,
`libswscale`, `format=rgb24`, `-sws_flags fast_bilinear`) → raw RGB24 в
`/dev/null` (замер) либо PNG/MP4 (артефакты).

Замеры (120 кадров, CPU `/proc/stat`, USER_HZ=100, 8 ядер; подробности —
`playback/bench-results.txt`, `playback/bench_stats.out`):

| Этап / поток | Время (wall) | FPS | CPU | По ядрам (busy %) |
|---|---:|---:|---:|---|
| decode only, 1080p30, vdpipe→/dev/null | 1.73 с | 71.4 | 0.93 с (≈54% 1 ядра) | — |
| decode+crop, 1080p30 | 2.54 с | 48.2 | 1.79 с (0.70 ядра) | [4.3, 12.6, 2.0, 46.1, 1.6, 1.2, 3.1, 1.6] |
| decode+crop+swscale RGB24, 1080p30 | 3.38 с | **35.5** (vdpipe 36.7) | 8.40 с (2.49 ядра) | [48.2, 53.3, 47.0, 52.1, 12.7, 11.2, 9.8, 13.3] |
| decode+crop+swscale RGB24, 1080p60 | 3.06 с | **39.2** (vdpipe 40.4) | 8.43 с (2.75 ядра) | [46.1, 52.3, 49.3, 56.5, 22.5, 18.0, 15.0, 16.0] |

- Узкое место полного пути — **libswscale NV12→RGB24**: добавляет ~6.6 с
  CPU на 120 кадров; `fast_bilinear` даёт 37.7 fps против 36.3 у default и
  37.4 у neighbor (не сильно меняет). Декодер и кроп быстрее: 71–74 и 48 fps.
- Для 1080p30 конвейер держит реальное время (35–40 fps); для 1080p60 —
  нет (~40 fps против 60); аппаратный декодер сам по себе 73.6 fps, так что
  для 60 fps нужен GPU-конвертер/DRM-вывод или пропуск software RGB.
- Сделаны скриншоты 1920x1080: `playback/vcodec_frame_01.png` (кадр 0),
  `vcodec_frame_02.png` (кадр 60) и клип `playback/vcodec_playback_1080p30.mp4`
  (60 кадров, 2.0 с, 2.86 МБ, libx264 ultrafast; ~33 fps с кодированием).
- cheip-shell не трогался, DRM/KMS-вывод поверх cheip не запускался.

### 9.3 HEVC: попытка 2 и диагноз

Попытка HEVC 1080p (60 кадров Main, libx265 → IVF; изменённый TCL `vdpipe`
с `VDEC_DRV_VIDEO_FORMAT_H265`, собран NDK r28c с `-D__EARLY_PORTING__`):
- декодер инициализируется (`DrvSetSCNOn 1920x1088`, `vdpipe: 1920x1088`),
  но выдаёт **0 кадров**: на каждом кадре `Decode Slice Error -1`;
- в логе vendor: `eVideoFlushCacheForIon ... cmd:ION_SYS_CACHE_SYNC,
  va:0xf6280000, handle:0xf6280000, size: 64` → `W/ion: ion_custom_ioctl
  c0084906 failed with code -1: Inappropriate ioctl for device` (60 раз).
- `handle == 0xf6280000` совпадает с `va` (для H264 там нормальный handle
  0x18); HEVC-библиотека передаёт в `eVideoFlushCacheForIon`/libion
  некорректный handle/`VAL_MEMORY_T` для 64-байтного буфера, а не просто
  «не тот heap». ION-heap (mtk_mm/system) тут ни при чём: ошибка возникает
  на custom cache-sync ioctl, не на alloc/mmap.
- Вывод: `libHEVCdec_sa.ca7.android.so` в текущем vendor/chroot и R1
  `mtk-ion-compat` не даёт рабочих 1080p HEVC кадров; нужен либо исходный
  T220/TCL ABI-совместимый набор `libHEVCdec`/`libvcodec_utility`/ION
  (проверить на 4.19 alpha), либо доработка/шим `eVideoFlushCacheForIon`/
  `ion_custom_ioctl` (обойти неверный handle), либо другой HEVC-путь.
  H.264 при этом не затронут.

---

## 10. 2026-12-24: попытка ускорить 1080p60 (DRM/OVL NV12, GPU, NEON YUYV)

Задача: ≥60 fps сквозных 1080p60 без программного swscale. Итог: **цель 60 fps
не достигнута**; ниже зафиксированы факты и контрольная точка. Подробности —
`playback/accel-results.txt`, исходники `playback/nv12gpu.c`, `nv12yuyv.c`,
логи `playback/gpu_*.log`, `vk_lp_test.log`, `yuyv_cpu*.log`, `pix_*.log`.

1. **DRM/OVL прямой NV12 — драйвер не поддерживает.** В
   `drivers/gpu/drm/mediatek/mtk_disp_ovl.c` форматы OVL:
   `mt8173_formats` / `mt8195_formats` = XRGB/ARGB/BGRX/BGRA/ABGR/XBGR8888,
   RGB888/BGR888, RGB565, **UYVY/YUYV**; NV12/NV12M/planar YUV отсутствуют,
   `mtk_plane` поддерживает только LINEAR modifier. Прямой NV12-плоскости без
   доработки ядра нет; YUYV-плоскость есть. cheip-shell не останавливался,
   DRM-мастер не забирался, KMS-клиент не запускался.
2. **GPU NV12→RGB24 (EGL surfaceless + GLES3, Mesa Zink→PVR Vulkan).**
   EGL/GLES работает: `zink Vulkan 1.2(PowerVR Rogue GE8320)`, GLES 3.1 Mesa
   27.0.0-devel. Написан `nv12gpu` (1920x1088 NV12 → шейдер с кропом до 1080 →
   RGB8 FBO 1920x1080, опционально glReadPixels): 120 кадров:
   - только upload+draw (`--no-output`): 4.25 с = **28.2 fps**;
   - с чтением RGB24 в /dev/null: 4.25 с = **28.3 fps**;
   - только upload: 48.5 fps; только draw: 22.8 fps; GPU devfreq 400→680 МГц.
   Узкое место — **GPU-филлрейт/шейдер** (~44 мс на кадр), не readback.
   FFmpeg `scale_vulkan` не конфигурируется (Not supported); `libplacebo`
   через Vulkan работает, но 120 кадров за 15.81 с = **7.6 fps**.
3. **Свой NEON NV12(1088)→YUYV(1080)** (под потенциальную YUYV-плоскость OVL,
   без swscale): `nv12yuyv.c`, NEON `vzip_u8`, 4 потока, один write на кадр.
   `vdpipe → nv12yuyv > /dev/null`, 120 кадров: 1 поток — 46.3 fps; 4 потока
   + pipe 8 МБ — 53.0 fps; **4 потока + pipe 32 МБ — 53.4 fps** (vdpipe 54.2;
   2.246 с). CPU 2.90 с / 2.27 с = 1.28 ядра; по ядрам
   `[11.0, 23.8, 15.9, 50.7, 3.1, 6.2, 12.8, 4.4] %`. Для сравнения:
   FFmpeg swscale в YUYV — 38.8 fps, в RGB24 — 34.2 fps; `vdpipe | cat` —
   48.5 fps (труба/CPU). Даже без вывода на экран NEON-путь даёт ~53 fps < 60,
   а для показа на OVL YUYV нужно останавливать cheip и писать свой KMS-клиент
   (не делалось).
4. **Вывод/контрольная точка:** 1080p60 ≥60 fps не получено. Причины:
   OVL-драйвер не умеет NV12; GPU PVR GE8320/Zink на этом шейдере даёт только
   ~28 fps; NEON-конвертация+труба упирается в ~53 fps. cheip не трогался
   (PID 664, `allocated by = cheip-shell`, OVL/RDMA ошибок 0), экран/SSH/USB/
   Wi-Fi живы, p51 `ro`. Рабочие артефакты/скриншоты swscale-пути остаются в
   `playback/` (`vcodec_frame_01.png`, `_02.png`, `vcodec_playback_1080p30.mp4`).
   Следующий практичный шаг — патч OVL/plane под NV12/NV12M (сборка+ребут) или
   интеграция конвертера в vdpipe + отдельный DRM YUYV KMS-клиент без трубы;
   в этот проход не влезло по времени/риску.


---

## 11. 2026-12-24: 1080p60 достигнут — vplay_drm + DRM/KMS YUYV на OVL

**Итог:** на планшете SM-T220 (mainline test22 #20, ядро
`7.3.5-android17-0-r1-itskenny0+`) достигнуто реальное воспроизведение
H.264 1920x1080@60 **на экране**: интегрированный 32-битный NDK-плеер
`vplay_drm` декодирует поток аппаратно, обрезает 1920x1088→1920x1080,
масштабирует NEON-билинейно в 800x450 YUYV и выводит кадр напрямую через
DRM/KMS atomic на primary/OVL plane 0 (DSI-1, 800x1340, режим 64 Гц).
Замер на 600 кадрах (`/tmp/test600.h264`): **599 page-flip за 9.958 с =
60.2 flip_fps**, **600 кадров за 10.063 с = 59.6 fps wall**, `commits=600
err=0`, `disp=600 done=600`. Цель ≥60 fps выполнена; узкое место теперь
**темп atomic pageflip/OVL-вывода ~60.2 fps**, а не декодер/конвертер.

### 11.1. Сквозные измерения (600 кадров, поток 1080p60)

| Режим | Время | fps | CPU (getrusage) | Ядра |
|---|---:|---:|---:|---:|
| `--decode-only` (без конвертации/вывода) | 6.668 с | **90.0** | 2.14 с | 0.32 |
| scale→800x450 YUYV, вывод в `/dev/null` | 7.298 с | **82.2** | 12.75 с | 1.75 |
| `--full` 1920x1080 YUYV в `/dev/null` | 6.989 с | **85.8** | 5.83 с | 0.83 |
| `--drm`: scale→800x450 YUYV → OVL/DSI | 10.063 с (600 кадров) | **59.6 wall / 60.2 flip** | 14.98 с | 1.49 |

- На 120-кадрах те же режимы дали 96.8 / 93.0 / 92.3 fps (decode-only /
  scale / full), т.е. запас конвейера ~1.4–1.5× относительно 60 fps.
- Разложение DRM-замера: `main_wait=2.116s`, `work=9.959s`,
  `untile=1.767s`, `conv=8.150s`; `flips=599`, `elapsed=9.958s`,
  `last_seq=30413`, `err=0`. Pageflip'ы идут ровно с темпом ~60.2 Гц,
  поэтому wall-время определяется ожиданием vblank/атомарного flip, а
  декодер и NEON-конвертер успевают с запасом.
- По ядрам во время финального DRM-замера (`/proc/stat`, среднее за
  ~10.2 с): `[29.9, 39.9, 53.5, 33.1, 1.7, 1.2, 1.3, 23.4] %`, среднее
  **23.0%** (итого 1.49 ядра по CPU-времени процесса). Нагрузка
  распределена по ядрам 0–3 и 7; ядра 4–6 почти простаивают.

### 11.2. Реализация

- **`playback/vplay.c`** — 32-битный NDK-плеер (библиотеки MediaTek из
  chroot): аппаратный H.264-декодер, интегрированный в тот же процесс без
  pipe в пользовательском пространстве: поток декодирования + worker +
  4 вспомогательных потока масштабирования с барьером. Кроп
  1920x1080 из буфера 1920x1088, NEON-билинейное масштабирование в
  800x450, упаковка NV12→YUYV. Режимы: `--decode-only`, по умолчанию
  800x450 YUYV, `--full` (1920x1080 YUYV), `--drm`, `--size WxH`,
  `--frames N`, `--out FILE`, `--stats FILE`. Потоки/CPU считаются через
  `getrusage`.
- **`playback/vplay_drm.c`** — минимальный DRM/KMS-клиент на прямых
  ioctl (без libdrm): `SET_MASTER`, первый кадр — blocking atomic modeset
  с `ALLOW_MODESET` на CRTC 73 / connector 36 (DSI-1, mode 800x1340@64),
  далее nonblocking atomic pageflip с `PAGE_FLIP_EVENT`; 3 dumb-буфера
  800x450 YUYV (pitch 1600, `size=720896`), тройная буферизация,
  `mmap64` (на 32-бит offset'ы ~4.3 ГБ не влезают в 32 бита).
  Primary plane — plane 37 (`type=1, zpos=0`), формат `YUYV`.
- **Почему без патча ядра:** OVL-драйвер (`mt8173_formats`) уже
  поддерживает `YUYV`/`UYVY` на всех плоскостях, а `mtk_plane_atomic_check`
  запрещает масштабирование (`DRM_PLANE_NO_SCALING` в обе стороны).
  Поэтому кадр масштабируется заранее в 800x450 и выводится 1:1 в центр
  экрана: `dst 800x450+0+445` (поля сверху/снизу на панели 800x1340).
  Патч ядра не требовался, прошивка не менялась.
- **Корректность:** кадр `--full --out` (1920x1080 YUYV) байт-в-байт
  совпал с эталоном `vdpipe → nv12yuyv` (md5
  `3f79eeb56deb16817a4549698410bc8a`); масштабированный 800x450 кадр
  байт-в-байт совпал с независимой реализацией `playback/refscale.c`
  (md5 `ecf867f5fb040ba3edd6f4ecf4c85129`); PNG `playback/outscaled.png`
  визуально чистый (цветные полосы, диагональ, шахматка).
- **Компиляция:**
  `armv7a-linux-androideabi31-clang -O2 -D__EARLY_PORTING__ -DHAVE_DRM
  -D_FILE_OFFSET_BITS=64 -I/tmp/vplay/drm-uapi -march=armv7-a
  -mfpu=neon-vfpv4 -mfloat-abi=softfp -o vplay_drm vplay.c vplay_drm.c
  -ldl` (enum `DRM_PLANE_TYPE_*` задан локально, т.к. его нет в UAPI
  заголовках).

### 11.3. Доказательства вывода на экран и состояние планшета

- Во время финального прогона `/sys/kernel/debug/dri/0/state`:
  `plane[37]: plane-0`, `allocated by = vplay_drm`,
  `format=YUYV little-endian (0x56595559)`, `size=800x450`,
  `crtc[73]: crtc-0`. Лог плеера: `mode 800x1340@64, crtc 73 conn 36
  plane 37 (primary, YUYV) dst 800x450+0+445`, 3 dumb-буфера
  (`map_offset=4299255808/4299976704/4300697600`), `commits=600 err=0
  flips=599 flip_fps=60.2`.
- После прогона скрипт восстановил cheip через
  `/mnt/alpha/opt/powervr-gpu/start-cheip-gpu.sh`: `cheip-shell` PID 1370,
  debugfs снова `allocated by = cheip-shell`, `format=XR24`, `size=800x1340`;
  лог cheip `Rendering at 800x1340`, `fps: fixed 64 (panel 64 Hz)`.
  Backlight `bl_power=0`, `brightness=1496`, DSI-1 `connected`.
- Новых ошибок OVL/RDMA/DRM/atomic в `dmesg` за финальный прогон нет
  (проверка по дельте `dmesg` до/после — пусто). Работают `dbus-daemon`
  (609), `bluetoothd` (620), `wpa_supplicant` (658); `wlan0` UP с
  `192.168.1.153/24`, `usb0` up, SSH/dropbear доступен. Звук, `up_param`
  и alpha-rootfs не изменялись (alpha-overlay `upper` сохранён).

### 11.4. Закрепление на p51 и артефакты

- На p51 (`/dev/mmcblk0p51`, смонтирован **ro** как `/mnt/alpha-ro`) в
  `/opt/vcodec/` закреплены:
  - `run-vplay.sh` — запуск `vplay_drm` без DRM (stdin→/data/vplay_drm,
    cheip не трогает; `--decode-only`, `--full`, `--out` и т.д.);
  - `run-vplay-drm.sh` — прямой DRM-вывод: останавливает `cheip-shell`
    (`pgrep -x`), запускает `/data/vplay_drm --drm`, по `EXIT/INT/TERM`
    восстанавливает cheip через
    `/mnt/alpha/opt/powervr-gpu/start-cheip-gpu.sh` и проверяет plane;
  - `README-RU.txt` — обновлённое описание chroot/скриптов/нод;
  - `/opt/vcodec-chroot/data/vplay_drm` (sha256
    `8c456e2fd5f4e30a804db1b1ab07ce3c4cf5e70518e5871d93925f6cab65a7d7`),
    `/opt/vcodec-chroot/dev/dri/card0` (c 226:0, 0666).
  - sha256 закреплённых скриптов: `run-vplay.sh` —
    `c9f6154b00120e71bdb449dcd0f51dfecdf666c33919a9dfa5673d39534f63d0`;
    `run-vplay-drm.sh` —
    `7d676a8c60f2b03669181f638fc2072a336338a7b28ac2311b5714a6435d6785`;
    `README-RU.txt` —
    `23565d1e7e593c00c324a74d68ac7fabfd985cb974508b060c32e4d918b1af37`.
- Перед изменениями сняты бэкапы в
  `/opt/vcodec/backup/2026-12-24-drm/` (`README-RU.txt.orig`,
  `run-vcodec.sh.orig`, `pre-df.txt`, `pre-sha.txt`); `rollback.sh` не
  менялся (удаляет `/opt/vcodec` и `/opt/vcodec-chroot`).
- Финальная проверка выполнена именно закреплённым скриптом с p51
  (`sh /mnt/alpha-ro/opt/vcodec/run-vplay-drm.sh /tmp/test600.h264 --frames
  600`): rc=0, 59.6 fps wall / 60.2 flip_fps, cheip восстановлен.
- **Примечание о p51:** при закреплении исправленного скрипта
  потребовалось временно размонтировать alpha-overlay (upper в tmpfs
  сохранён), перемонтировать p51 rw, записать файл, затем чисто
  размонтировать и вернуть ro. Свежее монтирование выполнило recovery
  (`recovery complete`), unmount чистый, после чего p51 снова ro и запись
  запрещена. В `dmesg` осталось более раннее предупреждение ext4
  (после аварийного `sysrq u` на промежуточном шаге) с рекомендацией
  `e2fsck`; онлайн-проверка не запускалась, файлы и хэши на p51
  проверены. К следующему обслуживанию p51 желательно прогнать `e2fsck`
  в офлайне.
- Артефакты в `playback/`: `vplay.c`, `vplay_drm.c`, `refscale.c`,
  `outscaled.png`, `vplay_bench600.log`, `vplay_drm_run600.log`
  (финальный замер с p51), `vplay_drm_stat_final.txt`,
  `vplay_final_validate.sh`, `drm_smoke_run1.log`, `persist-p51.log`,
  `tablet-health-after-persist.txt`, `pinned/` (копии скриптов, README и
  бинарника `vplay_drm`).
