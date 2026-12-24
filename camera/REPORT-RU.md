# Камеры SM-T220 (MT6765/MT8768T, Galaxy Tab A7 Lite Wi-Fi): исследование и план

Дата: 2026-12-21. Контекст: порт postmarketOS/CheipOS, работа только с камерами.
Все проверки на планшете - read-only (`/sys`, `/proc`, GDT-метки разделов, чтение разделов),
питание камер не включалось, прошивка не трогалась.

Артефакты этого исследования: `vendor-stack-inventory.txt`, `vendor-dts-and-sensorlist.txt`,
`mainline-mt6765-lenovo-camera-template.txt`, `sensor-candidates.txt`,
`camsv-mt6765-197fef607466.patch`, `seninf-mt6765-4ad38706850d.patch`.

---

## 0. Короткий итог

- **Камеры на планшете есть и в vendor-ядре 4.19 полностью «связаны»**, но это
  проприетарный MediaTek-стек (CCU/ISP/SENINF/CAMSV через свои ioctl и `/proc`), а не V4L2.
  `/sys/class/video4linux` пуст, `/dev/video*` нет - для libcamera/PipeWire он бесполезен.
- **Mainline 6.18.9 камер MT6765 не поддерживает**: нет CAMSV, SENINF, CSI-RX PHY и ISP для MT6765.
  Есть только драйвер сенсора `hi846.c` и регуляторы камер в `mt6357.dtsi`.
- **Точный сенсор на конкретном экземпляре пока не определён.** Samsung использует
  multi-source BOM: в ядре собрано 9 драйверов (4 варианта задней камеры, 3 - фронтальной).
  Заводские разделы (`efs`, `param`, `persist`, `optics`, `proinfo`, `bota`, ...) на этом планшете
  полностью нулевые, поэтому оттуда идентичность взять нельзя.
- **Наиболее вероятный задний сенсор - S5K4H7** (в исходниках Samsung стоит комментарий
  именно «TabA7 Lite code» вокруг его драйвера), фронтальный - один из GC02M1/OV02B10.
  Это гипотеза, требующая подтверждения чтением ID сенсора.
- **Реалистичный путь**: сначала минимальный raw-захват через CAMSV+SENINF+CSI PHY
  (патчи Rabbit R1 уже существуют) с драйвером сенсора и DTS. Полный ISP/mainline-путь -
  отдельный большой проект. Vendor-HAL в chroot возможен, но хрупок и даст качество
  «как на Android» только ценой полного Android-пользовательского окружения.

---

## 1. Что и как проверено (безопасные read-only проверки)

На планшете (`ssh root@192.168.1.136 -p 2222`, ядро `4.19.191 #1-postmarketOS`,
собрано из `/root/kbuild-w15`, конфиг совпадает с `.config` этого дерева):

| Проверка | Результат |
|---|---|
| `zcat /proc/config.gz` | `CONFIG_HQ_PROJECT_OT8=y`, `CONFIG_MTK_IMGSENSOR=y`, `CONFIG_MTK_CAMERA_ISP=y`, `CONFIG_MTK_CCU=y`, `CONFIG_MTK_CAM_CAL=y`, `CONFIG_MTK_LENS=y`, `# CONFIG_MTK_FLASHLIGHT is not set`, `# CONFIG_I2C_CHARDEV is not set`, `# CONFIG_VIDEO_V4L2_SUBDEV_API is not set` |
| `/sys/bus/i2c/devices/*/name` | `2-001a camera_main`, `2-0050 camera_main_eeprom`, `2-000c camera_main_af`, `2-0010 ccu_sensor_i2c_2_hw`, `4-002d camera_sub`, `4-0052 camera_sub_eeprom`, `4-0011 ccu_sensor_i2c_4_hw`, `6-002d camera_main_two`, `6-0050 camera_main_two_eep`, `6-000c camera_main_two_af` |
| `/sys/class/video4linux`, `/dev/video*` | пусто / отсутствуют |
| `/sys/class/ispdrv`, `/sys/class/CAM_CALdrv1` | `camera-isp` (238:0), `CAM_CAL_DRV` (235:0) - узлов в `/dev` нет |
| `/dev/ion` | отсутствует (хотя `CONFIG_ION=y`) |
| `/proc/cameraModuleInfo` | `rear camera:(null)` / `front camera:(null)` - EEPROM ещё не читался, сенсоры не открывались |
| `/proc/driver/camsensor{2,3,4}` | пусто |
| `/sys/bus/platform/drivers/camera-isp/` | `15020000.imgsys`, `15022000.dip1`, `1a000000.camsysisp`, `1a003000.cam1`, `1a004000.cam2`, `1a005000.cam3`, `1a050000.camsv1`, `1a051000.camsv2`, `1a052000.camsv3`, `1a053000.camsv4` |
| `/sys/fs/pstore/console-ramoops-0` | 262 КБ лога прошлой загрузки; сообщений imgsensor там уже нет (кольцевой буфер перезаписан) |
| GPT-метки (`/sys/class/block/mmcblk0p*/uevent`) | 51 раздел (p1..p51) с именами; `efs`, `param`, `persist`, `optics`, `proinfo`, `bota`, `sec1`, `spu` и др. прочитаны - **все нулевые** |

Вывод: на планшете нет ни узлов V4L2, ни `i2c-dev`, ни сохранённых заводских данных о
камере. Идентифицировать модуль можно только включив питание камеры (это мы пока не делали).

---

## 2. Железо камер

### 2.1 I2C-топология (совпадает с `ot8/cust.dtsi` vendor-ядра)

| Слот | Шина | Устройства | Назначение |
|---|---|---|---|
| Main (задняя) | i2c-2 | сенсор `0x1a`, AF `0x0c`, EEPROM `0x50`, CCU-I2C `0x10` | задняя камера, 8 Мп, с автофокусом |
| Sub (фронтальная) | i2c-4 | сенсор `0x2d`, EEPROM `0x52`, CCU-I2C `0x11` | фронтальная, 2 Мп, без AF |
| Main2 (третья) | i2c-6 | сенсор `0x2d`, AF `0x0c`, EEPROM `0x50` | слот есть в общем дизайне OT8; на SM-T220 официально 2 камеры - вероятно, не распаян |

Важно: адреса `0x1a`/`0x2d` - это адреса *i2c-устройств-обёрток* из DTS, они не совпадают ни
с одним из реальных адресов собранных сенсоров (см. таблицу ниже) и не являются уликой
идентичности. Реальный адрес сенсора задаётся драйвером.

### 2.2 Питание, клоки, GPIO

- **Регуляторы MT6357** (общие для всех слотов, `ot8/cust.dtsi` → `&kd_camera_hw1`):
  `vcama` 2.5-2.8 В (аналовое), `vcamd` 1.0-1.8 В (цифровое), `vcamio` 1.8 В (I/O).
  В mainline `mt6357.dtsi` эти LDO уже описаны (`mt6357_vcama_reg`, `mt6357_vcamd_reg`,
  `mt6357_vcamio_reg`).
- **MCLK**: `CLK_TOP_CAMTG_SEL` (main), `CAMTG1/2/3` (остальные), от topckgen.
- **GPIO reset/pwdn**: задаются платформенным `kd_camera_hw` через pinctrl-состояния
  (`rst_h/rst_l`, `pdn_h/pdn_l`); в vendor DTS отдельных камерных pin-узлов нет -
  это одна из странностей vendor-дерева.
- **AF/EEPROM**: AF-драйвер на `0x0c` (main и main2), EEPROM на `0x50`/`0x52`.
- **Flash**: в DTS есть `flashlights_aw36518`, `flashlights_sgm3785_gpio`, `flashlights_mt6370`,
  но в рабочем ядре `CONFIG_MTK_FLASHLIGHT` не установлен - вспышка пока нерабочая.

### 2.3 Кандидаты сенсоров (multi-source BOM)

Собраны в `CONFIG_CUSTOM_KERNEL_IMGSENSOR` (см. `sensor-candidates.txt`). Порядок - это
порядок перебора в `kdSensorList[]` `imgsensor_sensor_list.c` (блок `CONFIG_HQ_PROJECT_OT8`).

| Сенсор | I2C 7-bit | Линии MIPI | Мп | Примечание |
|---|---|---|---|---|
| hi846_sjc | 0x20 | 4 | 8 | ~696 Мбит/с на линию |
| gc8054_hlt | 0x31 | 4 | 8 | |
| hi846_txd | 0x21 | 4 | 8 | |
| gc8054_cxt | 0x31 | 4 | 8 | |
| sc800cs_ly | 0x36 | 2 | 8 | только 2 линии |
| s5k4h7_hlt | 0x10 | 4 | 8 | ~700 Мбит/с; ID `0x487B`; комментарий Samsung «TabA7 Lite code for SR-AX3565-01-904» |
| gc02m1_sjc | 0x10 | 1 | 2 | фронтальная |
| gc02m1sub_cxt | 0x37 | 1 | 2 | фронтальная |
| ov02b10_jk | 0x3c | 1 | 2 | фронтальная |

Почему S5K4H7 - главный кандидат на заднюю: единственный сенсор в списке, вокруг которого
стоит комментарий именно про Tab A7 Lite (остальные - общий список проекта OT8, куда входят
и Galaxy A03s и другие). Плюс на Lenovo Tab M10 FHD Plus (тот же MT6765) в mainline уже
поднимали именно S5K4H7YX. Но BOM допускает ещё 3 задних и 2 фронтальных варианта.

### 2.4 MIPI / SENINF / CAMSV

- В vendor-ядре есть все блоки: `seninf1..4`, `camsv1..4`, `cam1..3`, `cama/camb`,
  `ccu@1a0b1000`, `mipi_rx_ana_csi0a/0b/1a/1b/2a/2b`, `clk-mt6765-cam`, `clk-mt6765-mipi0a`.
- Точная карта линий (какие физические линии CSI идут на какой SENINF-порт) для SM-T220
  в исходниках не описана: в vendor DTS портов нет, она определяется драйвером сенсора
  и разводкой платы. Для T220 это придётся выяснять экспериментально.
- Для сравнения: на Lenovo Tab M10 FHD Plus (mainline) задняя S5K4H7YX сидит на
  CSI2/SENINF5 (`data-lanes = <1 3 0 4>`, clock-lane 2), фронтальная GC5035 - на
  CSI0/SENINF1 (`data-lanes = <1 3>`), захват через CAMSV1/CAMSV3; `mipi_csi2` - 4 линии,
  `mipi_csi0` - 2 линии. Это лучший публичный шаблон для MT6765.

### 2.5 Чего мы пока не знаем

- Какой именно сенсор распаян в конкретном экземпляре (нужно включение питания).
- Распаян ли третий слот (main2).
- Точные GPIO reset/pwdn и номера линий CSI для T220.
- Модель AF-привода (`DW9714AF`/`BU64748AF`/др. - в `libcameracustom.so` есть несколько).

### 2.6 Перекрёстная проверка с публичными T220 device-tree

Через GitHub API проверены репозитории для gta7litewifi: `gta7lite/android_device_samsung_gta7litewifi`,
`gta7lite/proprietary_vendor_samsung_gta7litewifi`, `freedevgraph/...`, `R0GUEEE/...`,
`shyambandla/...`, TWRP-репозитории (`c0d3lin/gta7litewifi_TWRP`, `datninjaWild/twrp-gta7litewifi`).
Камерных конфигов, списков блобов сенсоров или DTS-фрагментов там нет (device-tree минимальные,
lineage-22.2 vendor-репозиторий камерных библиотек не содержит). Единственная содержательная
зацепка по идентичности - комментарий «TabA7 Lite code» вокруг S5K4H7 в GPL-исходниках Samsung
(см. 2.3).

---

## 3. Проприетарный стек vendor-образа (`/root/vendor.img`, 588 МБ, Android 14 firmware)

Полный список - в `vendor-stack-inventory.txt`. Кратко:

- **HAL**: `android.hardware.camera.provider@2.6-impl-mediatek.so`, `vendor.mediatek.hardware.camera.*`
  (isp hal, postproc, atms, frhandler, lomoeffect, security), сервер `/bin/hw/camerahalserver`,
  Samsung-оверлей `apex/com.samsung.android.camera.unihal.signed.apex`.
- **MTK camera framework**: `libmtkcam_*` (~60 библиотек: device3 hal/hidl, pipeline, pipelinepolicy,
  featurepipe, metadata, calibration, tuning, gralloc utils и т.д.).
- **HAL-компоненты**: `libcam.hal3a.v3.so`, `libcam.halsensor.so`, `libcam.iopipe.so`,
  `libcam.halisp.so`, `libcamdrv_isp.so`, `libcamdrv_twin.so`, `lib3a.ccudrv.so`, `lib3a.ccuif.so`,
  `libcameracustom.so` (3.6 МБ, метаданные сенсоров/калибровки), `libimgsensorca.so`,
  `libispcameraca.so`, `libfeatureiodrv*.so`.
- **Прошивки CCU (исполнитель 3A)**: `/firmware/lib3a.ccu`, `/bin/lib3a.ccu.dm/.pm`,
  и по файлу на каждый сенсор: `libccu_hi846_sjc_mipi_raw.dm/.pm`, `..._gc8054_*`, `..._sc800cs_ly`,
  `..._s5k4h7_hlt`, `..._gc02m1_sjc`, `..._gc02m1sub_cxt`, `..._ov02b10_jk`, `..._hi846_txd`.
- **Tuning/IdxMgr** на каждый сенсор: `/lib64/<sensor>_mipi_raw_tuning.so`,
  `..._tmo_tuning.so`, `..._IdxMgr.so` (все 9 кандидатов).
- **Ядро**: imgsensor (9 драйверов), lens (AF), CAM_CAL, CCU, ISP (cam1..3, camsv1..4,
  camsysisp, dip1, imgsys), SMI/LARB3, M4U.

Стек - **64-битный, vendor API level 31 (Android 12)**, требует bionic/linker64,
hwservicemanager, servicemanager, binder/hwbinder, gralloc, ion/dmabuf и Samsung-сервисы.

---

## 4. Mainline: что уже есть для MT6765

- **Наше дерево 6.18.9** (`/root/cheip-smt220/src/linux-6.18.9`):
  - нет `drivers/media/platform/mediatek/isp/` (CAMSV/SENINF отсутствуют);
  - в `mt6765.dtsi` нет узлов `seninf`, `camsv`, `mipi_csi0/2`;
  - есть `drivers/media/i2c/hi846.c` (8 Мп, upstream);
  - есть `mt6357.dtsi` с `vcama/vcamd/vcamio`, есть узлы `i2c2/4/6`;
  - в DTS SM-T220 включён только `i2c5`; `i2c2/4/6` (камеры) не включены;
  - MT6765 CSI-RX PHY нет: есть только `phy-mtk-mipi-csi-0-5.c` с привязкой
    `mediatek,mt8365-csi-rx` (другой SoC).
- **Форк Rabbit R1** (`rabbit-r1`): патчи `media: mediatek: camsv ... add MT6765 support
  without IOMMU` (894 вставки, новый `mtk_camsv_mt6765.c` 447 строк) и
  `media: mediatek: seninf: add MT6765 support ...` (188 вставок). Это CAMSV-путь
  *в обход ISP*: сенсор → SENINF → CAMSV → DMA в память (сырой Bayer).
- **Форк linux-mt6765-mainline-devel**: в `mt6765.dtsi` уже есть узлы
  `seninf`, `camsv@1a050000`, `camsv@1a052000`, `mipi_csi0`, `mipi_csi2`, `camsys`,
  а DTS Lenovo Tab M10 FHD Plus **включает две камеры и захват через CAMSV** - рабочий
  пример на том же SoC.
- **Полного ISP-драйвера (camsys/img) в mainline нет** - только CAMSV-bypass.

Источник mainline-DTS для T220 (`refs-mt6765/saved/mt6765-samsung-gta7litewifi.dts`)
камерных узлов не содержит - порт камер не начинался.

---

## 5. Сравнение путей

| Путь | Что даёт | Что нужно | Усилия (оценка) | Риски |
|---|---|---|---|---|
| **(a) Mainline V4L2/media + libcamera** | нормальный Linux-стек: `/dev/video*`, media-ctl, libcamera/PipeWire | CSI-RX PHY, SENINF, CAMSV (есть патчи R1), драйвер сенсора, DTS (питание, MCLK, GPIO, линии), libcamera simple-pipeline; **ISP отсутствует** - цвет только программный | raw: 2-6 недель; цветная картинка с 3A: 2-4 месяца; полный ISP: нет драйвера, 3-6+ месяцев | линия CSI/порты неизвестны; IOMMU (R1-патч без IOMMU); нет ISP; сенсор может быть без драйвера |
| **(b) Vendor Android HAL в chroot** | качество «как на Android»: ISP, 3A, CCU, все режимы | полный Android 12 userspace (bionic, hwservicemanager, gralloc, ion, binderfs), Samsung unihal apex, конфиги; `/dev/ion` сейчас нет | инфраструктура 3-6 недель, вероятность успеха невысокая | хрупко, много бинарных зависимостей, может паниковать vendor-ядро, нет дисплея для preview |
| **(c) Минимальный still-capture через V4L2** | один сырой кадр с сенсора | то же, что (a) без libcamera: DRM/DTS + v4l2-ctl | 1-3 недели после идентификации сенсора | тот же, что (a), но проще и проверяемо |

Пояснения:

- **(a)** - единственный путь, который в итоге встраивается в pmOS/PipeWire и не тащит
  Android. Начинается он ровно с (c). Для libcamera хватит simple pipeline: один сенсор
  + один CAMSV/DMA. Программный debayer и 3A можно делать в userspace (libcamera soft ISP
  или отдельный процесс).
- **(b)** - теоретически возможен, потому что vendor-ядро как раз и поддерживает этот HAL.
  Но это по сути «запустить половину Android»: 64-битные Bionic-бинарники, HIDL-сервисы,
  gralloc/ion, Samsung-сервисы. Кроме того, часть узлов (`/dev/ion`, `camera-isp`, `CAM_CAL`)
  в pmOS сейчас отсутствует, а настройка их может задеть работающие подсистемы.
  Это путь «всё или ничего» с высоким шансом упереться в закрытые зависимости.
- **(c)** - первый этап (a): доказать захват сырого кадра. Для этого уже есть всё
  инфраструктурное (CAMSV/SENINF-патчи, шаблон Lenovo DTS, регуляторы MT6357 в mainline).

**Рекомендация: (c) → (a).** Путь (b) держать как запасной, только если (a) упрётся в
отсутствие ISP для нормальной цветной картинки и будет нужно качество Android.

---

## 6. Поэтапный план

### Этап 0. Идентификация сенсора (1-3 дня, нужен один контролируемый power-on)

Цель: узнать, что распаяно, и подтвердить/опровергнуть S5K4H7.

Конкретный первый шаг (самый важный):
1. В mainline-дереве 6.18.9 включить `CONFIG_I2C_CHARDEV`, добавить в DTS SM-T220 узлы
   `i2c2/4/6` с pinmux, регуляторы `vcama/vcamd/vcamio` и `camera_main`/`camera_sub`:
   `regulator`-цепочка, MCLK 24 МГц (`CLK_TOP_CAMTG_SEL`), GPIO reset/pwdn.
2. Один слот за раз: подать `vcamio` → `vcamd` → `vcama`, MCLK, снять reset; прочитать
   ID регистров `i2cget -y 2 <addr>` по адресам кандидатов (0x10, 0x20, 0x21, 0x31, 0x36) -
   ID `0x487B` (регистры 0x0000/0x0001 S5K4H7) укажет на S5K4H7.
3. Сверить с vendor-ядром как эталоном: на нём те же операции делает imgsensor при открытии
   HAL-камеры; но у vendor-ядра нет `i2c-dev`, поэтому прямая проверка возможна только на
   mainline или через собранный маленький модуль.

Мера риска: softdog уже включён (`softdog.soft_margin=100`), питание только одного модуля,
без CCU/ISP, последовательность регуляторов - из vendor DTS. Худший сценарий - зависание,
которое перезагрузит watchdog; лучший - отсутствие камеры (I2C NAK) ничего не сломает.

Если power-on сейчас недопустим - этап 0 остаётся блокером, всё дальнейшее (драйвер
сенсора, DTS) можно готовить заранее в виде патчей.

### Этап 1. CAMSV raw capture задней камеры (1-3 недели)

- Наложить `camsv-mt6765-197fef607466.patch` и `seninf-mt6765-4ad38706850d.patch` на 6.18.9.
- Добавить в DTS SM-T220: `seninf`, `camsv1`/`camsv3`, `mipi_csi0/2` (по шаблону Lenovo),
  `i2c2`, регуляторы, MCLK, reset/pwdn.
- Драйвер сенсора: если S5K4H7 - портировать `s5k4h7yx` из Lenovo-форка; если HI846 -
  `hi846.c` уже в mainline; остальные (GC02M1, OV02B10, SC800CS, GC8054) - писать с нуля.
- Проверка: `media-ctl -p` видит сенсор, `v4l2-ctl --list-formats-ext`, затем
  `v4l2-ctl --stream-mmap --stream-count=1 --stream-to=frame.raw`.
- Критерий успеха: один сырой кадр, в котором есть осмысленная структура (не константа).

### Этап 2. Фронтальная камера (1-2 недели)

- Повторить на `i2c4`/SENINF1/CSI0, с однослотовым сенсором (1 линия).
- Это дёшево, если этап 1 заработал: тот же CAMSV, другой порт и сенсор.

### Этап 3. Цветная картинка и нормальный стек (2-4 месяца)

- Программный debayer + 3A (libcamera soft ISP, или собственный userspace-процесс,
  или libcamera simple pipeline + PipeWire).
- Написать libcamera-конфиг/патчи для T220, UCM-аналог для камеры, udev-правила.
- Оценить необходимость ISP (без него - сырой Bayer, максимум 8 Мп 30 fps на DMA;
  CPU-обработка дорогая, но для фото приемлема).

### Этап 4 (опционально, только если нужно качество Android). Vendor HAL

- Только если этап 3 не устроит. Нужно: Android 12 userspace в chroot/контейнере,
  `/dev/ion`, binderfs, gralloc, `camerahalserver` и Samsung unihal; HIDL-клиент
  для захвата. Отдельно исследовать, не паникует ли vendor-ядро от такого сценария.

---

## 7. Ограничения и риски

- Точная модель сенсора неизвестна; все выводы о «8 Мп / 2 Мп» - из спецификации Samsung и
  BOM, а не из чтения ID.
- MIPI-линии/порты и GPIO для T220 в открытых исходниках не описаны - это самая большая
  неопределённость этапа 1.
- CAMSV-патч R1 - «без IOMMU»; на T220 M4U есть, но отлаживать нужно.
- Без ISP цвет - программный; качество в темноте будет плохим (нет 3A/шумоочистки).
- Любой power-on камеры - единственный реальный риск для планшета в этом плане;
  держим watchdog и один слот за раз.
- `CONFIG_MTK_FLASHLIGHT` не установлен - вспышка в любом случае отдельная задача.

---

## 8. Источники и сохранённые артефакты

| Артефакт | Что внутри |
|---|---|
| `vendor-stack-inventory.txt` | полный список камерных файлов vendor.img |
| `vendor-dts-and-sensorlist.txt` | камерные узлы `ot8/cust.dtsi`, регуляторы, `kdSensorList` OT8 |
| `sensor-candidates.txt` | таблица 9 сенсоров: адреса, линии, комментарии |
| `mainline-mt6765-lenovo-camera-template.txt` | камерные секции Lenovo Tab M10 FHD Plus DTS как шаблон |
| `camsv-mt6765-197fef607466.patch` | MT6765 CAMSV из форка Rabbit R1 (itskenny0) |
| `seninf-mt6765-4ad38706850d.patch` | MT6765 SENINF из форка Rabbit R1 |
| `/root/kbuild-w15` | исходники Samsung T220 GPL-ядра 4.19 (vendor) |
| `/root/vendor.img` | vendor-раздел T220XXSAEYE4 |
| `refs-mt6765/saved/linux-mt6765-mainline-devel/` | mainline-форк MT6765 с DTS Lenovo и `mt6765.dtsi` |
| `rabbit-r1/` | форк Rabbit R1: CAMSV/SENINF-патчи и инвентарь |


---

## 9. Этап 0 выполнен: удалённый probe сенсоров (test23, 2026-12-24)

Подготовлен и прошит test23 (#21) с драйвером `gta7-camera-probe` (sysfs
`power_state`: `off`/`cam0`/`cam1`, pinctrl/MCLK/regulator/reset), `CONFIG_I2C_CHARDEV=y`,
`i2c2`/`i2c4` в DTS, `CONFIG_GTA7_CAMERA_PROBE=y`; watchdog: `mtk-wdt` 31 с +
`softdog` 90 с. Проба выполнена удалённо, одно включение каждого слота.

**Результат (ID прочитаны):**
- **Задняя (cam0, i2c2): GC8054** — ACK `0x31`, raw `0x8054` (`0x03f0/0x03f1`),
  вендорные драйверы `gc8054_hlt`/`gc8054_cxt`; также ACK `0x0c` (AF, ID не распознан).
- **Фронтальная (cam1, i2c4): GC02M1 (SUB CXT)** — ACK `0x37`, raw `0x02e0`
  (`0xf0/0xf1`).
- S5K4H7/HI846/OV02B10/SC800CS не отвечают. Гипотеза о S5K4H7 отклонена.

**Оборудование/статус:** test23 прошит в p39 (`c36698b8…`, откат test22
`03a3e3e2…`), загружен `7.3.5 #21`, IP `192.168.1.199`, Wi-Fi/USB/SSH/cheip
живы, `power_state=off`, экран включён (brightness 1496, bl_power 0), новых
OVL/RDMA-ошибок нет; p51 `ro`, звук/up_param/alpha не трогались.

**Следующий этап:** драйвер GC8054 (8 Мп) + CAMSV/SENINF/CSI PHY + DTS для
захвата сырого кадра (этап 1), затем фронтальный GC02M1. Артефакты:
`remote-probe/` (`README-RU.md`, `probe-run2.log`).

---

## 10. Camera bring-up (test24–test29): GC8054 поток работает

- Прошит test29 (`fbabad05…`, #24), IP 192.168.1.233; cheip жив, p51 ro.
- Рабочий путь: GC8054 (задняя) → **CSI2 / SENINF5 (port 2) → CAMSV1 → /dev/video0**;
  драйвер `drivers/media/i2c/gc8054.c` (3264×2448 SGRBG10, 4 lane, init из вендора),
  питание/MPHY как в probe; DTS `data-lanes` сенсора `<1 2 3 4>`, SENINF `clock-lanes 2`,
  `data-lanes <1 3 0 4>`.
- Захвачен сырой кадр 9,987,840 байт (MIPI RAW10 packed): тестовый паттерн сенсора
  (`0x008c=1`) даёт цветные полосы (`frame-tp3.raw/png`) — тракт данных работает,
  SOF/done без ошибок.
- Обычный кадр (`real-now.raw`) пока тёмный/шумный (mean ~214/1023): камера смотрит в
  поверхность/нет сцены и нет 3A; регистры экспозиции/усиления вендора: shutter 0x0202/3
  (default 0x0900), gain 0x0204/5. Нужен реальный сюжет + подстройка экспозиции.
- Фронтальная GC02M1 (i2c4 0x37, 1 lane) — следующий шаг.

---

## 11. Камеры test30b (#25): реальный кадр с фронтальной GC02M1, обе камеры работают

Прошит `recovery-7.3.5-test30b-gc02m1.img` (sha256 `7726f320a75f…`,
ядро `#25`, p39). Откат: `recovery-7.3.5-test30-gc02m1.img` (`c18ed00e…`,
промежуточный: фронт работает, задняя на CAMSV3 нет), `test29-csi1`
(`fbabad05…`) и более ранние. Планшет снова на `192.168.1.233` (DHCP-адрес
может меняться; в ребутах серии были `.209`, `.146`), `power_state=off`,
`cheip-shell` жив, Wi‑Fi/SSH/USB/экран/OVL/RDMA/датчики/BT без новых ошибок;
`p51` смонтирован `ro` в `/mnt/alpha-ro`. Ранние `mtk-iommu non-translation
fault` на 0.57 с — как и в test22, не новое.

**Уточнение к §10:** фактический рабочий `test29-csi1` использовал
CSI1/SENINF3 (port 1) → CAMSV1, а не CSI2/port 2 (это видно в его DTB).
В test30b задняя камера возвращена на CSI1/SENINF3 (port 1) и теперь идёт
через CAMSV2 (`1a051000`, `/dev/video1`).

### Рабочие тракты

- **GC8054 (задняя, i2c2 `0x31`, 4 lane):** CSI1 → `seninf3_csi1_in`
  (port 1, `clock-lanes=2`, `data-lanes=<1 3 0 4>`) → CAMSV2 (`1a051000`,
  IRQ 244, M4U `CAM_SOC1`) → `/dev/video1`; 3264×2448 SGRBG10, 9,987,840
  байт. Захват проходит без ошибок (SOF/done, 0 errors).
- **GC02M1 (фронтальная, i2c4 `0x37`, 1 lane):** CSI0 → `seninf1_csi0_in`
  (port 0, `clock-lanes=2`, `data-lanes=<1>`) → CAMSV1 (`1a050000`,
  IRQ 243, M4U `CAM_SOC0`) → `/dev/video0`; 1600×1200 SRGGB10, 2,400,000
  байт. Драйвер `drivers/media/i2c/gc02m1.c` (`CONFIG_VIDEO_GC02M1=y`),
  8-битные адреса регистров, init из вендорного `gc02m1sub_cxt`,
  ID `0xf0/0xf1=0x02e0`, stream — page 0 `0xfe=0`, `0x3e=0x90`.
- PHY CSI0 (`phy-mtk-mipi-csi-0-5`) поддерживает только 4D1C и падает при
  `num-lanes=<1>`; поэтому `mipi_csi0` включён с 4D1C, а один data lane
  включается на стороне SENINF (`data-lanes=<1>`).
- SENINF route: фронт (port 0) → output 4 → CAMSV1; задняя (port 1) →
  output 5 → CAM MUX3 → **CAMSV2**. Вариант с CAMSV3 (`1a052000`) из
  test30 не получал кадров; CAMSV2 работает.
- Helper `gta7-cam-capture` переписан: сам находит цепочку
  sensor→seninf→camsv→video в `/dev/media0`, сам выбирает `/dev/videoN`,
  принимает `sensor` (`gc8054`/`gc02m1`), pre-delay и индекс сохраняемого
  кадра.

### Реальные кадры и экспозиция

- **GC02M1 — реальная сцена ЕСТЬ.** Кадр смотрит вверх: потолок с
  балками/коробом и светильником. Артефакты:
  `camera/bringup/frame-front.raw` + `frame-front-{gray,color,preview}.png`
  (штатная экспозиция, mean ~185/1023, p50 133, p99 792);
  `frame-front-bright.raw` + PNG (после `0xb6=0x02` — gain index 2 ~2×,
  и frame length `0x41/0x42=0x2002`, mean ~235–279/1023).
  Тест-паттерн выключен (init: `0xfe=1, 0x8c=0x10`); картинка — сцена, не
  полосы. Прямая запись `0xb6=0x02` и frame length применяется и повышает
  яркость; запись shutter `0x03/0x04` и digital gain `0xb1/0xb2` в этом
  тесте не сохранилась в readback (вернулись `0x03=0x04, 0x04=0xa1,
  0xb1=0x04, 0xb2=0x00`) — для 3A/ручной экспозиции нужно отдельно
  разбираться.
- **GC8054 — поток работает, реальной сцены нет.** `0x008c=0x01` даёт
  цветные полосы (`frame-tp3.raw/png`), для обычного кадра `0x008c=0x00`.
  Запись shutter `0x0202/0x0203=0x2000`, frame length `0x0340/0x0341=0x2002`,
  gain `0x0204/0x0205=0x3000` (12×) реально меняет яркость: mean ~231 →
  ~392–398/1023 (`frame-rear-highgain.raw/png`). Но кадр — равномерный шум
  с горизонтальными полосами, без структуры: задняя камера смотрит в тёмную
  поверхность/закрыта. Нужно поднять планшет и повторить захват (точная
  команда — в `camera/bringup/README-RU.md`).

**Что осталось:** 3A/цвет для фронта (сейчас ручной gain/frame length и
RAW), реальный задний кадр после подъёма планшета, программный debayer и
libcamera-пайплайн; опционально разобраться с shutter/digital gain GC02M1.

## §12. Софт-ISP фронтальной GC02M1: раскладка MTISP, AWB, AE, denoise (2026-12-24)

**Корневая причина «недостаточно настроенной камеры»** — не только отсутствие
3A/ISP, но и неверная распаковка RAW. Форматы `MBRA`/`MBgA`
(`V4L2_PIX_FMT_MTISP_SRGGB10/SGRBG10`) — это **MTISP packed 10-bit**
(непрерывный little-endian поток по 10 бит на пиксель), а не MIPI RAW10
«4 пикселя в 5 байтах». Прежний `raw10_to_png.py` (и оценки из §11: mean
395/1023, black 256) декодировали поток неверно и давали 4-пиксельную
периодичность/«зелёно-пурпурный» шум. Проверено на `frame-tp3.raw` GC8054:
MTISP-декод даёт чистый тест-паттерн с полным диапазоном 0..1020. В
MTISP-декоде `front-now.raw` — чистая сцена без решётки; это же подтверждает
рабочий тракт данных обоих сенсоров.

**Параметры сенсора/кадра:**
- CFA GC02M1 = RGGB (`SRGGB10`); подстановка GRBG меняет R/B местами
  (красная лента и синий экран ТВ становятся зелёными).
- Black level = 64 (10-bit); после вычитания сигнал `front-now.raw` всего
  18–58 кодов (RAW mean 85.6, p50 82, p99 122, max 176) — штатная экспозиция
  сильно недодержана; `frame-front.raw` почти чёрный (p50 65, свет выключен).
  Числа §11 (mean ~185/395/1023) были артефактом неверного декода.
- GC02M1 exposure/gain: страница 0 (`0xfe=0`), shutter `0x03/0x04` (10 бит),
  frame length `0x41/0x42 = shutter+16`, аналоговый gain индекс `0xb6` (0..15,
  таблица 1×..10.1×), digital `0xb1/0xb2=0x04/0x00` (1×). Запись во время
  стрима через `i2c8 /dev/i2c-4 0x37 ...` работает (readback ненадёжен).

**Конвейер (`camera/bringup/softisp.c`, C + PIL/ImageMagick):**
MTISP RAW10 unpack → black 64 → bad-pixel (медиана одноцветных соседей) →
Malvar-He-Cutler 5×5 демозаик → AWB white-patch (верхние 10% не
пересвеченных; R≈1.38×, B≈1.54×, стабильно на всех кадрах) → joint-bilateral
YCbCr denoise (luma + chroma с гайдом по Y) → сатурация 1.15 → перцентильное
растяжение p0.3..p99.7 → gamma 2.2 (цветность сохраняется) → PNG. CCM из
вендорного tuning не извлекался (вместо него сатурация) — ограничение.

**Снятые кадры (power_state=cam1, свет включён):** exp1 shutter=8192 gain_idx=0
(p99 443, σ 10.7); exp2 shutter=3000 gain_idx=3 (2.46×, p99 404, σ 15.4);
exp3 shutter=3000 gain_idx=6 (4.05×, p99 625, σ 25.4). Лучший по шуму —
длинный shutter при gain 1×.

**AE-скрипт `camera/bringup/capture-front-tuned.sh`** (хост → SSH на планшет):
включает `cam1`, до 4 итераций «снять RAW → stats на планшете → правка
shutter/gain» с целью RAW p99=600, приоритет shutter≤12000; на прогоне сошёлся
за 2 итерации: shutter=4000 (p99 250) → **shutter=11527, gain 1×, frame
length=11543** → RAW p99=599, p99.9=768, clip=0, σ=13.0. Финал:
`camera/front-tuned/front-final.png` (`front-ae.png`), RAW `front-ae.raw`,
до/после на `front-now.raw`: `front-tuned/front-now-before-old-decode.png`,
`front-now-after.png`, `front-now-compare.png`; логи в
`front-tuned/logs/`. Проверка на 3 экспозициях подтверждает стабильность AWB
(R/B gains 1.38/1.54) и корректность цвета (белый кондиционер, красная лента,
синий экран ТВ). После тестов `power_state=off`, cheip/SSH/Wi‑Fi живы.

**Осталось:** задняя GC8054 всё ещё смотрит в тёмную поверхность (реальной
сцены нет; MTISP-декод её реальных кадров подтверждён, BL 64); вендорный
CCM/3A tuning и полноценный AE для видео/preview; libcamera-пайплайн.

---

## §13. Задняя GC8054: первый реальный кадр (2026-12-24)

- `capture-rear-tuned.sh` + `softisp`: AE по shutter/gain; сошёлся за 2
  итерации (`shutter 2304 → 16000`, `gain 1x → 1.88x`), RAW p99=603,
  p99.9=716, clip=0, mean 214.5.
- `camera/rear-tuned/rear-ae.png` (2448×3264, поворот 90°, софт-ISP
  `pattern=GRBG bl=64 awb=white`) — реальная сцена: стена, кондиционер/короб,
  монитор Windows, ПК-корпус; цвета естественные. `rear-ae-preview.png`,
  `rear-ae.raw`, лог в `rear-tuned/logs/`.
- Ограничения: шум/мягкость без вендорного CCM/denoise; 3264×2448 кадр
  снимается ~1/16k строк (порядок 0.2 с), видео/preview-поток ещё не настроены;
  AE/софт-ISP крутятся на хосте/планшете, в приложения не интегрированы.

## §14. Задняя камера: свет включён

При основном свете AE: gain 1.0×, shutter 10833, RAW p99=597, mean 304
(`rear-tuned/rear-ae-light.png`). Картинка чище прошлой (меньше gain/шума),
цвета естественные. Резкость на 100% всё ещё мягкая: не задействован
AF-привод (i2c2 0x0c; вендорские кандидаты GT9772AFHLT/GT9769AF/VA26X802AF/
FP5510MAIN6AF). Демо unsharp — `rear-ae-light-sharp.png`. Следующий шаг: AF
свип DAC 0x0c для лучшего фокуса.

## §15. AF задней GC8054

AF-привод на `i2c2 0x0c` найден и управляется (raw I²C, `i2craw`). Работает
GT9772/GT9769-подобный протокол (`ed=ab`, `03/04` = позиция): pos 0 — резко,
512/1023 — размыто. Тонкий свип 0..300 даёт максимум в 0–20; штатное положение
уже оптимальное. `rear-tuned/rear-ae-af.png` с AF pos0 не резче
`rear-ae-light.png`: оставшаяся мягкость — оптика/софт-ISP (нет шарпа/CCM),
не фокус. Протокол VA26/FP5510 (`2-byte DAC`) эффекта не дал. Документация:
`bringup/README-RU.md` §15, `rear-tuned/af-probe.log`, `af-sweep.log`.

---

## §16. Непрерывный поток, AE на лету, unsharp и установка в /opt/camera (2026-12-24)

Подробности и все команды/параметры — `bringup/README-RU.md` §16; артефакты —
`camera/stream/`.

**Непрерывный поток (`bringup/stream-cam.c`, static aarch64).** Сделан
V4L2-поток (6 mmap-буферов, DQBUF/QBUF, poll) с отдельным pthread для
статистики RAW и AE на лету (shutter/frame length/gain через i2c2/i2c4; цель
RAW p99=600, мёртвая зона ±10%, шаг ≤4×; порядок записи framelen/shutter
исправлен). Измерено:
- GC8054 3264×2448: **30.34 fps** при shutter 2304 gain 1× (32.96 мс/кадр,
  180 кадров/6 с, gaps=0, ошибок нет); **7.08 fps** при shutter 10833
  (141.2 мс/кадр). Запись gain 0x0400→0x4000 подняла σ шума 1.1→9.3,
  framelen/shutter меняют fps как ожидается; тест-паттерн 0x008c=1 работает.
- GC02M1 1600×1200: **9.83 fps** при shutter 4000 gain 0 (101.7 мс/кадр);
  **21.83 fps** после AE (shutter 1789, 45.8 мс/кадр).
- AE на лету на фронте (реальный свет): 1 обновление `shutter 4000→1789`
  (p99 1023 clip 2.75% → p99 605–610, clip=0), стабильно 30 с: 652 кадра,
  21.83 fps, gaps=0, cpu 1.95 с за 30 с (~6.5%), температура 40.5→40.7 °C,
  dmesg без ошибок. Логи `stream/logs/front-ae-*.log`; кадр из потока
  `stream/frames/front-stream-ae.raw/.png`.
- Задняя в этой сессии смотрит в тёмную поверхность (p99≈65 при любых
  экспозициях; gain 16× поднимает только шум), поэтому живой AE-тест задней
  не показателен; регистровый контур и fps проверены отдельно
  (`stream/logs/rear-*.log`). Найден воспроизводимый квирк сборки #25:
  после потока фронта запуск задней в той же загрузке не даёт кадров
  (CAMSV2 без IRQ, dmesg чист); после перезагрузки задняя работает.
- Драйверы сенсоров поддерживают только полный размер (3264×2448 /
  1600×1200), меньших режимов/кропа в ядре нет.

**Софт-ISP unsharp (`bringup/softisp.c`).** Добавлен `unsharp=amount[,radius]`
(алиас `sharpen=amount`): luma-гауссов unsharp на финальном RGB, цвет
сохраняется. На `rear-ae-light.raw`/`front-ae.raw` метрика резкости
(stddev лапласиана) растёт: задняя 2.71→2.75 (0.45,1.2)→3.26 (0.8,1.5);
фронт 4.36→5.23→6.34. Визуально мягкий режим **`unsharp=0.45,1.2`** даёт
чёткие края без гало; 0.6,1.5 сильнее, 0.8,1.5 уже с ringing. Кропы/превью:
`stream/isp/*-crops*.png`, `*-unsharp-045-12.png`; static aarch64 softisp
проверен на планшете (1600×1200 + unsharp — 7.1 с).

**Постоянная установка в `/opt/camera` на p51.** Набор (stream-cam,
gta7-cam-capture, softisp, i2craw, i2c-poke, i2c8, capture-*.sh, README-RU.txt,
rollback.sh, src/) установлен на p51; бэкап-учёт в
`/opt/powervr-gpu/backup/camera-20261224/`; откат `rollback.sh` (remount rw →
rm -rf /mnt/alpha-ro/opt/camera → ro). Из-за незавершённого orphan inode на
p51 живой remount rw давал EINVAL; выполнен `e2fsck -fy` (ФС исправлена),
установка сделана через loop-монтирование p51, оригинальный `/mnt/alpha-ro`
оставался ro; sha256 на диске проверены, в overlay `/mnt/alpha/opt/camera`
виден, оттуда проверены softisp+unsharp и stream-cam (21 fps, gaps=0).

**Состояние:** ядро #25, IP **192.168.1.107** (Wi‑Fi 00:08:22:xx:xx:xx),
SSH/Wi‑Fi живы, `power_state=off`, p51 `ro` в `/mnt/alpha-ro`; cheip-shell
остановлен по указанию пользователя, Xorg/XFCE запущены и не трогались;
камера-тракты не перепрошивались; откат образа — `recovery-7.3.5-test30b-gc02m1.img`.
