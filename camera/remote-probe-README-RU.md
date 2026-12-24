# SM-T220 camera sensor probe (test23) — запуск на планшете

Состояние: **прошито и проверено на планшете (2026-12-24)**. test23 загружен
(`7.3.5-android17-0-r1-itskenny0+ #21`), проба выполнена, зависаний не было,
питание камер после пробы выключено. Результат: задняя — **GC8054** (`i2c2 0x31`,
ID `0x8054`, HLT/CXT), фронтальная — **GC02M1** (`i2c4 0x37`, ID `0x02e0`, SUB CXT).

## Что лежит здесь

| Файл | Назначение |
|---|---|
| `gta7-camera-probe.c` | встроенный platform-драйвер ядра `gta7-camera-probe` (sysfs `power_state`: `off`/`cam0`/`cam1`) |
| `gta7-i2c-probe.c` | исходник статического aarch64 helper'а для `/dev/i2c-*` |
| `gta7-i2c-probe` | собранный `aarch64-linux-gnu-gcc -static` helper (без libc на планшете) |
| `probe-camera.sh` | скрипт пробы: watchdog → cam0/i2c2 → off → cam1/i2c4 → off → dmesg (обновлён: принимает уже активный `watchdog0`) |
| `kernel-camera-probe.patch` | изменения ядра/DTS относительно исходного дерева test22 (драйвер, Kconfig/Makefile, board DTS, `.config`) |
| `README-RU.md` | эта инструкция |

Образ и артефакты сборки — в `/root/cheip-os/out/smt220-mainline/`:
`recovery-7.3.5-test23-camera.img`, `smt220-7.3.5-test23-camera-recovery.tar`,
`sha256sums-7.3.5-test23-camera.txt`, `README-7.3.5-test23-camera.txt`.

## Что изменено в test23 относительно test22

- `CONFIG_I2C_CHARDEV=y` (как и в test22), `CONFIG_WATCHDOG_SYSFS=y` — для
  диагностики watchdog; `CONFIG_GTA7_CAMERA_PROBE=y`.
- Board DTS `mt6765-samsung-gta7litewifi.dts`:
  - включены `i2c2` (GPIO103 SCL2 / GPIO104 SDA2) и `i2c4` (GPIO105 SCL4 /
    GPIO106 SDA4), 100 кГц;
  - узел `camera-probe`: pinctrl-состояния `default`/`cam0`/`cam1`
    (GPIO99=CMMCLK0 в cam0, GPIO100=CMMCLK1 в cam1), MCLK 24 МГц
    (`CLK_TOP_CAMTG_SEL`/`CLK_TOP_CAMTG1_SEL`, parent
    `CLK_TOP_USB20_192M_D8`), reset GPIO101/102, общий PDN GPIO108,
    питания `mt6357_vcamio_reg` (DOVDD 1.8 V), `mt6357_vcamd_reg` (DVDD 1.2 V),
    `mt6357_vcama_reg` (AVDD 2.8 V), `mt6357_vldo28_reg` (AFVDD 2.8 V, cam0).
- Драйвер `drivers/misc/gta7-camera-probe.c`: по записи `cam0`/`cam1` в
  `power_state` выставляет pinctrl, поднимает питания в порядке
  DOVDD → AFVDD (только cam0) → DVDD → AVDD → PDN high → MCLK 24 МГц →
  reset high; `off` опускает reset/PDN, выключает MCLK и питания, возвращает
  pinctrl в `default`. Оба слота одновременно не питаются; неиспользуемый
  reset держится low, его MCLK не включён.

## Прошивка (когда другие агенты закончат работу на планшете)

На планшете (SSH `root@192.168.1.153`, пароль `<redacted>`, либо новый IP после
ребута) проверить и сохранить текущий p39:

```sh
sha256sum /tmp/recovery-7.3.5-test22-sensors.img  # 03a3e3e2...
dd if=/dev/mmcblk0p39 of=/tmp/p39-test22-backup.img bs=1M count=32
sha256sum /tmp/p39-test22-backup.img               # 03a3e3e2...
```

Скопировать `recovery-7.3.5-test23-camera.img` на планшет, записать в p39 и
проверить readback:

```sh
dd if=/tmp/recovery-7.3.5-test23-camera.img of=/dev/mmcblk0p39 bs=1M conv=fsync
dd if=/dev/mmcblk0p39 of=/tmp/p39-readback.img bs=1M count=32
sha256sum /tmp/recovery-7.3.5-test23-camera.img /tmp/p39-readback.img
reboot
```

Загрузка идёт в recovery cmdline с `gta7_reboot.next=recovery` (как test22).
После ребута проверить `uname -a` (должен быть билд test23), dmesg на
`gta7-camera-probe`/`i2c` и наличие `/dev/i2c-2`, `/dev/i2c-4`,
`/dev/watchdog0`, `/dev/watchdog1`.

## Как запускать пробу

Скопировать на планшет `probe-camera.sh` и `gta7-i2c-probe`:

```sh
scp probe-camera.sh gta7-i2c-probe root@192.168.1.153:/tmp/
ssh root@192.168.1.153 'chmod +x /tmp/probe-camera.sh /tmp/gta7-i2c-probe; sh /tmp/probe-camera.sh 2>&1 | tee /tmp/probe-camera.log'
```

Скрипт сначала запускает два watchdog-демона (busybox `watchdog`):
- `/dev/watchdog0` — аппаратный MTK WDT (таймаут 31 с, пинг каждые 5 с,
  аппаратный сброс при зависании);
- `/dev/watchdog1` — `softdog` (таймаут 90 с, `soft_panic=1`, паника/сброс).

Оба остаются работать после окончания пробы, чтобы планшет не сбросился сам до
ручного ребута. Если хотя бы один не стартовал, скрипт откажется включать
питание камер. Скрипт имеет `trap` на выход/INT/TERM, который выключает
питание камеры (`power_state=off`).

Далее:
1. `off` → `cam0` (задняя, i2c2) → `gta7-i2c-probe /dev/i2c-2 id` → `off`;
2. `cam1` (фронтальная, i2c4) → `gta7-i2c-probe /dev/i2c-4 id` → `off`;
3. печатает relevant dmesg и итог `cam0 rc=... cam1 rc=...`.

Helper сканирует 7-битные адреса `0x03..0x77` чтением 1 байта (без записи в
неизвестные устройства), затем на каждом ACK-адресе читает ID-регистры
кандидатов и печатает `raw=0x....` + расшифровку. Для OV02B10 на 0x3c сначала
делается `0xfd=0x00` (bank 0), затем читаются 0x02/0x03.

## Как трактовать результат

Ожидаемые ID (сырой 16-битный `raw`, склейка старшего/младшего регистра):

| Сенсор | Адрес (7-bit, в vendor 8-bit write) | Регистры | Ожидаемый ID | Примечание |
|---|---|---|---|---|
| HI846 (SJC) | 0x20 (0x40) | 0x0f16/0x0f17 | 0x0846 | TI/TXD-драйвер в vendor прибавляет +1 → 0x0847 |
| HI846 (TXD) | 0x21 (0x42) | 0x0f16/0x0f17 | 0x0847 | raw обычно 0x0846 |
| S5K4H7 | 0x10 (0x20) | 0x0000/0x0001 | 0x487b | главный кандидат задней |
| GC8054 (HLT/CXT) | 0x31 (0x62), 0x10 (0x20) | 0x03f0/0x03f1 | 0x8054/0x8055 | HLT проверяет OTP vendor_id 0x55 |
| SC800CS | 0x36 (0x6c), 0x10 (0x20) | 0x3107/0x3108 | 0xd126 | |
| GC02M1 (SJC/sub CXT) | 0x10 (0x20/0x21), 0x37 (0x6e) | 0xf0/0xf1 | 0x02e1/0x02e0 | 8-битные регистры |
| OV02B10 | 0x3c (0x78) | 0x02/0x03 | 0x002b | 8-битные регистры, bank 0xfd=0 |

Если ID не распознан: сохранить полный лог `probe-camera.log`, raw-строки
`ACK`/`raw=...` и dmesg; не повторять многократно без необходимости. Если
`ACK` нет вообще — проверить dmesg (ошибка probe i2c2/i2c4/secure-id,
pinctrl, regulator), полярность reset/PDN и наличие MCLK (в логе драйвера
`ready: cam0 MCLK ... cam1 MCLK ...` должно быть `24000000`).

## Откат

Всегда можно вернуться на проверенный test22 (или test21), не трогая
p51/alpha/up_param/audio:

```sh
# с любой загруженной mainline recovery (SSH)
dd if=/tmp/recovery-7.3.5-test22-sensors.img of=/dev/mmcblk0p39 bs=1M conv=fsync
reboot
```

или из p39-бэкапа `/tmp/p39-test22-backup.img`, или образом
`recovery-7.3.5-test21.img` (sha256
`44d85c4eaa4617b50078f5a195c5f93b1ba8a4069ac543c595fc1cdaa7fc4f31`). Образы
лежат в `/root/cheip-os/out/smt220-mainline/`. Если планшет не поднял SSH после
test23 — использовать локальный доступ/recovery; в худшем случае вернуть p39
через Odin AP-only образом test22/test21 (как при обычной прошивке recovery).

## Риски и оговорки

- Полярность reset/PDN взята из vendor-последовательности (`Vol_High` в конце:
  reset/PDN high = рабочий режим); если на конкретной ревизии активный уровень
  инвертирован, сенсор просто не ответит на I2C — питание снимается `off`.
- AFVDD (vldo28) общий с тачскрином: драйвер берёт дополнительную ссылку
  регулятора и при `off` снимает только свою; тачскрин не должен пострадать.
- CAMTG1 mux для передней камеры (GPIO100/CMMCLK1) проверен только по
  mainline clock-таблице и vendor pinmux; если MCLK на cam1 не пойдёт, ID не
  прочитается.
- i2c2/i2c4 secure-id 2/4 валидны для `i2c-mt65xx`; при ошибке probe смотреть
  dmesg.
- Любой power-on камеры — риск: watchdog запущен до включения питания, один
  слот за раз; при зависании аппаратный WDT сбросит устройство ≤31 с, softdog
  (90 с panic) — страховка. При полном отказе загрузки — ручной power-cycle.
- На планшете сейчас (test22) /dev/watchdog0 уже `running=1` (31 с);
  test23-скрипт обязательно пингует его и softdog перед подачей питания.


## Результаты прогона (2026-12-24)

Лог: `probe-run2.log` (первый запуск `probe-run1.log` остановился до подачи
питания: `/dev/watchdog0` уже был открыт загрузочными скриптами и `Resource busy`).
Скрипт исправлен: если `/sys/class/watchdog/watchdogN/state` уже `active`, свой
демон для этого узла не запускается; проверяются оба `active` перед включением
питания. Аппаратный `watchdog0` (`mtk-wdt`, 31 с) и `softdog` (90 с) были активны.

```
cam0/rear  i2c-2: ACK 0x0c (AF-контроллер, ID не распознан), ACK 0x31 -> raw 0x8054 = GC8054 (HLT/CXT)
cam1/front i2c-4: ACK 0x37 -> raw 0x02e0 = GC02M1 (SUB CXT)
```

- Вендорный список подтверждён: `gc8054_hlt`/`gc8054_cxt` (`0x31`) и `gc02m1sub_cxt` (`0x37`).
- `S5K4H7`, `HI846`, `OV02B10`, `SC800CS` не отвечают.
- `dmesg`: `gta7-camera-probe: cam0 on ... MCLK 24000000 Hz, rails up, PDN/reset high`
  → `cam0 off` → `cam1 on` → `cam1 off`; ошибок нет, `power_state` в конце `off`.
- Состояние после пробы: IP `192.168.1.199`, `wlan0` up, USB `configured`,
  `cheip-shell` PID 663, `brightness=1496`, `bl_power=0`, `fb_blank=0`,
  OVL/RDMA-ошибок нет (ранние `mtk-iommu non-translation fault` на 0.56 с — как и раньше при загрузке).
- test23 в p39: sha256 `c36698b80f0b6d5ee5c911db29625e5b3da45c76fb2f44aa87e32091e56185bf`;
  откат — test22 `03a3e3e2c578b700067bfb2b7a9aa553b8f2b918219ad7e82ff6b4d59d0b64b3`.
- Исправление сборки: в `gta7-camera-probe.c` добавлен `#include <linux/delay.h>`
  (без него `msleep` не объявлен — первая сборка падала).
