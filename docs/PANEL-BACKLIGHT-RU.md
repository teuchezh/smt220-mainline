# SM-T220 v17: MT6370, DSV 6.0 В, BLED-подсветка и питание панели HX83102E

**Дата:** 2026-12-21  
**Статус:** офлайн-сборка. Планшет не трогали, прошивок/SSH/ребутов/звука не было. **На железе v17 не проверялся.**

Каталог: `/root/cheip-os/out/smt220-research/mainline/`  
Исходник: `/root/cheip-smt220/src/linux-6.18.9`  
Сборка: `/root/cheip-smt220/kbuild-6.18.9`  
Артефакты: `/root/cheip-smt220/*v17*` и share `/root/cheip-os/out/smt220-mainline/`.

---

## 1. Что уже есть в mainline 6.18.9 и референсах

В 6.18.9 уже присутствуют драйверы:
- `drivers/mfd/mt6370.c` — MFD MT6370 (I2C regmap, IRQ chip, создаёт дочерние устройства: adc, charger, flashlight, indicator, tcpc, regulator, backlight);
- `drivers/regulator/mt6370-regulator.c` — DSV boost/pos/neg (`dsvbst`, `dsvpos`, `dsvneg`) и `vibldo`; DT-узлы `regulators/dsvpos`, `dsvneg`, `dsvbst`, `vibldo`;
- `drivers/video/backlight/mt6370-backlight.c` — BLED/WLED драйвер (`mediatek,mt6370-backlight`, `mediatek,bled-channel-use`, OVP/OCP, max/default brightness, PWM/hys опции);
- `drivers/i2c/busses/i2c-mt65xx.c` — адаптер (наши DTS-узлы i2c имеют fallback `mediatek,mt8183-i2c`, который драйвер поддерживает);
- `drivers/gpu/drm/mediatek/*`, `phy-mtk-mipi-dsi-mt6765.c`, `panel-hx83102e.c` — из v16.

В **config-v7** (и v16) не были включены: `CONFIG_I2C_MT65XX`, `CONFIG_MFD_MT6370`, `CONFIG_REGULATOR`, `CONFIG_REGULATOR_MT6370`, `CONFIG_BACKLIGHT_CLASS_DEVICE`, `CONFIG_BACKLIGHT_MT6370`. Именно поэтому в v16 не было DSV/BLED. В v17 они включены (`restore/config-v17-drm`).

Сверка с реальным SM-T220 (`/tmp/alpha.dts`, `/root/kbuild-w15/arch/arm64/boot/dts/mediatek/ot8.dts`, `drivers/misc/mediatek/lcm/lcm_pmic.c`, `drivers/misc/mediatek/pmic/mt6370/*`, vendor LCM `hx83102e_gx_hsd_incell_vdo.c`) и референсами (`refs-mt6765/saved/linux-mt6765-mainline-devel/dts/mt6765-nokia-roo.dts`, `mt6765g-rmx2180.dts`, `mt6762-myphone-blade3.dts`, Rabbit R1 DTS):

| Компонент | Факт SM-T220 / референс | Реализация в v17 |
|---|---|---|
| Шина MT6370 | alpha: I2C5 `scl-gpio-id=0x30` (GPIO48), `sda-gpio-id=0x31` (GPIO49); все MT6765-референсы с MT6370 используют `&i2c5`, адрес `0x34` | `&i2c5` okay, pinctrl `i2c5_pins` (GPIO48 SCL5 / GPIO49 SDA5, bias-pull-up), `clock-frequency=<100000>`, `pmic@34 = "mediatek,mt6370"` |
| IRQ MT6370 | alpha: `mt6370,intr_gpio = <&pio 3 0>`; референсы: `<&pio 3 IRQ_TYPE_LEVEL_LOW>` | `interrupts-extended = <&pio 3 IRQ_TYPE_LEVEL_LOW>`, pinctrl `mt6370_irq_pins` (GPIO3 FUNC_GPIO3, input-enable) |
| DSV ± | `lcm_pmic.c` ветка `else`: `regulator_set_voltage(dsv_pos, 6000000, 6000000)`, то же `dsv_neg`; enable: pos → neg; disable: neg → pos | DT `regulators/dsvpos`, `dsvneg`: 4.0–6.0 В, `dsvbst` 4.0–6.2 В, `vibldo`; panel driver берёт `vddp-supply`/`vddn-supply`, выставляет 6.0 В, включает pos→neg (пауза 10 мс), выключает neg→pos |
| BLED подсветка | alpha: `mt,chan_en=0x0e`, `mt,bl_ovp_level=3` (29 В), `mt,bl_ocp_level=2` (1.5 А), `mt,max_bled_brightness=0x5dd` (1501) | `mt6370_backlight`: `channel-use=<0x0e>`, `ovp-microvolt=<29000000>`, `ocp-microamp=<1500000>`, shutdown flags, `max-brightness=<1501>`, `default-brightness=<256>`; panel `backlight = <&mt6370_backlight>` |
| PWM подсветки | stock `mt,use_pwm`, pinctrl GPIO43 `PINMUX_GPIO43__FUNC_DISP_PWM` (ot8 `lcd_disp_pwm`) | **Не включён**: mainline `mt6370-backlight` не имеет PWM-consumer, `pwm-mtk-disp` не содержит compatible `mediatek,mt6765-disp-pwm`, `CONFIG_PWM` выключен. v17 использует внутренний DIM2 MT6370 (без `mediatek,bled-pwm-enable`). Внешний PWM GPIO43 — возможный следующий шаг |
| Reset панели | ot8: `gpio_lcd_rst = <&pio 45 0>` (обычный GPIO45, не LCM_RST); vendor LCM: delay 9 мс, high, 5 мс, low, 10 мс, high, 50 мс; init table | `panel@0 reset-gpios=<&pio 45 GPIO_ACTIVE_LOW>`, pinctrl `lcm_reset_pins` (GPIO45 FUNC_GPIO45, output-high); prepare повторяет vendor последовательность |
| Инициализация/яркость панели | vendor `init_setting_vdo` (48 записей), `PLL_CLOCK=260`, 800×1340, 4 lanes, VDO sync pulse; vendor DCS 0x51 12-bit brightness | 48 команд перенесены в v16; v17 после init шлёт DCS `0x51 0x0F 0xFF`, добавлены `.disable` (0x28), корректный `.unprepare` (suspend table 0x28/0x10/B9, reset, снятие DSV) |

---

## 2. Изменения в коде и DTS

### 2.1. `drivers/gpu/drm/panel/panel-hx83102e.c`
- добавлены `struct regulator *vddp, *vddn` (получаются через `devm_regulator_get_optional`; при наличии supply, но неготовом провайдере возвращается EPROBE_DEFER);
- `hx83102e_bias_on`: set 6.0 В на vddp/vddn, enable pos→neg, задержка 10 мс; `hx83102e_bias_off`: disable neg→pos;
- `prepare`: bias_on → reset sequence vendor → 48 команд init → DCS 0x51 = 0x0FFF; при ошибке reset + bias_off;
- `disable`: DCS 0x28 + 20 мс;
- `unprepare`: vendor suspend table (0x28, 20 мс, 0x10, 120 мс, B9/B1/B9), 10 мс, reset active, 120 мс, bias_off;
- `enable`: возвращает 0 только если panel prepared;
- `drm_panel_of_backlight` подключает MT6370 backlight через phandle `backlight`.

### 2.2. Board DTS `mt6765-samsung-gta7litewifi.dts`
- include `mediatek,mt6765-pinfunc.h`;
- `&pio`: `i2c5_pins` (GPIO48/49, bias-pull-up), `mt6370_irq_pins` (GPIO3 input), `lcm_reset_pins` (GPIO45 output-high);
- `&i2c5`: 100 кГц, pinctrl, `status="okay"`, `pmic@34`;
- `pmic@34`: compatible `mediatek,mt6370`, GPIO3 level-low IRQ, interrupt-controller, дочерние узлы `adc`, `backlight`, `charger`/`indicator`/`flashlight`/`tcpc` (`status="disabled"`), `regulators` (`dsvbst`, `dsvpos`, `dsvneg`, `vibldo`);
- `panel@0`: добавлены `pinctrl-0=<&lcm_reset_pins>`, `vddp-supply`, `vddn-supply`, `backlight`.

### 2.3. Конфиг `restore/config-v17-drm`
Отличия от `config-v16-drm` (после olddefconfig):
`CONFIG_REGMAP_I2C=y`, `CONFIG_REGMAP_IRQ=y`, `CONFIG_I2C_MT65XX=y`, `CONFIG_MFD_MT6370=y`, `CONFIG_REGULATOR=y`, `CONFIG_REGULATOR_MT6370=y`, `CONFIG_BACKLIGHT_CLASS_DEVICE=y`, `CONFIG_BACKLIGHT_MT6370=y` (плюс раскрытые olddefconfig DRM/panel подопции; `DRM_MEDIATEK=y`, `DRM_PANEL_HX83102E=y`, `PHY_MTK_MIPI_DSI=y`, `DRM_FBDEV_EMULATION=y`, `DRM_SIMPLEDRM=y`).

### 2.4. Патчи/воспроизводимость
- `restore/0003-v17-mt6370-panel-power.patch` — инкрементальный diff v16 → v17 (`panel-hx83102e.c` + board DTS), 325 строк;
- `restore/config-v17-drm` — конфиг;
- последовательность восстановления: 26 патчей mt6765-mainline → `0001-board-dts-v8-dtb.patch` → `0002-drm-dts-backport.patch` (v16) → `0003-v17-mt6370-panel-power.patch` (v17).

---

## 3. Сборка и результат

```bash
cp restore/config-v17-drm /root/cheip-smt220/kbuild-6.18.9/.config
cd /root/cheip-smt220/src/linux-6.18.9
make O=/root/cheip-smt220/kbuild-6.18.9 ARCH=arm64 \
     CROSS_COMPILE=aarch64-linux-gnu- olddefconfig
make O=/root/cheip-smt220/kbuild-6.18.9 ARCH=arm64 \
     CROSS_COMPILE=aarch64-linux-gnu- -j8 Image.gz dtbs \
     > restore/build-v17.log 2>&1
```
Сборка прошла с RC=0, без warning/error в логе (`restore/build-v17.log`).

- `Image-v17-drm-panel`: 4 601 864 байт (0x463808), sha256 `01ce64b837627469b6098919a5261d530e9d9a1f41d91603ac47e0618d7b4a64`, ARM64 magic `ARMd`.
- `mt6765-samsung-gta7litewifi.dtb`: 24 615 байт, sha256 `a041bab627905b9968bc707789bcdb805322748df345107761d9e7204c031f92`.
- В `System.map` присутствуют `mt6370_probe`, `mt6370_regulator_probe`, `mt6370_bl_probe`, `mtk_i2c_probe`, `hx83102e_probe`, `mt6765_dsi_ulps`, `mt6765_mipitx_data`, `mtk_drm_bind`.
- `fdtget` подтверждает: `i2c@11016000 status=okay`, `clock-frequency=100000`, `pmic@34 compatible=mediatek,mt6370`, `dsvpos/neg max=6000000 min=4000000`, `backlight max=1501 default=256 channel-use=0x0e`, `panel@0 compatible=samsung,gta7lite-hx83102e`, supplies/backlight phandles корректны. (Примечание: `dtc 1.7.2 -O dts` в этом окружении местами криво печатает 4-байтные cell-значения как строки `"" , "=\t"`; в бинарном DTB значения верные, проверено `fdtget`.)
- Упаковка (`tools/package_from_build.py`, boot v2 / big-endian DTBO / USTAR / initramfs-v9):
  - `smt220-mainline-test-v17-drm-panel.tar` sha256 `aa0a7e57c21c60316eeead50c083d7f3cc61ba40af0243440dd4b40c6aa38943`
  - `boot-v17-drm-panel.img` sha256 `349409982e106634ad986d79cf98740b724a92d68d314257acaa933212aab478`
  - `kernel-Image-v17-drm-panel.gz` sha256 `bf7f4664eac7c909c546a96cfc7ea450b0836aed105441ac1a367f1097323174`
  - `smt220-test-v17-drm-panel.dtb` sha256 `a041bab627905b9968bc707789bcdb805322748df345107761d9e7204c031f92`
- Артефакты: `/root/cheip-smt220/` и share `/root/cheip-os/out/smt220-mainline/` (`smt220-mainline-test-v17-drm-panel.tar`, `README-V17-DRM-PANEL.txt`, `sha256sums-v17-drm-panel.txt`). v15/v16 не перезаписаны.

---

## 4. Ожидание на Odin-тесте и риски

Ожидание (не проверено):
- Если MT6370 отвечает на I2C5 0x34, probe создаёт regulator/backlight, панель получает 6.0 В DSV, reset и init-команды, DRM пробивает `mt6765-dsi`/`panel-hx83102e`: появляется подсветка и вывод fbcon/kernel log на экране; `initramfs-v9` печатает маркеры и через ~8 с перезагружается → быстрый bootloop. Если панель не поднялась — возможен чёрный экран (останется simplefb) или медленный сброс ~60 с.

Риски/ограничения:
1. Всё железо (I2C5/MT6370 IRQ/DSV/BLED/DSI PHY/ULPS/панель) не проверялось; возможны неверная последовательность ULPS/DSI power, тайминги, отсутствие изображения.
2. Если MT6370 не отвечает (неверный адрес/шина/IRQ/питание), панель с `vddp-supply`/`vddn-supply` будет получать EPROBE_DEFER и DRM не поднимется; это диагностируется только логами/pstore/checkpoint (UART на T220 нет).
3. Внешний PWM-путь подсветки GPIO43/DISP_PWM не включён; используется внутренний DIM2 MT6370. Если hardware требует PWM_EN, понадобится `pwm-mtk-disp` compatible для MT6765 + pinctrl GPIO43 + потребитель PWM (следующий шаг).
4. MT6357/DSI I/O regulators не описаны; питание DSI I/O и части панели зависит от загрузчика/always-on.
5. pinctrl `lcm-reset-pins` с `output-high` использует `PINMUX_GPIO45__FUNC_GPIO45` (не `LCM_RST` — так в vendor ot8/driver); при ином mux поведение reset изменится.
6. После теста восстанавливать alpha: `smt220-alpha/smt220-alpha-pstore-read2.tar`.
