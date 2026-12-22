# SM-T220 panel: `hx83102e_gx_hsd_incell_vdo` vs mainline `liansi` + test3/test4

**Дата:** 2026-12-21. Офлайн-анализ; на устройстве новый вариант ещё не проверялся.

## 1. Что было в test3 и почему картинка «кривая»

В test3 DTB панель имела compatible `"samsung,gta7lite-hx83102e-liansi"` и драйвер `panel-himax-hx83102.c` использовал вариант **liansi_mdt** (инит-таблица и тайминги Omamobile для другой панели). Реальная панель этого экземпляра — **GX/HSD**: в stock alpha cmdline прямо указано `LCM_PANEL:hx83102e_gx_hsd_incell_vdo_swid:0x26`, а в vendor-исходнике `rabbit-r1/notes/t220-panel-hx83102e_gx_hsd_incell_vdo.c` лежит её драйвер.

У liansi и gx_hsd совпадают только разрешение/формат/число линий, но различаются:

| Параметр | Vendor gx_hsd | Mainline liansi (был в test3) |
|---|---|---|
| PLL/битрейт | PLL_CLOCK 260 МГц, 4 lane, 512 Мбит/с/lane | 256 МГц (81.281 МГц pixel clock) |
| pixel clock | 260·2·4/24 = **86.667 МГц** | **81.281 МГц** |
| H: sync/back/front | **12 / 20 / 20** | 8 / 22 / 22 |
| V: sync/back/front | **4 / 32 / 212** | 8 / 32 / 210 |
| D1/D2 | D1=67 0C FF 05, D2=**30 30** | D1 same, D2=2D 2D |
| B1 | `10 FA AF AF 30 30 B1 4D 2F 36 36 36 36 22 21 15 00` | `... 2D 2D B1 6B 43 36...` |
| B2 | `00 20 35 3C 00 22 D4 4B ...` | `... 26 D2 5E ...` |
| B4 | `10 10 01 01 88 88 68 50 01 8F ...` | `D3 BB C0 C0 BC BC 68 50 01 EB ...` |
| D3/E0/C0/D5/D6/E7 | свои таблицы gx_hsd | другие таблицы liansi |
| C6/C7/E1/C2 | есть (в т.ч. C6 F9, C7 30, E1 00 05, C2 43 FF 10) | отсутствуют |
| 0x11/0x29/0x51/C9/53/B9 | 0x11 (70 мс), 0x29 (20 мс), 0x51 (5 мс), C9, 53 2C, B9 lock | аналог в конце |

Поэтому панель могла «засветиться» с мусорной синхронизацией/неверной картинкой — это не проблема rotation X, а несовпадение init/timing. `data_format`: RGB888, RGB order, MSB first, padding LSB, sync-pulse VDO, 4 lanes — совпадают; rotation в DT/Xorg не меняли.

## 2. Что добавлено в драйвер (test4)

В `kernel-7.3.5/drivers/gpu/drm/panel/panel-himax-hx83102.c` добавлен отдельный вариант:

- compatible: **`samsung,gta7lite-hx83102e-gx-hsd`**;
- `gta7lite_hx83102e_gx_hsd_init()` — полная vendor-таблица `init_setting_vdo` из `t220-panel-hx83102e_gx_hsd_incell_vdo.c` (48 записей, с задержками), с 0x51 выставленным в максимум `0x0f 0xff` (vendor ставит 0 и потом настраивает яркость; MT6370 BLED затем управляет LED, как в liansi-варианте);
- mode: `clock=86667`, 800x1340, H 12/20/20, V 4/32/212 (итого 852x1590, 60 Гц, 86.667 МГц);
- size 108x172 мм;
- DTS `mt6765-samsung-gta7litewifi.dts`: panel compatible теперь `"samsung,gta7lite-hx83102e-gx-hsd", "himax,hx83102"`;
- старый liansi-вариант оставлен в драйвере (не удалён).

`hx83102_prepare()` общий: включает pp1800/avdd/avee, делает reset через GPIO45, вызывает init, затем exit-sleep + 120 мс + display-on; для gx_hsd init уже содержит 0x11/0x29, повторные команды безвредны. Проверено только компиляцией/сборкой (см. отчёт test4); на панели не проверялось.

## 3. Почему test3 перезагрузился после появления рабочего стола

Наиболее вероятная причина — **watchdog не кормился после switch_root**:

- в test3-initramfs мы запускали feeder как фоновый subshell `sh`:
  `( while true; do ... > /dev/watchdog; sleep 2; done ) &`;
- перед switch_root alpha `init_2nd.sh` делает:
  `for pid in $(pidof sh); do if ! [ "$pid" = "1" ]; then kill -9 "$pid"; fi; done` — **убивает наш feeder**;
- alpha-rootfs OpenRC запускает `local.d/watchdog.start` только в сервисе `local`, у которого `after *` (поздно; X/lightdm стартуют раньше), а `mtk-wdt` в 7.3.5 включён с `timeout=31 sec, running=1` (видно в pstore test2). Поэтому после старта X до запуска кормильщика проходит ~31 с → сброс.
- `clk: Disabling unused clocks` не должен появляться в test3: в `recovery-7.3.5-test3.img` cmdline содержит `clk_ignore_unused`; в pstore test2 с тем же флагом было `clk: Not disabling unused clocks`. Вероятно, надпись на фото — из другого лога/загрузки (alpha 4.19/OpenRC) либо pstore покажет точнее. В test4 `clk_ignore_unused` продублирован в `/chosen/bootargs` DTB и в header cmdline.

## 4. Что изменено в test4 для стабильного SSH

- initramfs (`initramfs-debug-test4.cpio.gz`):
  * **не делает switch_root по умолчанию** (`/stay_initramfs` marker): остаётся в alpha initramfs, без OpenRC/X/lightdm/alpha-сервисов; есть busybox shell, смонтированы proc/sys/dev/configfs/devpts/pstore/debugfs;
  * USB gadget принудительно **RNDIS** (`rndis.usb0`, fallback NCM), deviceinfo `0x1d6b:0x0104`, IP 172.16.42.1 + unudhcpd 172.16.42.2-10;
  * запущены **telnetd** на 23 (`-l /bin/sh`, без пароля, USB) и **dropbear SSH** на 22 (бинарник+musl-зависимости+host keys+`/etc/passwd/shadow/group` и `authorized_keys` взяты из alpha rootfs; работают ваш alpha-пароль/ключ);
  * watchdog-feeder сохранён и исключён из `kill -9` (PID в `WATCHDOG_FEEDER_PID`) — если вручную сделать `touch /tmp/continue_boot` и перейти в alpha rootfs, feeder продолжит кормить watchdog; также убран tee в `/dev/pmsg0`;
  * опционально: `touch /tmp/continue_boot` продолжает обычный stage2 → alpha rootfs (OpenRC/X), если захочется проверить вариант панели под X.
- cmdline test4: тот же 348-байтовый набор с `clk_ignore_unused`, `gta7_reboot.next=boot`, `pmos_root`/`pmos_boot`; DTS bootargs также `"console=tty0 clk_ignore_unused"`; `gta7memlog.autoreboot` отсутствует.
- Ядро Image 7.3.5 пересобрано с новым gx_hsd panel descriptor.
