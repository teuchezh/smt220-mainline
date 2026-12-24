# Camera bring-up checkpoint (test30b-gc02m1, 2026-12-24)

## Текущее состояние

- Образ: `recovery-7.3.5-test30b-gc02m1.img` (sha256 `7726f320…`), ядро
  `7.3.5-android17-0-r1-itskenny0+ #25`, загружен в p39; планшет в Wi‑Fi,
  SSH `root@192.168.1.233` (DHCP-адрес может смениться; в этой серии ребутов
  устройство также получало `.209`/`.146`), `power_state=off`, `cheip-shell`
  работает, экран/OVL/RDMA/датчики/Wi‑Fi живы, `p51` смонтирован `ro` в
  `/mnt/alpha-ro`.
- Откат: `recovery-7.3.5-test30-gc02m1.img` (`c18ed00b…`, фронт работает,
  задняя на CAMSV3 не работает — промежуточный), `recovery-7.3.5-test29-csi1.img`
  (`fbabad05…`, проверенный задний тракт CSI1/SENINF3→CAMSV1), test28/test23/test22.

## Рабочие тракты (test30b)

| Сенсор | I2C | MIPI | SENINF (port) | Route | CAMSV / video | Формат |
|---|---|---|---|---|---|---|
| GC8054 (задняя) | i2c2 `0x31` | CSI1, 4 lane | `seninf3_csi1_in` port 1, `clock-lanes=2`, `data-lanes=<1 3 0 4>`; sensor endpoint `data-lanes=<1 2 3 4>`, link-freq 336 MHz | sink 1 → source 5 | CAMSV2 (`1a051000`, IRQ 244, M4U SOC1) → `/dev/video1` | 3264×2448, SGRBG10 (`MBgA`), 9,987,840 байт |
| GC02M1 (фронтальная) | i2c4 `0x37` | CSI0, 1 lane | `seninf1_csi0_in` port 0, `clock-lanes=2`, `data-lanes=<1>`; sensor endpoint `data-lanes=<1>`, link-freq 360 MHz | sink 0 → source 4 | CAMSV1 (`1a050000`, IRQ 243, M4U SOC0) → `/dev/video0` | 1600×1200, SRGGB10 (`MBR A`), 2,400,000 байт |

Важные детали:
- SENINF (`seninf_6765_conf`, `camsv_cam_mux=2`) маршрутизирует подключённые
  входы по порядку портов на outputs 4,5,…: фронт (port 0) → output 4 → CAMSV1,
  задняя (port 1) → output 5. MUX1/CAM MUX3 физически ведёт в **CAMSV2**
  (`1a051000`), а не в CAMSV3 (`1a052000`): вариант с CAMSV3 (`test30-gc02m1`)
  не давал ни одного кадра, CAMSV2 работает (0 errors, SOF/done идут).
- `mipi_csi0` включается с `status="okay"` без `num-lanes=<1>`: PHY-драйвер
  `phy-mtk-mipi-csi-0-5` (CDPHY) сейчас поддерживает только 4D1C и отклоняет
  `num-lanes!=4` (`Only 4D1C mode is supported for now!`, из-за чего seninf
  probe падал с `-EINVAL`). PHY настраивается в 4D1C, а SENINF для GC02M1
  включает один data lane (`data-lanes=<1>` → CSI0A_L1).
- Драйвер GC02M1: `drivers/media/i2c/gc02m1.c`, `CONFIG_VIDEO_GC02M1=y`
  (Kconfig/Makefile/`.config`), 8-битные адреса регистров (`devm_cci_regmap_init_i2c(client, 8)`),
  init-таблица из вендорного `gc02m1sub_cxtmipi_Sensor.c` (203 пары), chip ID
  `0xf0/0xf1 = 0x02e0`, stream: page 0 `0xfe=0`, `0x3e=0x90` (on)/`0x00` (off).
  Init заканчивается `0xfe=0x00, 0x3e=0x00`, режим 1600×1200 = `0x3e=0x90`.
- Питание/MCLK/reset по-прежнему через `gta7-camera-probe` (`power_state=cam0|cam1`),
  питается только один слот одновременно.
- `gc8054.c` без изменений; его DTS-путь в test30b возвращён на проверенный в
  test29 CSI1/SENINF3 (port 1), но теперь через CAMSV2 (`/dev/video1`).

## Захват и helper

`gta7-cam-capture` (исходник `gta7-cam-capture.c`, статический
`aarch64-linux-gnu-gcc -static -O2`) теперь сам находит тракт в `/dev/media0`:

```
gta7-cam-capture out.raw want timeout sensor [pre_delay_ms] [save_index]
  sensor: gc8054 | gc02m1
  save_index: какой по счёту кадр сохранить (0 = первый)
```

Он находит entity сенсора, проходит по media-ссылкам `sensor → seninf → camsv →
video`, сам выбирает `/dev/video0` (фронт/CAMSV1) или `/dev/video1`
(задняя/CAMSV2), выставляет форматы (1600×1200 SRGGB10 или 3264×2448 SGRBG10).
`run-capture.sh` (SENSOR=gc02m1|gc8054), `run-capture-front.sh` — обёртки с
watchdog и `power_state`.

`i2c8.c`/`i2c8` — helper для 8-битных регистровых адресов GC02M1:
`i2c8 /dev/i2c-4 0x37 <reg> <val> ...` (запись), `i2c8 /dev/i2c-4 0x37 <reg>`
(чтение). Старый `i2c-poke`/`i2c-peek` — только для 16-битных адресов GC8054
(`/tmp/i2c-poke /dev/i2c-2 0x31 <reg> <val> ...`).

## Результаты: реальные кадры

- **Фронтальная GC02M1 — реальная сцена получена.** Фронтальная смотрит вверх:
  на кадре потолок с балками/коробом и светильником (не тест-паттерн).
  - `frame-front.raw` / `frame-front-*.png` — штатная экспозиция (mean ~185/1023,
    p50=133, p99=792; шумно, но сцена читается).
  - `frame-front-bright.raw` / `frame-front-bright-*.png` — после записи
    `0xb6=0x02` (gain index 2, ~2×) и `0x41/0x42=0x2002` (frame length 8194):
    mean ~235–279/1023, сцена ярче (`front-bright2` снимок: mean 278).
  - Тест-паттерн выключен: init пишет `0xfe=0x01, 0x8c=0x10` (off), а кадр —
    обычная сцена, не полосы. Прямое чтение page 1 из userspace через `i2c8`
    возвращает 0 (`0x8c`), т.е. page-регистры читаются ненадёжно; ориентир —
    сама картинка и init-таблица.
  - Проверка регистров экспозиции/усиления GC02M1: запись `0xb6=0x02`
    (coarse gain) и `0x41/0x42=0x2002` (frame length) применяется и повышает
    яркость; запись `0x03/0x04` (shutter) и `0xb1/0xb2` (digital gain) в этом
    тесте не сохранилась в readback (сенсор/латч вернул старые значения
    `0x03=0x04, 0x04=0xa1, 0xb1=0x04, 0xb2=0x00`). Для 3A/полноценной
    экспозиции нужно разбираться отдельно (сейчас есть рабочий gain через 0xb6).
- **Задняя GC8054 — поток работает, реальной сцены нет.** Захват через CAMSV2
  (`/dev/video1`) проходит без ошибок (SOF/done, 0 errors). Обычный кадр
  (`real-now.raw`) тёмный/шумный (mean ~231/1023).
  - Тест-паттерн `0x008c=0x01` даёт цветные полосы (`frame-tp3.raw/png`) —
    тракт данных подтверждён; для обычного кадра `0x008c=0x00` (проверено
    чтением и картинкой).
  - Регистры экспозиции/усиления реально работают: запись shutter
    `0x0202/0x0203=0x2000`, frame length `0x0340/0x0341=0x2002`, gain
    `0x0204/0x0205=0x3000` (12×, читается обратно `0x30/0x00`, shutter
    читается `0x1ff2`) подняла mean с ~231 до ~392–398/1023
    (`frame-rear-highgain.raw/png`). Картинка остаётся равномерным шумом с
    горизонтальными полосами — сцены нет: камера смотрит в тёмную
    поверхность/закрыта, света нет. Нужно поднять планшет и повторить:
    ```sh
    # на планшете, после копирования gta7-cam-capture и i2c-poke в /tmp
    echo cam0 > /sys/devices/platform/camera-probe/power_state
    /tmp/gta7-cam-capture /tmp/rear.raw 5 6000 gc8054 1200 2 &
    sleep 1
    /tmp/i2c-poke /dev/i2c-2 0x31 0x008c 0x00 \
      0x0202 0x20 0x0203 0x00 0x0340 0x20 0x0341 0x02 \
      0x0204 0x30 0x0205 0x00
    wait
    echo off > /sys/devices/platform/camera-probe/power_state
    ```
    (gain 12× даёт сильный шум; для сцены можно начать с `0x0204 0x04 0x0205 0x00`
    и поднять shutter/frame length по свету.)

## Артефакты в этой папке

- `gta7-cam-capture.c`, `gta7-cam-capture` — актуальный helper (выбор сенсора/тракта).
- `i2c8.c`, `i2c8`, `i2c-poke`, `i2c-peek` — I2C утилиты (8- и 16-битные адреса).
- `frame-front.raw`, `frame-front-*.png` — фронтальный реальный кадр (штатный).
- `frame-front-bright.raw`, `frame-front-bright-*.png` — фронтальный с усилением.
- `frame-rear-highgain.raw`, `frame-rear-highgain-*.png` — задний кадр с
  повышенной экспозицией/усилением (шум, без сцены).
- `real-now.raw`, `frame0*.png`, `frame-tp*.raw/png` — кадры test24–test29
  (тёмный задний и тестовый паттерн).
- `run-capture.sh`, `run-capture-front.sh`, `diag-*.sh`, `sweep-lanes.sh`,
  `test-seq.sh` — скрипты диагностики/захвата.
- `decoding`: `raw10_to_png.py` (в `/tmp/opencode/`): MIPI RAW10 packed → PNG,
  `raw10_to_png.py in.raw out_prefix width height [RGGB|GRBG|BGGR|GBRG]`.

## §12. Софт-ISP, AWB/AE и правильная раскладка RAW10 (2026-12-24)

### Главное: раскладка `MBRA`/`MBgA` — это MTISP, а не MIPI RAW10
- Формат `V4L2_PIX_FMT_MTISP_SRGGB10` (`MBRA`) / `SGRBG10` (`MBgA`) — это
  **MTISP packed 10-bit**: непрерывный little-endian битовый поток по 10 бит
  на пиксель (пиксели пересекают границы байт), а **не** MIPI RAW10 «4 пикселя
  в 5 байтах» (`[P0..P3 hi8][lo2×4]`). Декодирование:
  `P0 = b0 | (b1&3)<<8`, `P1 = (b1>>2) | (b2&0xf)<<6`, и т.д. (или просто
  читать поток по 10 бит LSB-first).
- Проверка: `frame-tp3.raw` (GC8054 test pattern) в MTISP-декоде даёт чистые
  полосы с полным диапазоном 0..1020; старый MIPI-декод давал 4-пиксельную
  периодичность (col0..3 = 287/116/475/377) и «зелёно-пурпурные» пятна.
  MTISP-декод `front-now.raw` сразу даёт чистую сцену без решётки.
- **CFA фронта = RGGB** (`SRGGB10`, `SENSOR_OUTPUT_FORMAT_RAW_R`). Фазы
  `front-now.raw` после BL: R/G/G/B = 18.6/25.9/25.5/16.5; подстановка GRBG
  меняет красный и синий (лента на кондиционере и ТВ зеленеют) — RGGB верно.
- **Black level = 64** (10-bit) для GC02M1 (и для реальных кадров GC8054;
  у `frame-tp3` тест-паттерн идёт от 0). После вычитания 64.
- Реальные кадры `front-now/frame-front` были сильно недодержаны: у
  `front-now.raw` RAW mean 85.6, p50 82, p99 122 (сигнал над BL всего ~18–58
  кодов), у `frame-front.raw` p50 65 (почти чёрный — свет был выключен).
  Прежние «mean 395/1023» и «black ~256» были артефактом неверной раскладки.

### Софт-ISP (`softisp.c`, хост и статический aarch64)
`softisp in.raw out.ppm W H [key=val...]`, `softisp --stats in.raw W H`:
1. MTISP RAW10 unpack (10 бит LE) → 2. black 64 → 3. bad-pixel: замена на
медиану 4 одноцветных соседей при отклонении > 40+0.5·med → 4. демозаик
Malvar-He-Cutler 5×5 → 5. AWB white-patch (верхние 10% не пересвеченных
пикселей; стабильно R≈1.38×, B≈1.54× на всех кадрах; gray-world даёт почти
то же) → 6. шумоподавление joint-bilateral в YCbCr (luma 5×5 bilateral,
chroma 5×5 с гайдом по Y, σ_range = denoise·2.2·σ_noise) → 7. сатурация 1.15
→ 8. растяжение по перцентилям яркости p0.3..p99.7 + gamma 2.2 с сохранением
цветности → PPM → PNG. CCM из вендорного tuning не извлекался (вместо него
лёгкая сатурация); это главное упрощение.

### Экспозиция/усиление GC02M1 (страница 0, `0xfe=0`)
- Shutter: `0x03` (старшие 6 бит) / `0x04` (младшие 8), 10 бит; Frame length:
  `0x41` (старшие 6) / `0x42` (младшие 8); `frame_length = shutter + 16`.
- Gain: `0xb6` = индекс 0..15 из вендорной AGC-таблицы (`1.0, 1.5, 1.987,
  2.46, 3.09, 3.54, 4.05, 4.485, 4.975, 5.564, 6.123, 6.557, 7.041, 7.506,
  8.021, 10.095×`); `0xb1/0xb2 = 0x04/0x00` (digital 1×).
- Регистры применяются при записи во время стрима (helper в pre-delay,
  запись через `i2c8 /dev/i2c-4 0x37 ...`); readback может показывать старые
  значения — ориентироваться по кадру. Проверено: `0xb6=2` даёт ~1.9×,
  `0xb6=3`+shutter 3000 → 2.46×, `0xb6=6`+shutter 3000 → 4.05×.

Снятые кадры (power_state=cam1, свет включён):

| кадр | shutter | gain idx (×) | RAW p99 / p99.9 | σ_noise | PNG |
|---|---|---|---|---|---|
| front-now.raw (init, дефолт) | 1185 | 0 (1.0) | 122 / 138 | 4.2 | `front-tuned/front-now-after.png` |
| exp1 | 8192 | 0 (1.0) | 443 / 563 | 10.7 | `front-tuned/front-exp-shutter8192-gain0.png` |
| exp2 | 3000 | 3 (2.46) | 404 / 508 | 15.4 | `front-tuned/front-exp-shutter3000-gain3.png` |
| exp3 | 3000 | 6 (4.05) | 625 / 795 | 25.4 | `front-tuned/front-exp-shutter3000-gain6.png` |
| **front-ae.raw (AE)** | **11527** | **0 (1.0)** | **599 / 768** | **13.0** | **`front-tuned/front-final.png`** |

### AE и скрипт `capture-front-tuned.sh`
- Запускается на хосте, по SSH (`IP=192.168.1.233`, `PASS=<redacted>`) раскидывает
  helper'ы в `/tmp` планшета (ничего не устанавливает), включает `cam1`,
  в цикле (до 4 итераций) снимает RAW с заданными shutter/gain, считает
  `/tmp/softisp --stats` на планшете, целится в RAW `p99=600` (сигнал 536 над
  BL), приоритетно увеличивает shutter до 12000 строк, затем аналоговый gain;
  выключает камеру (`power_state=off`) на выходе. Затем качает финальный RAW
  и на хосте делает PNG (PIL/ImageMagick из PPM).
- Прогон 2026-12-24: итерация 1 `shutter=4000` → p99 250; итерация 2
  `shutter=11527, gain 0` → p99 599, p99.9 768, clip 0 — сошлось за 2 шага.
  Лог: `front-tuned/logs/capture-front-tuned.log`.
- Параметры лучшего кадра: `pattern=RGGB bl=64 awb=white sat=1.15 denoise=1.2
  lo=0.3 hi=99.7 gamma=2.2`.

### Артефакты
- `camera/front-tuned/front-now-before-old-decode.png`,
  `front-now-before-old-tuned.png` — как было (старый MIPI-декод);
  `front-now-after.png` — тот же `front-now.raw` через новый soft-ISP;
  `front-now-compare.png` — до/после рядом.
- `front-tuned/front-final.png` (=`front-ae.png`) и `front-final-preview.png`
  — финальный AE-кадр; `front-ae.raw`; `front-tuned/raw/*.raw` — исходные RAW;
  `front-tuned/logs/` — лог AE, stats, параметры, скомпилированные softisp.
- `bringup/softisp.c`, `bringup/capture-front-tuned.sh`.
- После тестов: `power_state=off`, `cheip-shell`/SSH/Wi‑Fi не трогались.

## §13. Задняя GC8054: реальный кадр + AE/софт-ISP (2026-12-24)

- Написан `capture-rear-tuned.sh` (по образцу фронтального): включает `cam0`,
  снимает RAW через CAMSV2 `/dev/video1`, управляет shutter `0x0202/3`,
  frame length `0x0340/1` и gain `0x0204/5` (`0x0400` = 1x), софт-ISP:
  `pattern=GRBG bl=64 awb=white sat=1.15 denoise=1.2`, поворот 90°.
- AE сошёлся за 2 итерации: `gain=1.88x` (reg `0x0788`), `shutter=16000`,
  `framelen=16016` → RAW `p99=603`, `p99.9=716`, clip=0, `RAW mean=214.5`.
- Получен реальный кадр комнаты (стена, кондиционер/короб, монитор с Windows,
  ПК-корпус): `rear-tuned/rear-ae.png` (полный 2448×3264 после поворота на 90°),
  `rear-ae-preview.png`, `rear-ae.raw`; лог `rear-tuned/logs/capture-rear-tuned.log`.
- Замечание: камера до этого смотрела в тёмную поверхность; сейчас сцена
  видна, кадр рабочий. CFA `GRBG` (SGRBG10) — цвета естественные (белая стена,
  синий экран, красная ручка). Шум заметен, но структура и цвет корректны.
- После съёмки `power_state=off`, cheip/SSH живы.

## §14. Задняя камера при основном свете (2026-12-24)

- После включения основного света AE сошёлся за 2 итерации: **gain 1.0×**
  (reg `0x0400`), **shutter 10833**, framelen 10849 → RAW `p99=597`, p99.9=722,
  clip=0, mean 304, RAW noise sigma 15.9 (вместо gain 1.88×/shutter 16000 в
  темноте).
- Файлы: `rear-tuned/rear-ae-light.png` (полный 2448×3264), `rear-ae-light-preview.png`,
  `rear-ae-light-sharp.png` / `...-sharp-preview.png` (демо unsharp 1.6r/70%),
  `rear-ae-light.raw`.
- Резкость на 100% ограничена фокусом: AF-привод на i2c2 `0x0c` (вендор:
  GT9772AFHLT/GT9769AF/VA26X802AF/FP5510MAIN6AF, 7-бит адрес 0x0c) не поднят;
  линза стоит в положении по умолчанию. Следующий шаг — свип DAC по 0x0c и
  выбор лучшего фокуса + опционально unsharp в softISP.

## §15. AF-привод задней камеры (i2c2 0x0c) — проверка

- Помощник `i2craw` (static aarch64) добавлен в `bringup/`: raw I²C
  `w`, `r`, `q`. При питании `cam0` привод на `0x0c` отвечает на запись;
  чтение даёт нули (write-only / readback не поддерживается).
- Проверены протоколы кандидатов: GT9772AFHLT (init `ED=AB`, позиция
  `03=hi, 04=lo`), GT9769AF (init `02=02,06=61,07=39`, `03=hi,lo`),
  VA26X802AF/FP5510MAIN6AF (2-байтовая 10-битная DAC-запись).
- Двигает линзу **GT9772/GT9769-протокол**: позиция 0 — резко (sharp=3.85),
  512 — 3.69, 1023 — 3.57 (заметно размыто, см. сравнение
  `/tmp/af-compare.png`). VA26/FP5510-протоколы эффекта не дали (3.57
  одинаково) — вероятно, чип GT9772AFHLT или GT9769AF.
- Тонкий свип 0..300: лучшее — **0–20** (3.792–3.794), к 240 падает до 3.771;
  **штатное положение линзы уже около лучшего фокуса** (0). Применение AF
  pos 0 в `capture-rear-tuned.sh` (`rear-ae-af.png`) не изменило резкость
  относительно `rear-ae-light.png`: остаточная мягкость — оптика/ISP
  (демозаик+denoise без шарпа), а не фокус.
- В `capture-rear-tuned.sh` добавлена установка AF pos 0 (init `w ed ab`,
  `w 03 00`, `w 04 00`) перед захватом.

## §16. Непрерывный поток, AE на лету, unsharp в softISP и установка в /opt/camera (2026-12-24)

### 16.1 `stream-cam` — непрерывный V4L2-поток + статистика + AE
- Исходник/бинарь: `bringup/stream-cam.c`, `bringup/stream-cam`
  (`aarch64-linux-gnu-gcc -static -O2 -pthread`). Тот же поиск тракта по
  `/dev/media0`, что и в `gta7-cam-capture`; mmap 6 буферов, `DQBUF/QBUF`
  в цикле, `poll`; печатает `FRAME` (dt/inst_fps/avg_fps), `STATS`, `AE`,
  `SAVED`, `SUMMARY` (fps, seq/gaps, dt min/avg/max, cpu_s, финальные shutter/gain).
- Статистика RAW считается в отдельном pthread по копии кадра (main сразу
  возвращает буфер в очередь), поэтому поток не тормозит и не теряет кадры.
  Сэмплирование: каждый 4-й пиксель MTISP packed 10-bit для гистограммы
  (mean/p50/p99/p99.9/clip) + разреженная сетка для σ шума.
- AE на лету: цель `--ae --target 600` (RAW p99, сигнал над BL 64 = 536);
  мёртвая зона ±10%, шаг ограничен 0.25–4× за обновление. Регистры пишутся
  напрямую через `/dev/i2c-2` (GC8054, 16-бит адреса) / `/dev/i2c-4` (GC02M1,
  8-бит адреса): shutter, frame length=shutter+16, gain (задняя 0x0400=1×..0x4000;
  фронт индекс 0..15). Ordering исправлен: при увеличении frame length сначала
  пишется 0x0340/41 (front 0x41/42), затем shutter; при уменьшении — наоборот
  (иначе запись shutter>framelen может не примениться).
- Помощник `--out FILE --save-frame N` сохраняет N-й кадр из потока.

Измеренные параметры потока (кадр 3264×2448 / 1600×1200, 6 буферов):
| сенсор | режим | кадр | fps | интервал | примечание |
|---|---|---|---|---|---|
| GC8054 (задняя) | shutter 2304, gain 1× | 30.34 fps | 32.96 мс | 180 кадров/6 с, gaps=0, 0 ошибок |
| GC8054 (задняя) | shutter 10833, gain 1× | 7.08 fps | 141.2 мс | линия ~13.0 мкс/строку |
| GC02M1 (фронт) | shutter 4000, gain 0 | 9.83 fps | 101.74 мс | линия ~25.3 мкс/строку |
| GC02M1 (фронт) | AE: shutter 1789, gain 0 | 21.83 fps | 45.8 мс | 652 кадра/30 с, gaps=0 |

AE на лету (фронт, реальный свет): старт shutter=4000/gain_idx=0, RAW
p99=1023 clip=0.0275 → одно обновление `shutter 4000→1789` → p99=605–610,
clip=0, стабильно 30 с (652 кадра, 21.83 fps, gaps=0, cpu_s=1.95 за 30 с,
температура 40.5→40.7 °C, dmesg без ошибок). Логи:
`stream/logs/front-ae-14s.log`, `stream/logs/front-ae-30s.log`; финальный
кадр из потока: `stream/frames/front-stream-ae.raw/.png` (softISP с unsharp).
Задняя: в текущем положении камера смотрит в тёмную поверхность (RAW p99≈65
на любых экспозициях, при gain 16× растёт только шум σ 1.1→9.3), поэтому
живой AE-тест задней в этой сессии не показателен; запись регистров проверена
отдельно (`stream/logs/rear-register-order-test.log`, `rear-pattern-tp.log`:
0x008c=1 даёт тест-паттерн; shutter/framelen меняют fps 30→7; gain 0x4000
меняет σ шума). Проверенные ранее (test30b) значения задней при свете:
shutter≈10833, gain 1×, p99≈597.
- Драйверы сенсоров поддерживают только полный режим (GC8054 3264×2448,
  GC02M1 1600×1200): `enum_frame_size` отдаёт единственный размер, меньших
  разрешений/кропа в ядре нет; кроп/масштаб — только в софт-ISP/на хосте.
- Наблюдение (дважды воспроизведено в этой сборке #25): после потока
  фронтальной камеры запуск задней в той же загрузке не даёт кадров
  (CAMSV2: irqs/sof/done не растут, dmesg без ошибок; sensor при этом
  инициализируется и stream on). После перезагрузки задняя снова работает.
  Переключение камер в одной загрузке без необходимости не делать; для
  чередования — перезагрузка. Текущая загрузка: после фронта задняя без
  перезагрузки не снимает (power_state=off).

### 16.2 softISP: опциональный luma unsharp
- В `softisp.c` добавлены ключи `unsharp=amount[,radius]` (и алиас
  `sharpen=amount`, radius=1.0): гауссово размытие яркости финального
  tone-mapped RGB (раздельные горизонтальный/вертикальный проходы,
  σ=radius, half=round(2·radius)) и добавление `amount·(Y−blur)` ко всем
  каналам (цвет сохраняется). По умолчанию выключено.
- Сравнение на `rear-tuned/rear-ae-light.raw` (GRBG, 3264×2448) и
  `front-tuned/front-ae.raw` (RGGB, 1600×1200), профиль
  `bl=64 awb=white sat=1.15 denoise=1.2 lo=0.3 hi=99.7 gamma=2.2`:
  метрика резкости (stddev лапласиана luma) задняя: before 2.71 →
  0.3/1.0 2.72 → 0.45/1.2 2.75 → 0.6/1.5 2.99 → 0.8/1.5 3.26;
  фронт: 4.36 → 4.85 → 5.23 → 5.81 → 6.34.
  Визуально по кропам 100%: **мягкий рекомендуемый режим `unsharp=0.45,1.2`**
  — края (кондиционер, решётка ПК, красный зажим) заметно чётче, гало нет;
  0.6/1.5 сильнее; 0.8/1.5 уже даёт ringing на контрастных краях. Задняя
  оптика сама по себе мягкая (AF pos 0 — оптимум), сильный unsharp не спасает
  и вредит.
- Aarch64 static `softisp` (с unsharp) собран и проверён на планшете:
  полный кадр 1600×1200 с `unsharp=0.45,1.2` — 7.1 с, PPM 5.76 МБ.
- Артефакты: `stream/isp/` — `softisp-host` (x86_64), `rear-ae-light-before.png`,
  `rear-ae-light-unsharp-045-12.png`, `rear-unsharp-crops-top.png`,
  `rear-unsharp-crops-bot.png`, `front-ae-before.png`,
  `front-ae-unsharp-045-12.png`, `front-unsharp-crops.png` (сетки до/после
  и варианты 0.3/0.45/0.6/0.8); исходники — `bringup/softisp.c`.

### 16.3 Постоянная установка на p51: `/opt/camera`
- Установлено на p51 в `/opt/camera` (в работающей системе видно как
  `/mnt/alpha/opt/camera`; в chroot/rootfs — `/opt/camera`):
  `stream-cam`, `gta7-cam-capture`, `softisp`, `i2craw`, `i2c-poke`, `i2c8`,
  `capture-front-tuned.sh`, `capture-rear-tuned.sh` (хостовые SSH-скрипты,
  запускать с ПК с `IP=...`), `README-RU.txt`, `rollback.sh`,
  `src/` (`stream-cam.c`, `softisp.c`, `gta7-cam-capture.c`, `i2craw.c`,
  `i2c8.c`, `i2c-peek.c`, `softisp-host-x86_64`).
- Бэкап/учёт: `/opt/powervr-gpu/backup/camera-20261224/` (`README.txt`,
  `before-state.txt`: до установки `/opt/camera` отсутствовал,
  `install.sha256`). Откат: `/opt/camera/rollback.sh` (remount rw
  `/mnt/alpha-ro` → `rm -rf /mnt/alpha-ro/opt/camera` → sync → remount ro;
  если живой ro-mount не даёт remount rw — автоматический fallback через
  loop-монтирование p51; каталог бэкапа сохраняется). Вручную:
  `mount -o remount,rw /mnt/alpha-ro; rm -rf /mnt/alpha-ro/opt/camera; sync; mount -o remount,ro /mnt/alpha-ro`.
- Особенность p51 в этой загрузке: ext4 содержал незавершённый orphan
  inode/грязный orphan file (ошибки с прошлых записей), из-за чего
  `mount -o remount,rw /mnt/alpha-ro` на живом ro-mount давал EINVAL
  («Couldn't remount RDWR because of unprocessed orphan inode list»).
  Выполнен `e2fsck -fy /dev/mmcblk0p51` (исправлены orphan inode 525569,
  битмапы, orphan file block 91; ФС чистая), после чего установка сделана
  через loop-монтирование (`losetup` + ro→rw→запись→sync→umount→ro-проверка);
  оригинальный `/mnt/alpha-ro` всё время оставался `ro`. После установки
  p51 снова только `ro` (loop отмонтирован).
- Проверка: sha256 всех файлов на диске p51 совпали с `install.sha256`
  (и после повторного ro-монтирования через loop); в overlay
  `/mnt/alpha/opt/camera` виден; оттуда запущены `softisp --stats` и полный
  `softisp ... unsharp=0.45,1.2` (rc=0, 7.1 с) и `stream-cam` 1 с на фронте
  (21.0 fps, p99≈610, gaps=0). cheip/Wi‑Fi/BT/датчики/XFCE не затрагивались.

### 16.4 Состояние планшета после работ
- Ядро `7.3.5-android17-0-r1-itskenny0+ #25`, IP сменился после перезагрузки:
  **192.168.1.107** (Wi‑Fi MAC 00:08:22:xx:xx:xx), SSH/dropbear и Wi‑Fi живы.
- `power_state=off`; камера выключена. `cheip-shell` остановлен по указанию
  пользователя; запущен Xorg/XFCE (не трогались). `p51` смонтирован `ro`
  в `/mnt/alpha-ro`, поверх — overlay `/mnt/alpha`.
- Откат образа (на случай проблем с ядром): `recovery-7.3.5-test30b-gc02m1.img`.
