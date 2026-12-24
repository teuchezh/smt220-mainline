# SM-T220 (MT6765 / MT8768T), mainline Linux 6.18.9 — аудит v14, система checkpoint-диагностики и офлайн-кандидаты

**Дата:** 2026-12-20  
**Статус:** всё ниже — офлайн-анализ и подготовка образов. **Ничего не прошивалось, планшет не перезагружался, звуковые тесты не запускались.** Результаты на устройстве не заявляются; все кандидаты требуют проверки через Odin (AP only).

Каталог результатов: `/root/cheip-os/out/smt220-research/mainline/`  
Исходные артефакты в `/root/cheip-smt220/` не изменялись. Обновлены только явно указанные файлы в `/root/cheip-os/out/smt220-mainline/` (исправленный v14 + README + sha).

---

## 1. Краткий итог

1. **Исходный v14 проверен офлайн и признан корректным по адресу патча**, но в нём найден дефект: 28-байтный патч из README-V14 обещал WFI-цикл, а фактически после `wfi` падал в оригинальную инструкцию `0x320660: cbz x20, 0x3206e0`. Это исправлено: 32-байтный вариант с `b 0x32065c` после `wfi` (как в v13). Исправленный v14 отличается от исходного Image-v14 ровно 4 байтами по offset `0x320660`.
2. **Адрес `0x320644` действительно находится на исполняемом пути `start_kernel`**, непосредственно перед `pr_notice("%s", linux_banner)` и вызовом `setup_arch(&command_line)`. Цепочка входа доказана статически: `0x4 -> 0x413000 -> 0x31a088 (primary_entry) -> ... -> 0x326cf0 (__primary_switched) -> 0x326d74 bl 0x3205f0 (start_kernel) -> 0x320644`.
3. **Упаковка v14 (boot header v2, gzip Image, big-endian DTBO, DTB, initramfs, tar) целостна** и побайтно воспроизводится нашим скриптом из базы v12 (`boot-v12.img` воспроизведён байт-в-байт, self-test пройден). Явных ошибок упаковки, которые гарантированно роняют ядро до `start_kernel`, не найдено. Есть отличия/риски, разобранные в разделе 4 (короткий cmdline, FDT в `x0` читается ещё в `early_map_kernel` до `start_kernel`, ATAG/tags, reserved-memory и т.п.).
4. **Исправленный v14 положен в `/root/cheip-os/out/smt220-mainline/`**: `smt220-mainline-test-v14.tar`, `README-V14.txt`, `sha256sums-v14.txt`. Исходный v14 сохранён в `/root/cheip-smt220/` без изменений.
5. **Подготовлены офлайн-кандидаты для обеих веток** (быстрый/медленный сброс v14): v15/v16 и дополнительные точки до `start_kernel` и после него. Все — в `candidates/`, с именами, README и sha256. **Прошивать только по одной штуке и только после получения результата предыдущей.**
6. **Инструменты**: `tools/patch_bootimg.py` (переиспользуемый патчер+упаковщик, self-test), `tools/audit_v14.py` (аудит v14/упаковки), `tools/analyze_image.py` (статический анализ Image/xrefs), `checkpoints.json`, `audit/`.

---

## 2. Аудит исходного v14 (до исправления)

Полный лог проверок: `audit/v14-audit.txt` и `audit/v14-audit.json` (запуск `tools/audit_v14.py`, итог PASS для исходных файлов).

### 2.1. Исходные хэши (проверены)

| Файл | SHA-256 |
|---|---|
| `smt220-mainline-test-v14.tar` (исходный, `cheip-smt220` и копия в `out/smt220-mainline` до обновления) | `8389d536b1770140c83b0ab1070c26f761d8ca63bb575301a5dcb864a17c3230` |
| `boot-v14.img` (исходный) | `97c9c132ae3221918b78c633da8948982c7ac9963133385951df908b09b1e1ba` |
| `kernel-Image-v14.gz` | `85994ce74c43100017377217d5360d59f5f3f8e4de9d6534dc08ad070b0adc12` |
| `Image-v14` (decompressed) | `10ad9e8aa3c7fd06ab23fe91c75a0d64cdafe90adcf43a1655ae51a4e4b1c2e6` |

### 2.2. Что именно пропатчено

`Image-v12` и `Image-v14` имеют одинаковую длину `0x41312c` (4 272 428 байт) и различаются **ровно 26 байтами** в диапазоне `0x320644..0x32065f`. Это 7 инструкций из 28 байт:

```
0x320644  mov  x0, #9
0x320648  movk x0, #0x8400, lsl #16     ; x0 = 0x84000009 (PSCI SYSTEM_RESET)
0x32064c  mov  x1, #0x1000000           ; задержка ~16.7M итераций
0x320650  subs x1, x1, #1
0x320654  b.ne 0x320650
0x320658  smc  #0
0x32065c  wfi
```

**Дефект:** следующая инструкция `0x320660` в Image — оригинальная `cbz x20, 0x3206e0` (слово `0xb4000414`), а не ветка на `wfi`. В v13 после `wfi` стояла `b 0x413018` (32 байта, 8 инструкций), т.е. настоящий WFI-цикл. В v14 README утверждал «same sequence that v13 used» / «WFI loop», но 28-байтный вариант не зацикливался: если `smc #0` вернётся, выполнение уйдёт в `cbz x20` с сохранённым вызывающим значением `x20` и далее в произвольный код. Это не влияло бы на успешный PSCI-сброс, но fallback был сломан.

### 2.3. Доказательство, что `0x320644` — исполняемый путь `start_kernel`

Все адреса ниже — file offsets в распакованном Image (до включения MMU физический адрес = `0x40080000 + offset`). Контексты дизассемблера: `audit/checkpoints-disasm.txt`, результаты анализа: `audit/image-analysis.json`.

1. Заголовок Image: `0x0: nop`, `0x4: b 0x413000` (в v12/v14 заголовок переведён на хвостовой probe-код в конце файла).
2. Хвостовой код `0x413000..0x41312b` — это v12 marker code: пишет структуру/строку маркера в `0x47d1f000` и `0x47d20000` (внутри reserved ramoops `0x47c90000..0x47d70000`) и на `0x4130d0` делает `b 0x31a088`.
3. `0x31a088` — вход `primary_entry` (подтверждено по коду: `bl 0x326c74` = `record_mmu_state`, `bl 0x326cc0` = `preserve_boot_args`, затем `early_init_stack`, `__pi_create_init_idmap`, `init_kernel_el` (`0x31a0f4`), `__cpu_setup` (`0x31a6b0`), переход на `__primary_switch` (`0x31a5d8`)).
4. `__primary_switch` (`0x31a5d8`): `bl __enable_mmu` (`0x31a524`), затем `bl __pi_early_map_kernel` (`0x324994`), затем загружает виртуальный адрес `__primary_switched` (`0x326cf0`) и делает `br x8` после включения MMU.
5. `__primary_switched` (`0x326cf0`): настраивает `init_task`/стек, `VBAR_EL1`, сохраняет `x21` (FDT) в `__fdt_pointer`, вычисляет `kimage_voffset`, вызывает `set_cpu_boot_mode_flag` и `finalise_el2`, затем на **`0x326d74` делает `bl 0x3205f0` = `start_kernel`**. Единственный вызов `start_kernel` в образе.
6. `start_kernel` (`0x3205f0`): пролог, `set_task_stack_end_magic` (`bl 0x25e84`), `smp_setup_processor_id` (`bl 0x322cd4`), `msr daifset,#3`, `early_boot_irqs_disabled=true`, `boot_cpu_init` (`bl 0x328344`), затем **`0x32063c..0x32064c`**:
   - `0x32063c adrp x1, 0x2de000` + `0x320644 add x1, x1, #0x1e0` -> `0x2de1e0` = строка `"Linux version 6.18.9 ..."` (`linux_banner`);
   - `0x320640 adrp x0, 0x2de000` + `0x320648 add x0, x0, #0x427` -> `0x2de427` = `"\x015%s"` (printk KERN_NOTICE + `%s`);
   - `0x32064c bl 0x13d38` = `_printk` — это `pr_notice("%s", linux_banner)`.
7. Сразу после: `0x320650 add x0, sp, #0x68` и `0x320654 bl 0x322d08` = **`setup_arch(&command_line)`**; `0x320658 bl 0x32d924` = `jump_label_init`.

Таким образом, патч v14 заменяет начало последовательности `pr_notice(linux_banner)` и тем самым **сбрасывает ядро до входа в `setup_arch`**, но **после** `set_task_stack_end_magic`, `smp_setup_processor_id`, отключения прерываний и `boot_cpu_init`. Это корректная точка «дошло ли до `start_kernel` до `setup_arch`».

### 2.4. Упаковка v14 — проверено

- `boot-v14.img` = 33 554 432 байт (32 MiB), хвост нулевой; tar USTAR с единственным `boot.img` размером 33 554 432, содержимое совпадает с `boot-v14.img`; `out/smt220-mainline` tar совпадал с локальным.
- Header v2, page=2048, os_version=`0x18000195`, header_size=1660; kernel_addr=`0x40080000`, ramdisk_addr=`0x51b00000`, tags_addr=`0x47880000`, dtb_addr=`0x47880000`. Совпадает со stock alpha (`/root/cheip-os/out/smt220-alpha/boot.img.tar`) по всем ключевым полям, кроме размеров и cmdline.
- Kernel payload = `kernel-Image-v14.gz` (gzip valid, decompress = `Image-v14`).
- Ramdisk payload sha256 = `5b49cdcf...` = `initramfs-v9.cpio.gz`; gzip/newc валиден, `/init` — статический ELF64 AArch64.
- DTB payload = `smt220-test-v8.dtb` (22 378 байт), FDT magic `d00dfeed`, totalsize корректен. DTBO-обёртка: big-endian `dt_table_header` (magic `0xd7b7ab1e`, total `0x57aa`, hdr_size 32, entry_size 32, count 1, offset 32, page 2048, version 0) + `dt_table_entry` (dt_size `0x576a`, offset 64, id/rev/custom 0). Это совпадает с форматом stock alpha DTBO. Заголовок boot.img `dtb_size=0x57aa` = 64 + `0x576a`.
- Внутренний cmdline = `console=tty0 ignore_loglevel` (28 байт); `/chosen/bootargs` в DTB — тот же короткий вариант.
- Зарезервированная память DTB (25 узлов из `smt220-test-v8.dtb`): kernel (`0x40080000..0x40500000`) и ramdisk (`0x51b00000..0x51b3fae7`) не пересекаются ни с одним reserved-memory регионом. DTB (`0x47880000..0x478857aa`) попадает в `dtb-mrdump@47880000` (0x80000) — это ожидаемо/по замыслу, размер помещается.
- `framebuffer@79da0000` (simple-framebuffer): reg `0x79da0000` size `0x418000` (800x1340x4 = 4 288 000 = `0x417580` <= `0x418000`), stride 3200, format `a8b8g8r8`; соответствующий reserved-memory узел `framebuffer@79da0000` size `0xe60000` **без no-map** (v8+), т.е. доступ к simplefb возможен.

### 2.5. Исправленный v14

Исправление: 32 байта `0x320644..0x320663`:

```
0x320644  mov  x0, #9
0x320648  movk x0, #0x8400, lsl #16
0x32064c  mov  x1, #0x1000000
0x320650  subs x1, x1, #1
0x320654  b.ne 0x320650
0x320658  smc  #0
0x32065c  wfi
0x320660  b    0x32065c        ; WFI-цикл (в исходном v14 здесь была cbz x20,0x3206e0)
```

От исходного Image-v14 отличается **только 4 байтами** по `0x320660..0x320663` (было `b4000414`, стало `17ffffff`). Всё остальное (kernel, DTB, initramfs, cmdline, упаковка, хвостовой v12 marker code) не менялось.

Новые хэши (лежат в `/root/cheip-os/out/smt220-mainline/` и в `candidates/`):

| Файл | SHA-256 |
|---|---|
| `smt220-mainline-test-v14.tar` (исправленный, в `out/smt220-mainline` и `candidates/` как `...-v14-fixed.tar`) | `6e8e81b5db2ab8b1d487c641b4cef3384a1e4019b05d4e89285cb1cadfbc2fa2` |
| `boot-v14.img` / `boot-v14-fixed.img` | `459b73f87f655d73d608d28c75071bb6283766cf76453ce20ec52c7d14a62ca4` |
| `Image-v14` (decompressed, fixed) | `a28e7109369f58e0f67b0420dc56f45821c088e49d0324165b5968053d390c4f` |
| `kernel-Image-v14-fixed.gz` | `a5c22220710a721c370cb1f04da01c8f599b6de49bbc9f173a767eda4b74a0f8` |

Исходный tar (`8389d536...`) остался в `/root/cheip-smt220/`. `out/smt220-mainline/README-V14.txt` и `sha256sums-v14.txt` обновлены.

---

## 3. План checkpoint-диагностики

### 3.1. Принцип

Каждый образ — та же база v12 (kernel 6.18.9, DTB v8, initramfs v9, короткий cmdline), в которой 32 байта по выбранному file offset заменены на:

```
mov x0,#9; movk x0,#0x8400,lsl16; mov x1,#0x1000000; subs x1,x1,#1; b.ne -4; smc #0; wfi; b -4
```

- **Быстрый сброс** (частый PreLoader в Диспетчере устройств Windows, как v13) => точка **достигнута**.
- **Медленный сброс ~60 с** (как v12) => точка **не достигнута** (сбой/зависание раньше; либо сбой самого PSCI SMC — см. оговорку 3.4).

Все смещения кратны 4, лежат в загружаемой части файла Image (`< 0x41312c`) вне BSS, и патч не пересекает другие точки входа. 32-байтный патч использует только PC-relative инструкции и не требует релокаций.

### 3.2. Карта точек (file offsets в Image)

| Точка / кандидат | Offset | Где исполняется | Что доказывает |
|---|---:|---|---|
| Заголовок Image | `0x4` | `b 0x413000` | Уже подтверждено v13 (сброс из `0x413000`). |
| v12 marker code | `0x413000` | физ., MMU off, до primary_entry | Уже подтверждено v13; пишет маркер в ramoops, затем `b 0x31a088`. |
| `pre-B-primary-entry` | `0x31a088` | физ., MMU off | Вход в оригинальный `primary_entry` после ветки маркера; до `record_mmu_state`/`preserve_boot_args`. |
| `pre-B-primary-switch` | `0x31a5d8` | физ., MMU off | `__primary_switch` после `init_kernel_el` + `__cpu_setup`, до `__enable_mmu`. |
| `pre-B-early-map-kernel` | `0x324994` | после `__enable_mmu`, idmap | Вход в `__pi_early_map_kernel`; отделяет `__enable_mmu` от `map_fdt`/`fdt_path_offset`/`init_feature_override`/очистки BSS/`map_kernel`. |
| `v15-B-primary-switched` | `0x326cf0` | виртуальный адрес, MMU on | Вход в `__primary_switched`: доказаны MMU, ранняя карта, релокация (в v7-конфиге `RELOCATABLE` off), а также успешное чтение FDT в `early_map_kernel`. |
| `v16-B-start-kernel-entry` | `0x3205f0` | виртуальный, MMU on | Вход в `start_kernel` (вызов с `0x326d74`): пролог `__primary_switched` (`init_cpu_task`, `finalise_el2`) прошёл. |
| **`v14-fixed`** | **`0x320644`** | start_kernel, до `setup_arch` | `start_kernel` достигнут до `setup_arch` (после `set_task_stack_end_magic`, `smp_setup_processor_id`, `boot_cpu_init`). |
| `v15-A-setup-fdt-ok` | `0x322e04` | внутри `setup_arch`, success-ветка | `early_init_dt_scan(dt_virt, dt_phys)` вернул успех (`0x322de0 tbnz w0,#0 -> 0x322e04`). При ошибке FDT код печатает `Error: invalid device tree blob...` и **навсегда зацикливается** на `0x322dfc` (`yield; b .`). |
| `v16-A-setup-arch-done` | `0x320658` | start_kernel сразу после `setup_arch` | Весь `setup_arch` (`0x322d08`) прошёл: unflatten DT, memblock/paging_init, PSCI, `smp_init_cpus`. |
| `v17-A-console-init-done` | `0x3209d8` | start_kernel сразу после `console_init` | Прошли timekeeping/IRQ/планировщик и `console_init` (`0x32b798`, tty0/fbcon/simplefb). |
| `v18-A-pre-exec-init` | `0x26a4fc` | `kernel_init` перед `run_init_process("/init")` | Прошли `kernel_init_freeable`, initcalls, распаковка initramfs; вызов `/init` сейчас произойдёт. |
| (справочно) перед `rest_init` | `0x320b24` | конец `start_kernel` | `bl rest_init` (`0x26a3e4`); при желании можно собрать тем же скриптом. |

Подтверждающие листинги: `audit/checkpoints-disasm.txt`. Ссылки на строки/вызовы: `audit/image-analysis.json` (`start_kernel=0x3205f0`, `setup_arch=0x322d08`, `fdt_error_loop=0x322dfc`, `fdt_scan_success_branch 0x322de0 -> 0x322e04`, `after_setup_arch_bl=0x320658`, `failed_exec_xrefs=0x26a50c`, `unpacking_initramfs_xrefs=0x3228c8`).

### 3.3. Дерево решений (запускать по одному образу за раз)

**Шаг 0.** Прошить **исправленный v14** (`out/smt220-mainline/smt220-mainline-test-v14.tar`, AP only). После теста восстановить alpha `smt220-alpha/smt220-alpha-pstore-read2.tar`.

#### Ветка A: v14 дал быстрый сброс (точка `0x320644` достигнута)

1. Прошить `v15-A-setup-fdt-ok` (`0x322e04`).
   - **Быстрый сброс:** ранний разбор FDT успешен; идти к `v16-A-setup-arch-done`.
   - **Медленно ~60 с:** сбой до/во время `early_init_dt_scan`: неверный указатель FDT в `x0` / неверный или повреждённый DTB / ошибка `fixmap_remap_fdt` / цикл ошибки на `0x322dfc` (он молчаливый, т.к. консоль ещё не инициализирована). Это главный подозреваемый при таком исходе — проверить, что загрузчик реально передаёт `x0 = 0x47880000` (DTB), а не ATAG/0/иной адрес, и что DTBO корректен.
2. `v16-A-setup-arch-done` (`0x320658`).
   - **Быстрый:** `setup_arch` завершён; идти к `v17-A-console-init-done`.
   - **Медленно:** сбой между успешным `early_init_dt_scan` и возвратом из `setup_arch`: `unflatten_device_tree`, `arm64_memblock_init`, `paging_init`, `psci_dt_init`, `smp_init_cpus` — вероятны проблемы DT/reserved-memory/PSCI/CPU nodes.
3. `v17-A-console-init-done` (`0x3209d8`).
   - **Быстрый:** `console_init` завершён; идти к `v18-A-pre-exec-init`.
   - **Медленно:** сбой между `setup_arch` и `console_init`: timekeeping/IRQ/scheduler/`console_init`/simplefb (возможна ошибка доступа к framebuffer reserved-memory или зависание в драйвере консоли; экран при этом может быть чёрным, т.к. tty0/fbcon мог не успеть).
4. `v18-A-pre-exec-init` (`0x26a4fc`).
   - **Быстрый:** ядро дошло до exec `/init` из initramfs (проблема дальше — userspace/init/reboot, но не ранний boot).
   - **Медленно:** сбой в `rest_init`/`kernel_init`/initcalls/распаковке initramfs/`mark_readonly`/`pti_finalize` (или PSCI SMC не сработал именно здесь — см. оговорку).

#### Ветка B: v14 дал медленный сброс ~60 с (точка `0x320644` не достигнута)

Порядок локализации (каждый следующий образ — только если предыдущий дал быстрый сброс):

1. `pre-B-primary-entry` (`0x31a088`).
   - **Медленно:** сбой ещё в хвостовом v12 marker code (`0x413000`, запись в `0x47d1f000/0x47d20000`) или в ветке `0x4130d0 -> 0x31a088`, либо PSCI SMC не сработал даже здесь (маловероятно: v13 с той же EL/точки сбрасывал).
   - **Быстро:** идти дальше.
2. `pre-B-primary-switch` (`0x31a5d8`).
   - **Медленно:** сбой в `record_mmu_state` / `preserve_boot_args` / `__pi_create_init_idmap` / `init_kernel_el` / `__cpu_setup` (например, неожиданный EL входа, ошибка при создании начальных таблиц, CPU setup).
   - **Быстро:** идти дальше.
3. `pre-B-early-map-kernel` (`0x324994`).
   - **Медленно:** сбой в `__enable_mmu` (или между `__primary_switch` и `__enable_mmu`).
   - **Быстро:** идти дальше.
4. `v15-B-primary-switched` (`0x326cf0`).
   - **Медленно:** сбой внутри `__pi_early_map_kernel` (`0x324994`): `map_fdt`/`fdt_path_offset(fdt_mapped, "/chosen")`/`init_feature_override`/`memset(__bss_start .. init_pg_end)`/`map_kernel` (включая fallback VA/LPA2). **Важно:** даже при `RANDOMIZE_BASE=n` `early_map_kernel` читает FDT из `x0` до `start_kernel`; неверный `x0` может уронить ядро уже здесь.
   - **Быстро:** идти дальше.
5. `v16-B-start-kernel-entry` (`0x3205f0`).
   - **Медленно:** сбой в прологе `__primary_switched` (`init_cpu_task`, `VBAR_EL1`, `kimage_voffset`, `set_cpu_boot_mode_flag`, `finalise_el2`) до вызова `start_kernel`.
   - **Быстро** (а v14 на `0x320644` медленный): сбой в первых вызовах `start_kernel` до `0x320644` (`set_task_stack_end_magic`, `smp_setup_processor_id`, `local_irq_disable`, `boot_cpu_init`) — маловероятно, но локализует.

### 3.4. Оговорки к методу

- **PSCI SMC как индикатор.** Все точки используют `smc #0` с `x0=0x84000009`. v13 подтвердил, что этот вызов сбрасывает устройство из хвостового кода входа (до `start_kernel`, при том же начальном EL). Не проверено офлайн, что SMC гарантированно не возвращает управление на более поздних стадиях (после смены EL/включения MMU). Если SMC вернёт ошибку, код уйдёт в `wfi; b wfi`; при замаскированных прерываниях это будет выглядеть как «медленный сброс ~60 с» (watchdog), т.е. **ложноотрицательный результат**. Это принципиальное ограничение диагностики без UART.
- Патч в `0x320644` (v14) перекрывает 8 инструкций, включая вызовы `pr_notice` и `setup_arch` (`0x320650..0x320660`), но сброс происходит до них; оригинальный код после `0x320660` не используется.
- На точках после `console_init`/`kernel_init` экран может оставаться чёрным (simplefb/панель не проверены), а pstore/ramoops ненадёжен; единственный сигнал — тайминг сброса/появление PreLoader в Windows.
- Никаких выводов о реальном поведении v14/v15/... на устройстве не делается: они не прошивались.

---

## 4. Офлайн-разбор упаковки и вероятных ранних сбоев

### 4.1. Что проверено и признано корректным

- **Загрузка/точка входа Image.** v13 (тот же Image-заголовок и gzip) уже показал, что загрузчик распаковывает Image и передаёт управление на ветку `0x4 -> 0x413000` (хвостовой код в конце файла, физически `0x40493000`). Значит, gzip-формат, адрес загрузки `0x40080000`, размер `image_size=0x480000` и доступ к памяти в конце образа работают.
- **v12 / v13 / v14 имеют одинаковые** заголовок boot.img (кроме `kernel_size` и размера payload), DTBO/DTB (`smt220-test-v8.dtb`), initramfs (`initramfs-v9.cpio.gz`) и cmdline; различается только `kernel-Image-*.gz`. v12: хвостовой marker code `0x413000` + `b 0x31a088` (image len `0x41312c`). v13: в `0x413000` записан 32-байтный reset-код (image len `0x413020`), заголовок всё так же ветвится на `0x413000`. v14: база снова v12, плюс патч в `start_kernel` (`0x320644`). Т.е. успешный сброс v13 подтверждает именно эту цепочку упаковки/загрузки, а не работу оригинального `primary_entry`/`start_kernel`.
- **Заголовок boot.img v2** полностью совпадает со stock alpha по ключевым полям: `kernel_addr=0x40080000`, `ramdisk_addr=0x51b00000`, `tags_addr=0x47880000`, `dtb_addr=0x47880000`, `page=2048`, `header_version=2`, `os_version=0x18000195`, `header_size=1660`. Отличие `second_addr` (у нас 0 из-за переполнения `BASE+0xbff88000 & 0xffffffff`, у stock `0xbff88000`) безвредно, т.к. `second_size=0` и у stock, и у нас. `tags_addr` в arm64 boot protocol не используется для ATAG (загрузчик передаёт FDT в `x0`); совпадение с `dtb_addr` — как в stock.
- **DTBO**: big-endian формат AOSP, корректные размеры/offset (64), совпадает со stock alpha по структуре. `dtb_size` в заголовке = полный размер DTBO (64+DT). DTB = `smt220-test-v8.dtb`, FDT magic/totalsize верны, `dtc` декомпилирует.
- **DTB memory/reserved**: memory@40000000 size `0xc0000000` (3 GiB, `0x40000000..0x100000000`); kernel/ramdisk не пересекают reserved-memory; DTB лежит в `dtb-mrdump@47880000` (0x80000) и помещается; simple-framebuffer `0x79da0000` size `0x418000` согласован с reserved `0xe60000` (без no-map, доступен).
- **initramfs** `initramfs-v9.cpio.gz`: gzip/newc валиден, `/init` — статический ELF64 AArch64, каталоги dev/proc/sys есть; адрес `0x51b00000` совпадает со stock.
- **Pstore marker в Image v12/v14** (важно для аудита): запись идёт в `0x47d1f000` и `0x47d20000` — обе страницы внутри reserved ramoops `0x47c90000..0x47d70000` (`ramoops@47c90000`, size `0xe0000`), не пересекают kernel/ramdisk/DTB. Ветка `b 0x31a088` по `0x4130d0` ведёт точно на первую инструкцию `primary_entry` (`bl record_mmu_state`), граница инструкции корректна.

### 4.2. Отличия/риски, которые не являются доказанной ошибкой

1. **Короткий cmdline.** В v8–v14 cmdline (и `/chosen/bootargs` в DTB) — только `console=tty0 ignore_loglevel` (28 байт); в v3–v7 и stock alpha — 466/502 байта с `bootopt=64S3,32N2,64N2`, `androidboot.*`, `loop.max_part=7`, `gpt=1`, `firmware_class.path=...`, `loop...`, `sec_debug` и т.д. Для mainline-ядра эти параметры в основном не нужны; `console=tty0` и `ignore_loglevel` на месте. `bootopt` парсится не mainline-ядром; v13 доказал, что загрузчик доходит до Image и PSCI SMC работает, поэтому отсутствие `bootopt` не мешает точке входа. Это регрессия относительно v7 на случай, если понадобится поведение загрузчика/ATF, но не очевидная причина падения до `start_kernel`. При необходимости полный cmdline можно вернуть отдельным тестом (но это изменит базу v12).
2. **FDT в `x0` читается до `start_kernel`.** В Linux 6.18.9 `__pi_early_map_kernel` (`arch/arm64/kernel/pi/map_kernel.c`) вызывает `map_fdt(fdt)`, `fdt_path_offset(fdt_mapped, "/chosen")` и `init_feature_override(...)` ещё до `__primary_switched/start_kernel`. Если загрузчик передаёт в `x0` не указатель на DTB (0, ATAG, неверный адрес) или DTB невалиден/не помещается в отображённую область, сбой может произойти **до** точки v14. Это отдельно проверяется кандидатом `pre-B-early-map-kernel` / `v15-B-primary-switched`. Офлайн проверить фактическое значение `x0` от загрузчика нельзя.
3. **`setup_arch` error-loop.** При невалидном/нечитаемом FDT `early_init_dt_scan` возвращает 0, и ядро печатает ошибку в printk (консоль ещё не работает) и зацикливается на `0x322dfc` (`yield; b .`) — снаружи это выглядит как молчаливое зависание до watchdog ~60 с. Точка `v15-A-setup-fdt-ok` (`0x322e04`) специально проверяет success-ветку и отличает этот случай.
4. **Конфигурация ядра (config-v7, соответствует v7–v14 по коду).** `CONFIG_ARM64_4K_PAGES=y`, `VA_BITS=52`, `PA_BITS=52`, `PGTABLE_LEVELS=5`, `CONFIG_ARM64_LPA2=y`, `RANDOMIZE_BASE=n`, `RELOCATABLE=n`, `KALLSYMS=n`, `DEBUG_INFO_NONE`, `EFI=n`, `ACPI` выкл., `PSTORE_RAM=y`, `DRM_SIMPLEDRM=y`, `FRAMEBUFFER_CONSOLE=y`. На Cortex-A53 (ARMv8.0, без LPA2) код `early_map_kernel` должен откатиться на 48-bit VA/4 уровня (`!cpu_has_lpa2()` -> `va_bits=VA_BITS_MIN`, `root_level++`), это стандартный upstream fallback; но это дополнительная сложность ранней карты, которую проверяют точки branch B.
5. **Потенциальные зоны сбоя после `start_kernel`**: `setup_arch` (DT/FDT, memblock/paging_init, PSCI, smp_init_cpus), `console_init`/simplefb, далее initcalls/initramfs/exec `/init`. Для них подготовлены `v15-A`…`v18-A`.
6. **Наблюдение `PreLoader чаще в Диспетчере устройств`** для v13 согласуется с тем, что PSCI reset исполняется очень рано и сбрасывает SoC в PreLoader; это не подтверждает, что оригинальный `primary_entry` или `start_kernel` исполняются (v13 их обходил). v14 нужен именно чтобы отделить это.

---

## 5. Содержимое каталога и кандидаты

Дерево `/root/cheip-os/out/smt220-research/mainline/`:

```
README-RU.md                 этот отчёт
checkpoints.json             таблица точек/смещений/смысла в машинночитаемом виде
base/                        исходники для воспроизводимой сборки (v12 Image.gz, initramfs-v9, DTB v8, config-v7)
tools/patch_bootimg.py       патчер+упаковщик boot.img/tar/README; --self-test
tools/audit_v14.py           аудит v14 и упаковки; пишет audit/v14-audit.{txt,json}
tools/analyze_image.py       статический анализ Image (ветки, ADRP+ADD xrefs строк, поиск start_kernel/setup_arch/error loop)
audit/v14-audit.txt|json     результаты аудита исходного v14
audit/image-analysis.json    результаты анализа v12 Image
audit/checkpoints-disasm.txt дизассемблер ключевых участков
candidates/                  все кандидаты (boot-*.img, smt220-mainline-test-*.tar, Image-*, README-*.txt)
```

### 5.1. Кандидаты (все НЕ прошиты, требуют Odin AP-only)

| Кандидат | Offset | Назначение | Tar SHA-256 | Boot.img SHA-256 |
|---|---:|---|---|---|
| `v14-fixed` | `0x320644` | Исправленный v14 (тот же, что в `out/smt220-mainline`) | `6e8e81b5db2ab8b1d487c641b4cef3384a1e4019b05d4e89285cb1cadfbc2fa2` | `459b73f87f655d73d608d28c75071bb6283766cf76453ce20ec52c7d14a62ca4` |
| `v15-A-setup-fdt-ok` | `0x322e04` | Ветка A: success `early_init_dt_scan` | `46a049a204e53b6f718a01858ddb0bdbc2c4b5dbc1ce5821435da69878a0bc31` | `0b0a0f4bda9f01631d8e4dd83600c642a6321812a3149b7b614231e1954b3190` |
| `v16-A-setup-arch-done` | `0x320658` | Ветка A: возврат из `setup_arch` | `1ff84f577f925075e88b2893d988f0558a91ea60434a879e391f36ac5a7a1759` | `e21d72598b0f64eb6a47a46b96c238c16a11afe7c1d3da9af22304b9b68b8554` |
| `v17-A-console-init-done` | `0x3209d8` | Ветка A: после `console_init` | `7621b32e685ef98276102dba3410b3317e810e8396f086ead4dc3da6ac6f0df5` | `6785839703e3574baeddcfb6e963a2a47b2fc2ad762eedcb392efadcd0fcbb15` |
| `v18-A-pre-exec-init` | `0x26a4fc` | Ветка A: перед `run_init_process("/init")` | `c535337a299b9260e5cce9212b6585d2ec72a9d59504548d3fe46f5826c87e05` | `fa8094d3786eb4e49d746bc1c4bfc170ed04e975623ce5334a2623112df4bda8` |
| `pre-B-primary-entry` | `0x31a088` | Ветка B: вход в `primary_entry` | `7097b0bb6c4e6a46f5c8cb10ca83b87d169aacba4391e3c0ea565b69cc8e0758` | `a1e6d5dd941f4252682123bcf2829a98559444dfd923436e36dbd72ea1e7b76e` |
| `pre-B-primary-switch` | `0x31a5d8` | Ветка B: `__primary_switch` до `__enable_mmu` | `a0c297e3f150be6f7979322fbf6bb53f89f28d5f1643ae286d5fd5e30a211481` | `7235f3b60a6ba26e51932d1ad2f3866d575eefb5a7fd82a69a93d112c6be70eb` |
| `pre-B-early-map-kernel` | `0x324994` | Ветка B: вход в `__pi_early_map_kernel` | `b507a92eef12a027b1bfa06e01b61d9486c8a50c346dd4c8c301108019d31865` | `f11e7cfff0261f540c5bdc3926a41b5b868c14ed5a8ae80625633aee29db3b1d` |
| `v15-B-primary-switched` | `0x326cf0` | Ветка B: `__primary_switched` (после MMU/map_kernel) | `7367efccf9e1c58b5506dd5d803743cdd2461ab8e1124aeaa139bfc2e41169e0` | `124ece306e0cae5fc38aedea561951ff69dcee4fe4ed29b916b82cf39663ce9d` |
| `v16-B-start-kernel-entry` | `0x3205f0` | Ветка B: вход `start_kernel` | `82f319d85e65c9ac0ce31b8e0ac9d69aaa1f884abbd847f37a6b9e7b1c361770` | `4ad10d2a415091d25c0fc13cad09d17bcc7d126d354639f34435ced52e001941` |

Каждый кандидат имеет `README-<name>.txt` с описанием, offset, ожидаемым поведением и хэшами; `boot-<name>.img` — для проверки заголовка/аудита, `smt220-mainline-test-<name>.tar` — то, что кладётся в Odin AP. Внутри `candidates/` также лежат `Image-<name>` и `kernel-Image-<name>.gz` для офлайн-аудита.

**Порядок использования:** прошить `out/smt220-mainline/smt220-mainline-test-v14.tar` (исправленный v14). По результату выбрать ветку A или B и прошивать соответствующие кандидаты **по одному**, после каждого — восстанавливать alpha `smt220-alpha/smt220-alpha-pstore-read2.tar`.

### 5.2. Как собрать новый кандидат

```bash
cd /root/cheip-os/out/smt220-research/mainline
python3 tools/patch_bootimg.py --self-test
python3 tools/patch_bootimg.py --offset 0x<file_offset> --name <name> --description "<смысл точки>"
```

Скрипт проверяет:
- базовые SHA-256 (`kernel-Image-v12.gz`, `initramfs-v9.cpio.gz`, `smt220-test-v8.dtb`);
- 4-байтное выравнивание offset и границы Image;
- что после патча изменились только байты внутри 32-байтного окна;
- корректность собранного boot.img (header, адреса, cmdline, payloads, big-endian DTBO, padding до 32 MiB) и tar (один `boot.img`, совпадает с boot.img);
- печатает sha256 всех артефактов и пишет README кандидата.

`--self-test` пересобирает boot из v12 без патча и сверяет байт-в-байт с `/root/cheip-smt220/boot-v12.img` (проверено: совпадение, sha `730ebf85...`).

---

## 6. Что остаётся непроверенным (нужен Odin)

- Фактический результат исправленного v14 и всех кандидатов на SM-T220 (тайминг сброса/частота PreLoader) — **не проверялись**.
- Поведение PSCI `SYSTEM_RESET` через `smc #0` на более поздних стадиях (после включения MMU/смены EL/в `start_kernel`) — офлайн не проверить; если SMC вернёт управление, WFI-цикл даст ложный «медленный» результат.
- Реальное значение `x0` (указатель FDT) от загрузчика и корректность его разбора в `early_map_kernel`.
- Работа simplefb/`console_init`/tty0/fbcon (чёрный экран не означает отсутствие загрузки; pstore/ramoops ненадёжен).
- Полнота DTB для MT6765 (PSCI, CPU nodes, reserved-memory, simplefb), работа драйверов после `setup_arch` и пользовательский `/init`.
- Отсутствие тестов на звук/тач и т.п. — по условию не выполнялись.

---

## 7. Обновление 2026-12-21: восстановление исходников, DRM/KMS и offline-образы v15/v16

Подробный отчёт: **`DRM-BACKPORT-RU.md`** (в этом же каталоге). Кратко:

- Восстановлено дерево `/root/cheip-smt220/src/linux-6.18.9` (Linux 6.18.9 + все 26 патчей mt6765-mainline + board DTS с v8-правками). Baseline собран в `kbuild-6.18.9`: `Image-v15-clean` (4 268 040 байт; от Image-v7 отличается только 48 байтами timestamp/version строк, все checkpoint-адреса совпадают с v12), DTB побайтно равен `smt220-test-v8.dtb`.
- Портированы DRM/KMS-патчи Rabbit R1 (OVL/OVL_2L, RGB-плоскости, RDMA, DSI timings/power, MT6765 DSI PHY), добавлен `CONFIG_DRM_MEDIATEK=y` и новая панель `panel-hx83102e.c` (800×1340, 4 lanes, PLL 260 МГц, init-таблица vendor LCM, reset GPIO45), DTS-узлы dsi/dsi_phy/panel и resets. Всё собирается в `kbuild-6.18.9` без ошибок (лог `restore/build-drm.log`).
- Изменения сохранены патчами: `restore/0001-board-dts-v8-dtb.patch`, `restore/0002-drm-dts-backport.patch`; список патчей `restore/patches-applied.txt`; результаты сверки `restore/verify-results.txt`; baseline-снимки `restore/baseline-files/`.
- Собраны и упакованы offline-кандидаты (big-endian DTBO, boot v2, tar USTAR, initramfs-v9):
  - `v15-clean` (чистый baseline): tar sha256 `b05b75a2f03b48a5547dfe3ba43e56cf3e98cd561b2e37417a638f31214836bd`
  - `v16-drm` (DRM/KMS + панель): tar sha256 `b98925477dc666b8429a677c47de659112e4739ae44a9df86fbb11c582476cdd`
  Оба лежат в `/root/cheip-smt220/` и скопированы в share `/root/cheip-os/out/smt220-mainline/` с README и sha256sums (`README-V15-CLEAN.txt`, `README-V16-DRM.txt`).
- Ограничения v16: DSV 6.0 В / MT6370 BLED подсветка ещё не описаны в DTS, pinctrl reset GPIO45 не добавлен, панель и DRM на железе не проверялись; образы не прошивались. Откат — alpha `smt220-alpha/smt220-alpha-pstore-read2.tar`.

---

## 8. Обновление 2026-12-21 (v17-drm-panel): MT6370 DSV/BLED, подсветка и питание панели

Подробный отчёт: **`PANEL-BACKLIGHT-RU.md`**; дополнение в **`DRM-BACKPORT-RU.md` §6**.

- Включены `CONFIG_I2C_MT65XX`, `CONFIG_MFD_MT6370`, `CONFIG_REGULATOR`, `CONFIG_REGULATOR_MT6370`, `CONFIG_BACKLIGHT_CLASS_DEVICE`, `CONFIG_BACKLIGHT_MT6370` (конфиг `restore/config-v17-drm`); board DTS получил MT6370 на I2C5 (GPIO48/49, IRQ GPIO3), DSV± 6.0 В (`dsvpos`/`dsvneg`), BLED-подсветку (`mt6370_backlight`, chan 0x0e, OVP 29 В, OCP 1.5 А, max 1501), pinctrl `lcm-reset-pins` (GPIO45) и `panel@0` supplies/backlight.
- `panel-hx83102e.c` включает/выключает DSV 6.0 В, выполняет vendor reset/init, DCS 0x51=0xFFF, disable/unprepare; backlight через `drm_panel_of_backlight`. Внешний PWM GPIO43 stock не задействован (внутренний DIM2 MT6370), MT6357/DSI I/O регуляторы не описаны — см. ограничения в `PANEL-BACKLIGHT-RU.md`.
- Инкрементальный патч `restore/0003-v17-mt6370-panel-power.patch`; сборка RC=0 (`restore/build-v17.log`), проверка `restore/verify-v17.txt`.
- Собран и упакован `v17-drm-panel`: tar sha256 `aa0a7e57c21c60316eeead50c083d7f3cc61ba40af0243440dd4b40c6aa38943`, boot sha256 `349409982e106634ad986d79cf98740b724a92d68d314257acaa933212aab478`; сохранён в `/root/cheip-smt220/` и share `/root/cheip-os/out/smt220-mainline/` (`README-V17-DRM-PANEL.txt`, `sha256sums-v17-drm-panel.txt`). v15-clean/v16-drm не перезаписаны.
- Ничего не прошивалось; на железе v17 не проверялся.

---

## 9. Переориентация на ядро 7.3.5 (Omamobile/Rabbit R1): `smt220-7.3.5-test1.tar`

Подробный отчёт: **`7.3.5-BUILD-RU.md`**.

- Клонировано проверенное дерево `rlf3iii/android-kernel-mt6765-rabbitr1`, ветка `gta7litewifi-as-tested`, коммит `4736e31b1fb712f8486a85a1bcd069be74f603e1` (Linux `7.3.5-android17-0-r1-itskenny0+`) в `/root/cheip-smt220/kernel-7.3.5`; сборка out-of-tree в `/root/cheip-smt220/kbuild-7.3.5` с `LLVM=1` (clang 19.1.7 + LLD 19.1.7), конфиг `rabbit_r1_defconfig` + `omamobile/omamobile/device/gta7litewifi/kernel.config` (merge_config + olddefconfig). Сборка `Image.gz` + `mediatek/mt6765-samsung-gta7litewifi.dtb` прошла RC=0 (`restore/build-7.3.5.log`).
- Учтены рекомендации Omamobile (`REPORT-RU.md`, `DELTA-v17.md`): P0 `clk_ignore_unused` (без него виснет на 1.1 с на «Disabling unused clocks») и `mem_sleep_default=s2idle` включены в cmdline; `bootopt=64S3,32N2,64N2 console=tty0` сохранены; добавлен `ignore_loglevel`. `recovery_dtbo` пустой (`recovery_dtbo_size=0`), DT table big-endian в `dtb`-поле, page 2048 — подтверждено в собранном образе. P1-элементы (`v18-recommended.fragment`, написанный под 6.18.9) отдельно не доливались, т.к. проверенный 7.3.5 `kernel.config` уже содержит MMC/MTK_MMC/eMMC mode-2 pinctrl в DTS, USB NCM/MUSB PIO-only, MT6357 regulators/keys/rtc/auxadc, MT6370 MFD/regulator/backlight/charger/adc/tcpc, SPI/IIO/touch/sensors и DRM Mediatek/панель.
- Упакован offline-образ `smt220-7.3.5-test1.tar` (USTAR, boot v2 page 2048, kernel Image.gz + DT table 64058 байт, пустой recovery_dtbo, initramfs-v9.cpio.gz):
  - tar sha256 `509047957742185a896b7d1c66132613663f69f17f120ac1f724569088c79064`
  - boot sha256 `8b9ab9c8b187b548347fdd3b5095c57b8d06fe00593320861c51398c6a875d6c`
  - Image sha256 `786a37b6bff28b39685fa7633a436985957a9d914f653dd786131bb2f3e6af16`
  - DTB sha256 `65e4bb3c3f9efc5aaae914863361da40926a1f3d18bf2d57465f759344b5e0e8`
  Сохранён в `/root/cheip-smt220/` и share `/root/cheip-os/out/smt220-mainline/` (`README-7.3.5-TEST1.txt`, `sha256sums-7.3.5-test1.txt`).
- Ничего не прошивалось; на планшете образ не проверялся. После теста — вернуть alpha `smt220-alpha/smt220-alpha-pstore-read2.tar`.

### 9.1. Результат test1 и следующий шаг: `smt220-7.3.5-test2-recovery.tar`

- Пользователь сообщил: test1, прошитый в `boot`, дал чёрный экран с подсветкой ~2–3 мин, ПК не увидел USB, затем MT65xx PreLoader с ошибкой драйвера/сбросом и возврат на press power. Это не доказывает раннюю смерть ядра (экран мог не подняться, UART нет).
- **Главный подозреваемый:** неверный раздел. По `NOTES` Omamobile их ядро запускается из `recovery`; на `boot` LK применяет stock dtbo и возможен bootloop. Вторично: stock dtbo/оверлей, отсутствие их userspace/watchdog-feeder, watchdog-сброс в late init.
- Подготовлен офлайн `smt220-7.3.5-test2-recovery.tar` (и `recovery-7.3.5-test2.img`): то же ядро/DTB/initramfs, но tar содержит **`recovery.img`** (boot не затрагивается), cmdline 313 байт с `gta7memlog gta7memlog.autoreboot=30 gta7_reboot.next=boot` и раскладкой ramoops `0x47c90000+0xe0000` (record `0x20000`, console `0x40000`, pmsg `0x10000`, ftrace 0; console `0x47d20000`, pmsg/gt7memlog `0x47d60000`), совпадающей с alpha-pstore-read2. `gta7memlog` пишет ранний лог, `gta7_reboot.next=boot` возвращает LK в boot (alpha) после сброса.
- **Важно:** прошивка recovery не переключает LK в режим recovery (LK повторяет mode из `para`); переключить штатным способом (как для TWRP/stock recovery). Если ядро умрёт до `gta7_reboot_init`, LK может остаться в recovery — тогда Download mode и alpha-pstore-read2/TWRP/stock/full stock Odin.
- Читать pstore после возврата в alpha-pstore-read2: `console-ramoops-0`, `pmsg-ramoops-0`, `dmesg-ramoops-0` (см. `7.3.5-BUILD-RU.md` §5). Ничего не прошивалось; test2 на устройстве не проверялся.
  - tar sha256 `62260da3d3cebea6ecc520d1576bc3f47776f8a0a0d888d6b311a4e33c517986`
  - recovery.img sha256 `b910777068f99b7c0a4abc3e49a6f8d26a06a63929868197129727ce0a7d39d8`
  - Share: `/root/cheip-os/out/smt220-mainline/` (`smt220-7.3.5-test2-recovery.tar`, `README-7.3.5-TEST2-RECOVERY.txt`, `sha256sums-7.3.5-test2-recovery.txt`).

### 9.2. Результат test2 (pstore) и `smt220-7.3.5-test3-recovery.tar`

- Разбор pstore: **`pstore/ANALYSIS-RU.md`** (бинарники `console-ramoops-recovery-test2.bin`, `pmsg-ramoops-recovery-test2.bin`). 7.3.5-лог в кольце: offsets 34055..97368, один `Booting Linux`, в конце `reboot: Restarting system` на 10.663802; всё после — stale alpha 4.19.
- Ядро 7.3.5 дошло до userspace (`Run /init as init process`), запускался наш initramfs-v9 (не alpha); через ~8 с он сделал plain reboot, `gta7_reboot.next=boot` вернул в alpha. Паники/Oops/WARN нет. `clk: Not disabling unused clocks` сработал, ALSA card есть.
- Блокер дисплея: `mt6370 5-0034: error -ETIMEDOUT: Failed to check vendor info` (-110); далее `-EBUSY` на `subpmic_pmu@34` — LK применил stock dtbo[0] к реальному i2c5 (добавляет узел на 0x34 и, по NOTES, 3.4 МГц). Нет MT6370 → нет DSV/backlight → панель hx83102 ждёт avdd/avee → DSI/DRM не собираются. `panel<->dsi dependency cycle` и `phy-supply failed` (dev_dbg опционального регулятора) безвредны; atag lcmname `nt35695B...` mainline-драйвер не использует.
- Исправления test3: метка реального i2c5 → `i2c5_bus`, в `lk-dtbo-sink` добавлена ловушка `i2c5: i2c5-sink` (fdtoverlay-симуляция: overlay &i2c5 уходит в sink, реальный i2c5 остаётся 100 кГц + `pmic@34`); i2c5 100 кГц push-pull; MT6370 IRQ GPIO11→GPIO3 (stock alpha) + pinctrl GPIO3/41; другие board DTS обновлены. Патч: `restore/test3-dts.patch`.
- Initramfs test3: `initramfs-debug-test3.cpio.gz` на базе alpha stage1 (busybox/musl/configfs/unudhcpd) + watchdog-feeder + `telnetd -b 172.16.42.1:23 -l /bin/sh`; монтирует alpha rootfs `/dev/mmcblk0p51` и делает switch_root (должны подняться dropbear/sshd и usbnet 172.16.42.1). Cmdline 348 байт: без `gta7memlog.autoreboot`, с `rd.info pmos_root=/dev/mmcblk0p51 pmos_boot=/dev/mmcblk0p51`, `gta7_reboot.next=boot` сохранён.
- Вход после прошивки recovery test3: SSH `root@172.16.42.1` (пароль фактической alpha / ключ; в rootfs.img.gz хэш отличается от 1234) либо запасной `telnet 172.16.42.1` порт 23 (без пароля, только USB) из initramfs. Возврат: `reboot` → LK boot → alpha.
- test3 офлайн проверен (tar/recovery.img, header v2, пустой recovery_dtbo, DT table 64569, fdtoverlay-симуляция, initramfs/rootfs), на устройстве **не проверялся**.
  - tar sha256 `d669208b7ba3d497cbcc8ee12cf54f3b4df140787d9f3acf56542c4188da7ffb`
  - recovery.img sha256 `ebfef3adf66c97c3578756b072ff68bad61061ddde9b3fb5c728fe45a60e4b99`
  - initramfs sha256 `45b5ffd8e140ccc66c275751d8c4f6d759f824af8aaba19ca24baedb65bf9e99`
  - DTB sha256 `a79011c9ec49efdb80d5bcb173a71de39669d223fb9576762fdae9f38755bc07`
  - Share: `/root/cheip-os/out/smt220-mainline/` (`smt220-7.3.5-test3-recovery.tar`, `README-7.3.5-TEST3-RECOVERY.txt`, `sha256sums-7.3.5-test3-recovery.txt`).

### 9.3. Результат test3 (pstore/цикл alpha) и `smt220-7.3.5-test4-recovery.tar`

- `pstore/console-ramoops-recovery-test3.bin` (sha256 `1886b25a...`) — лог **alpha 4.19**, не 7.3.5: `EXT4-fs (mmcblk0p51): couldn't mount RDWR because of unsupported optional features (10000)` → `switch_root` exit_code 256 → `Kernel panic - not syncing: Attempted to kill init task group!`. В суперблоке `ro_compat` появился бит 0x10000 `RO_COMPAT_ORPHAN_PRESENT`: 7.3.5 ext4 выставляет его на rw-монтировании rootfs с orphan_file и снимает только при чистом unmount; test3 был сброшен watchdog'ом без unmount, после чего alpha 4.19 не может смонтировать rootfs rw и уходит в цикл. `clk: Disabling unused clocks` на фото — из alpha 4.19 (в test3 recovery.img `clk_ignore_unused` есть).
- Аварийный сброс test3 7.3.5: watchdog-feeder (subshell sh) убивался `kill -9 $(pidof sh)` перед switch_root, а OpenRC watchdog.start стартует поздно (mtk-wdt 31 с). Кривая картинка: test3 использовал liansi variant вместо реального `hx83102e_gx_hsd_incell_vdo`.
- Восстановление alpha rootfs: 7.3.5-initramfs test4, команда `/fix-alpha-fs` (rw mount + чистый umount снимает orphan_present).
- test4 (`smt220-7.3.5-test4-recovery.tar`): новый panel variant `samsung,gta7lite-hx83102e-gx-hsd` (vendor init 48 записей, 800x1340, 86667 кГц, H 12/20/20, V 4/32/212), initramfs по умолчанию **без switch_root/X/OpenRC** (стабильный USB debug), dropbear SSH + telnetd, RNDIS-first, watchdog-feeder сохраняется, `/fix-alpha-fs`, `clk_ignore_unused` в cmdline и `/chosen/bootargs`. Подробно: `7.3.5-BUILD-RU.md` §7, `PANEL-HX83102E-GX-HSD-RU.md`.
- Вход: SSH `root@172.16.42.1` (alpha-пароль/ключ `anton@archlinux`) или `telnet 172.16.42.1` (23, без пароля, USB). Возврат: `reboot`; при проблеме rootfs — `/fix-alpha-fs`. test4 на устройстве **не проверялся**.
  - tar sha256 `526a3be3e684d662ee7280a6b3373024c6f56891a9a02459f8ff4d5a53e4acb3`
  - recovery.img sha256 `a04ec2abe13dfed2ca30aadd52a61f5c60308b57a1b193f214e20a9990dd2328`
  - initramfs sha256 `c68e7e2cfac3b9aee198ad6b7cf7b1f49548a65c951e1e91e781abc9356d3399`
  - DTB sha256 `099c87537342d7ae91076601eaa3ca344858927f2d7fd5bd42e20d8809c36748`
  - Share: `/root/cheip-os/out/smt220-mainline/` (`smt220-7.3.5-test4-recovery.tar`, `recovery-7.3.5-test4.img`, `smt220-test-7.3.5-test4.dtb`, `README-7.3.5-TEST4-RECOVERY.txt`, `sha256sums-7.3.5-test4-recovery.txt`).

### 9.4. test4: спам watchdog и `smt220-7.3.5-test5-recovery.tar`

- test4 загрузился до initramfs/udev/USB gadget/unudhcpd, но экран заполнился `watchdog: watchdog0: watchdog did not stop!`, SSH не отвечал. Причина: feeder `printf "1" > /dev/watchdog` в цикле открывал/закрывал fd каждые 2 с; `mtk-wdt` с `WDIOF_MAGICCLOSE`, `watchdog_release()` без 'V' печатает `pr_crit` на каждом close (`watchdog_dev.c:963`) → flood консоли/торможение init.
- test5 (только ramdisk/recovery.img; ядро/DTB как test4): feeder один раз открывает `/dev/watchdog0` (`exec 3>"$w"`) и держит fd, пишет `'1' >&3` без закрытия; dropbear стартует первым в `init_2nd.sh` до setup_udev/USB (лог `/tmp/dropbear.log`), telnetd сразу после start_unudhcpd и до stay-блока; RNDIS-first, `/fix-alpha-fs`, `clk_ignore_unused` сохранены.
- Хэши: tar `3794ad7c39726372dabec52fbadcc5257e77b71c5a729f84ff2fa81dd6031eaf`, recovery `79da722d680be25aa478c9db326d78bf475e8e7fdb69891d28475ce331a64da1`, initramfs `d825c49791400f93f83ead277743ef28542e94c203a59f88fd9555f3c438a3df`.
- Share: `/root/cheip-os/out/smt220-mainline/` (`smt220-7.3.5-test5-recovery.tar`, `recovery-7.3.5-test5.img`, `README-7.3.5-TEST5-RECOVERY.txt`, `sha256sums-7.3.5-test5-recovery.txt`). Вход: SSH `root@172.16.42.1` (alpha-пароль/ключ), fallback `telnet 172.16.42.1` (23, USB); при проблеме alpha rootfs — `/fix-alpha-fs`; возврат `reboot`. test5 на устройстве не проверялся.

### 9.5. test5: зависание на USB setup и `smt220-7.3.5-test6-recovery.tar`

- test5: watchdog-спама нет, но система стоит на `[pmOS-rd] Setup usb network`; Windows не биндит драйвер USB-устройства. Причина-кандидат: синхронный alpha `setup_usb_network` (configfs/mkdir/UDC bind) блокирует init, telnetd стартует после него, а RNDIS не имеет Microsoft OS descriptors.
- test6 (только ramdisk): dropbear/telnetd(0.0.0.0:23)/watchdog-feeder(один fd)/udev и USB-setup запускаются сразу и независимо (USB-скрипт и udev в фоне); USB-скрипт логирует `SMT220-USB [t] STEP ...` в kmsg/консоль, каждый шаг в `timeout`, UDC bind в дочернем процессе, добавлены OS descriptors (`use=1`, `b_vendor_code=0xcd`, `qw_sign=MSFT100`, symlink `os_desc/c.1 -> configs/c.1`), RNDIS-first; каждые ~10 с печатается `SMT220-STATUS [t] udc=[..] g1UDC=[..] funcs=[..] net=[..] last=[..]`.
- Хэши: tar `3c0bde184f7926717d4fb10df86f42e17fda7972dc06ab9a74958d41cc7dcf18`, recovery `7dc90abca077ab02e35550cf1be7f557b54b9046df44a6f28116e36728742175`, initramfs `da79b1fffd00f685a5933f6c7906af0a21cd7a4bad3d4762c1c292dc91fa0b14`.
- Share: `/root/cheip-os/out/smt220-mainline/` (`smt220-7.3.5-test6-recovery.tar`, `recovery-7.3.5-test6.img`, `README-7.3.5-TEST6-RECOVERY.txt`, `sha256sums-7.3.5-test6-recovery.txt`). Вход при успешном USB: SSH `root@172.16.42.1` (alpha-пароль/ключ) или telnet 23; возврат `reboot`; при проблеме rootfs — `/fix-alpha-fs`. На устройстве test6 не проверялся.

### 9.6. test6 `rc=1` и `smt220-7.3.5-test7-recovery.tar`

- Причина `rc=1` в test6: в `usb_gadget_setup_debug.sh` перепутаны аргументы `step()` (`desc/to`) и вызовы `step 5 "desc" ...`; busybox `timeout` получал имя шага как длительность и падал, ни одна команда не выполнялась (`g1`, `strings/0x409`, `functions/*` не создавались). Это не timeout/EEXIST/EINVAL configfs.
- test7 (только initramfs/recovery): исправлен `step()`, добавлены `STEP err: ...` (stderr/errno каждого шага), проверка `mountpoint -q /sys/kernel/config` и mount configfs, идемпотентные `ensure_dir`/`ensure_link` с переиспользованием существующих g1/strings/configs/functions, очистка непустого `g1/UDC` перед перенастройкой, `ls -la` каталогов и значений после шагов, выбор только `usb0/rndis0/ncm0`; сохранены RNDIS-first + OS descriptors, ранние dropbear/telnetd(`0.0.0.0:23`)/watchdog-feeder(один fd), фоновый USB-скрипт и статус раз в ~10 с (`udc/g1UDC/funcs/net/procs/last`).
- Хэши: tar `39d4763afa5de328d2d7e89f7a45ba023283cd7ffd48e0006fef3b9439303aac`, recovery `6e3aa4d86efe9a8710e391ad6a97ee301182aadd24569cbbae7de9652bba0409`, initramfs `2db4330de3b59d0355ec2c13ae9e337c70d68e984e8883244c4d223597bfb47b`.
- Share: `/root/cheip-os/out/smt220-mainline/` (`smt220-7.3.5-test7-recovery.tar`, `recovery-7.3.5-test7.img`, `README-7.3.5-TEST7-RECOVERY.txt`, `sha256sums-7.3.5-test7-recovery.txt`). На устройстве test7 не проверялся.

### 9.7. test7: причина отсутствия `USB\MS_COMP_RNDIS` и `smt220-7.3.5-test8-recovery.tar`

- test7 поднял RNDIS на планшете, но Windows видел устройство с кодом 28 без Compatible ID `USB\MS_COMP_RNDIS`. Причина: в 7.3.5 `rndis_ext_compat_id[16]` нулевой и заполняется только через configfs `functions/rndis.usb0/os_desc/interface.rndis/compatible_id` и `sub_compatible_id`, которые в test7 не писались. Дополнительно: в mainline 7.3.5 control interface RNDIS жёстко CDC `02/02/FF`, IAD default `02/06/00`, а configfs `class/subclass/protocol` меняют только IAD (f_rndis.c:684-686); в alpha 4.19 vendor оба были `E0/01/03`. Штатный путь Windows в mainline — MS OS descriptors с `RNDIS`/`5162001`.
- test8 (только initramfs/recovery): правильные MS OS descriptors (`use=1`, `b_vendor_code=0xcd`, `qw_sign=MSFT100`, `cd g1 && ln -s configs/c.1 os_desc/c.1` с проверкой `readlink -f`, `compatible_id=RNDIS`, `sub_compatible_id=5162001`); gadget как alpha (`rndis.usb0`, `ifname=usb0`, `0x1d6b:0x0104`, `Samsung`, `Samsung Galaxy Tab A7 Lite`, `postmarketOS`, `USB network`); сохранены трассировка/таймауты/ранние dropbear, telnetd(`0.0.0.0:23`), watchdog-feeder, `/stay_initramfs`, `/fix-alpha-fs`, `clk_ignore_unused`; статус из двух строк `SMT220-STATUS` и `SMT220-DESC` (vid/pid/bcdUSB/bcdDevice/ifname/os_desc/compat/sub/link/osls). В Windows ожидается `USB\MS_COMP_RNDIS` в Compatible IDs и установка RNDIS-драйвера.
- Хэши: tar `0c4ba67a2fffd3d906ca4842a54f96616609710aac32eae8a63d28d48373f930`, recovery `aa740c63c4a8486f26bc2a735b39af03345fa4fc37f43778361fae840a23edce`, initramfs `0e399e1c65f5b082d0f37bd79f799beab87305db1252a8994b130511ab3f92ca`. Ядро/DTB как test4.
- Share: `/root/cheip-os/out/smt220-mainline/` (`smt220-7.3.5-test8-recovery.tar`, `recovery-7.3.5-test8.img`, `README-7.3.5-TEST8-RECOVERY.txt`, `sha256sums-7.3.5-test8-recovery.txt`). На устройстве test8 не проверялся.

---

## 10. Обновление 2026-12-22: test9–test11, IRQ 25 и статус тача

**Исторический раздел: статус «тач не запущен/текущий recovery test11» устарел; актуальный результат — §12 (test12, FT8201AB).**

Подробности: `7.3.5-BUILD-RU.md` §12, `/root/cheip-smt220/README-7.3.5-test11-pullup.txt`.

- **test9** (SPI1_B, GPIO4–7) не дал touch-ответа (bitbang 0xFF) и был ошибочно принят за потерю SSH; фактически после ребута root-пароль откатывается к alpha-hash, SSH возвращается после `chpasswd` через telnet 2323. Текущий DTS/образ использует SPI1_A (GPIO25–28).
- **test10** (kernel + DTB + initramfs test8): драйвер Himax получил vendor reset-последовательность, `HX_CHUNK=24` (FIFO ≤32 байт), активный reset GPIO172, debug-логи `knock=`, `post-A5 state=`. Планшет загрузился, SSH/RNDIS работают; touch всё ещё не стартует (`knock=0x26`, `post-A5 state=0x16001610`, `safe mode not entered`, `touch start failed: -5`).
- **test11**: в DTB добавлен `bias-pull-up` на SPI1_A; результат идентичен test10. `vldo28` при probe включён (2.8 В, `1b32=1`, `1b40=1`, `1b42=0xc200`).
- **IRQ 25**: это корректный `mt-eint` hwirq 10 = GPIO10 (EINT10), совпадает с alpha (`int : 0a`); конфликтов и ошибок EINT pinctrl нет. Ошибка `Failed to request resources ... (irq 25)` после диагностических загрузок вызвана тем, что модуль `touch_bb4` запросил GPIO10 как output, а `gpiod_free` в gpiolib не сбрасывает `GPIOD_FLAG_IS_OUT`; `gpiochip_lock_as_irq()` отказывает, пока флаг не сброшен `gpiod_direction_input()`. После сброса через `gpioclear` bind проходит, IRQ 25 регистрируется (`25: mt-eint 10 Edge himax-hx83102e`); на чистой перезагрузке флаг и так сброшен. Изменения DTS/драйвера для IRQ не нужны, новый recovery не требовался.
- **Осталось**: Himax не входит в safe mode после A5. Дополнительные live-тесты (SPI mode 0/3, 1/10 МГц, vendor reset timing, A5 без burst-enable, bitbang и однократные/двухтрансферные чтения) дают мусорные повторяющиеся данные (0x16/0x0b), а не валидные регистры (ожидаются `0x04/0x05` → `0x0C` → ICID `83 10 2E`). При reset low MISO три-стейт (0xFF), при reset high линия реагирует на SPI, но корректного ответа чипа нет; требуется дальнейшая проверка питания/линий/протокола.
- **Артефакты test11** (текущий рабочий recovery, kernel/initramfs как test10):
  - `recovery-7.3.5-test11-pullup.img` sha256 `247a3cee9b3c3bdb07c47d76c80d1de023575759645f76f77032e628f2616c51`
  - `smt220-7.3.5-test11-pullup-recovery.tar` sha256 `e101ffd52c88fc786f83417a8e85381f6de6314e4b2036dfd199f798bd688268`
  - `smt220-test-7.3.5-test11-pullup.dtb` sha256 `b49887da0185d783b421b9553ff0b0354726304a48b1a039562d4c41f0dc3e37`
  - Share: `/root/cheip-os/out/smt220-mainline/` (`README-7.3.5-test11-pullup.txt`, img/tar/dtb, `sha256sums-7.3.5-test11-pullup.txt`).

---

## 11. [ИСПРАВЛЕНО в §12] ошибочная проверка «FocalTech vs Himax» (2026-12-22)

**Внимание: вывод ниже неверен для текущего экземпляра — см. §12.**
Он опирался на alpha-логи другого BOM с `LCM_PANEL:hx83102e_gx_hsd_incell_vdo_swid:0x26`. Подробно: исправленный `FTS-CHECK-RU.md`.

- `himax-uinput.py` в alpha — userspace evdev→uinput прокси `/dev/input/event7` → `/dev/uinput` (создаёт `himax-uinput-touchscreen`), не SPI-драйвер и не FTS. По `/var/log/bringup.log` event7 = `himax-touchscreen`, event9 = `himax-uinput-touchscreen` — это Himax-BOM.
- Alpha dmesg (Himax-BOM): Ilitek (spi1.2), Novatek (spi1.1) и FocalTech `fts_ts` (spi1.3, `focaltech,fts`) падают на probe; Himax (spi1.0) успешно определяет HX83102E (ICID `83,10,2E`), входит в safe mode (status 0x04/0x0C), обновляет FW, включает IRQ. К текущему `ft8201ab_dt_qunchuang_inx` это не относится.
- `focaltech_touch@40` (i2c3) и `cap_touch@38` (i2c0) — только BOM-узлы vendor `ot8.dts`, к SPI-тачу отношения не имеют; NACK i2c3 0x40 ожидаем.
- Ошибочный вывод «переключение на FTS не требуется» отменён в §12: реальный тач текущего экземпляра — FocalTech FT8201AB на SPI1.0.

---

## 12. 2026-12-22: FT8201AB подтверждён и запущен (test12)

Подробно: `7.3.5-BUILD-RU.md` §14, исправленный `FTS-CHECK-RU.md`,
`/root/cheip-os/out/smt220-mainline/README-7.3.5-test12-ft8201ab.txt`.

- **Причина прежней ошибки:** `/tmp/alpha_rootfs.img`/`alpha-dmesg.txt` сняты с другого экземпляра (Himax `hx83102e_gx_hsd`, cmdline `...hx83102e_gx_hsd_incell_vdo_swid:0x26`). На текущем планшете `/proc/cmdline` содержит `LCM_PANEL:ft8201ab_dt_qunchuang_inx_vdo_fhdplus2408_swid:0x20`; vendor LCM использует FocalTech-драйвер `focaltech_touch_ax3565` (`_FT8201AB`, SPI1.0).
- **Живое подтверждение:** minimal SPI probe на `spi1.0` (MODE_0, 6 МГц) читает boot ID `82 01`, загружает `focaltech_ts_fw_inx.bin` (74 516 байт) в PRAM с совпавшим ECC (`241c`), затем A3=`82`, A6=`12`, A8=`da`.
- **Драйвер:** добавлен `drivers/input/touchscreen/focaltech_ft8201ab_spi.c`; `CONFIG_TOUCHSCREEN_FOCALTECH_FT8201AB_SPI=y`, Himax SPI-драйвер отключён. DTS `touchscreen@0`: `compatible = "focaltech,ft8201ab", "focaltech,fts"`, SPI_MODE_0, 6 МГц, reset GPIO172, IRQ GPIO10 falling, firmware `focaltech_ts_fw_inx.bin`. Прошивка добавлена в initramfs (`/usr/lib/firmware/` и `/usr/lib/firmware/postmarketos/`).
- **Результат test12 (прошит в mmcblk0p39, загружен):** `focaltech-ft8201ab spi1.0: FT8201AB ready, firmware 0x12`; `input: FocalTech FT8201AB Touchscreen as .../input2` (`event2`, DIRECT, BTN_TOUCH); `25: ... mt-eint 10 Edge focaltech-ft8201ab`; SSH root:<redacted>, USB RNDIS `usb0` 172.16.42.1, `/stay_initramfs`, `/fix-alpha-fs`, `clk_ignore_unused` работают; звук не затрагивался.
- **Состояние на 2026-12-22:** test12 в recovery; драйвер `focaltech-ft8201ab` up, прошивка `0x12`, input `event2` (`FocalTech FT8201AB Touchscreen`) создан, IRQ 25 (`mt-eint 10 Edge focaltech-ft8201ab`) зарегистрирован. Счётчик IRQ 25 = 0, касаний не было; запись событий остановлена, `/tmp/touch-events.bin` пуст. **Физическая проверка тача отложена** (пользователь далеко от планшета).
- **Как проверить при возвращении:** коснуться экрана; `grep focaltech /proc/interrupts` — счётчик `25:` должен расти; `cat /dev/input/event2 | hexdump -C` или `evtest /dev/input/event2` — должны появляться MT-события с координатами 0..800 / 0..1340. Драйвер, прошивка, IRQ и input-устройство зарегистрированы без ошибок.
- **Артефакты test12:**
  - `recovery-7.3.5-test12-ft8201ab.img` sha256 `c471498701db5281f1c2651e2a3d8d99516de27073719a19e92aa4de7287bcf7`
  - `smt220-7.3.5-test12-ft8201ab-recovery.tar` sha256 `6b9518cfa34d7bd40e6936301612fe183dfc6420af394c48a43ea278cf0a306c`
  - `smt220-test-7.3.5-test12-ft8201ab.dtb` sha256 `e104974dc1ce0b6e21f8f45a911c68535325cbc021352f54c0c1631a335e6fad`
  - `initramfs-debug-test12.cpio.gz` sha256 `2e341163af46e651f0326ee3b56c3dd10f1fc8294986e1e08fe78cef3e1bb6a2`
  - Share: `/root/cheip-os/out/smt220-mainline/` (`README-7.3.5-test12-ft8201ab.txt`, img/tar/dtb, `sha256sums-7.3.5-test12-ft8201ab.txt`).

---

## 13. 2026-12-22: test13 (ключ SSH + root:<redacted> после ребута), Wi-Fi/датчики

Подробно: `7.3.5-BUILD-RU.md` §15–§16; `README-7.3.5-test13-keypass.txt`.

- **test13-keypass:** в initramfs `/root/.ssh/authorized_keys` заменён на ключ VM
  `root@smb-share` (и продублирован в `/etc/dropbear/authorized_keys`); в `/etc/shadow`
  root hash для пароля `<redacted>`. Прошито в `mmcblk0p39`, ребут проверен без telnet:
  `ssh -i /root/.ssh/id_ed25519 -p 2222 root@192.168.1.136` работает, пароль
  `root:<redacted>` тоже работает. Тач-драйвер FT8201AB/IRQ 25/event2 и USB RNDIS сохранены.
  SHA: recovery `d59f53c22dbbeb1dd678e14763aa5e1dc175a4d05ca472033d8a480065bf37e7`,
  tar `fa94c4d64fd2572a079bc96cfbd58ac20dbf25f21404b6070f44a6d00c89d4ca`,
  initramfs test13 `bb89fd96d66ca4e954e98790726727306c4a952f397c46106ddeff400bdc341e`.
- **Wi-Fi gen4m:** драйверы (`MTK_CONNECTIVITY`: WMT/STP, `wmtWifi`, `wlan_drv_gen4m`)
  уже встроены в 7.3.5, но `wlan0` нет из-за отсутствия firmware/config
  (`WMT_SOC.cfg not found`). Из `/root/vendor.img/firmware` извлечены
  `WIFI_RAM_CODE_soc1_0_1_1.bin`, `WMT_SOC.cfg`, `soc1_0_*` и др. и временно
  положены в live `/lib/firmware/postmarketos`. `echo 1 > .../wmt_drv/parameters/launch`
  поднял WMT core (`WMT ready for chip 0x6765`), но включение CONSYS безопасно
  остановилось на `consys_check_bus_ready`: `PROTECTEN=0x00016098/0x00040040`,
  `PROTECT_STA=0x000f7098/0xf1c40044` → `infra bus protection to CONSYS still enabled`.
  USB/SSH не пострадали; `echo 1 > /dev/wmtWifi` не выполнялся.
  **План:** исправить снятие bus-protection для CONN power domain в mainline
  (`clk-mt6765-pg.c`/power-domain), добавить firmware в initramfs, затем включать
  CONSYS только при пользователе рядом (возможен кратковременный сброс USB gadget);
  проверить `wlan0` и NVRAM `/usr/share/wmt-connsys/WIFI`.
- **Батарея/датчики (только чтение):** `mt6357-battery` Charging 89% 4.246 В
  -66…-79 мА 28.5 °C; `mt6370-charger` online/Charging/Fast/Good, TCPM 5 В online;
  IIO `MT6357`, `mt6370-adc`, `auxadc` читаются, термозоны CPU/GPU ~35–36 °C.
  `mc34x9` на spi4.0 не пробуется (`unexpected chip id 0x9f`, ждёт `0xa4`);
  `tsl2540` на i2c1 0x39 — `-ENXIO` (id read). Ничего не менялось.
- **Доступ:** текущий live `root/<redacted>` + ключ; recovery test13 в `mmcblk0p39`;
  звук не затрагивался.

---

## 14. 2026-12-22: test14-gpu — PowerVR GE8320 через drm/imagination + Mesa pvr/Zink + KWin

Подробно: `7.3.5-BUILD-RU.md` §17, `../accel/gpu/INTEGRATION-NOTES-RU.md`,
`README-7.3.5-test14-gpu.txt`, логи `../accel/gpu/test14-logs/`.

- **Ядро test14** (прошито в mmcblk0p39, загружено): 3 патча drm/imagination
  (`d2cc304`, `3b99d338`, `e1f8b60`) + DT `54e1e70` (`img,img-rogue`, 400 МГц MFGPLL,
  power domains a/b); `CONFIG_DRM_POWERVR=m`, vendor DDK/VGEM off; в initramfs
  модули powervr/drm_exec/drm_gpuvm/gpu-sched, firmware
  `powervr/rogue_22.87.104.18_v1.fw`, modprobe `exp_hw_support=1`, фоновый `modprobe`.
  На устройстве: `FT8201AB`/touch, ключ SSH/root:<redacted>, USB RNDIS сохранены;
  `powervr 13000000.gpu: loaded firmware`, `FW v1.1`, `/dev/dri/card1`+`renderD128`
  = powervr, `/dev/dri/card0` = mediatek; `/sys/kernel/debug/dri/{1,128}/name` =
  powervr; за ~35 мин нет GPU fault/reset.
- **Mesa/Zink:** базовые 11 патчей на `01bab930` собирались, но glmark2 падал
  (SIGSEGV в `pvr_rogue_transfer_job_submit` из-за ~389 КБ stack frame на musl
  thread). Взята актуальная ветка `Linux-Mainline-on-MT6765/mesa-pvr-ge8320`
  `tb-x606f/ge8320 @ ab3e69d` (submit в ctx + GE8320 transfer/zink фиксы), собрана
  полная Mesa 27.0.0-devel (pvr + Zink + EGL/GLES/GBM) clang 19 и установлена в
  tmpfs overlay alpha rootfs (p51 не менялся). Для KWin в overlay добавлен
  `breeze-6.8.4-r0.apk` (без него не создавался decoration scene graph context).
- **Проверки:** `vulkaninfo` -> PowerVR Rogue GE8320 (api 1.2.370, Mesa 27.0.0-devel);
  `eglinfo` -> zink Vulkan 1.2 (PowerVR GE8320), GLES 3.1; `vkcube --c 300` под
  `kwin_wayland --drm` -> rc=0; KWin: `Chose /dev/dri/renderD128`, `OpenGL compositing
  successfully initialized`; `glmark2-es2-wayland` -> **94** (Zink/PowerVR) vs **46**
  (llvmpipe). Env: `env-kwin.sh` (KWIN_RENDER_NODES=/dev/dri/renderD128,
  KWIN_DRM_DEVICES=/dev/dri/card0, KWIN_COMPOSE=O2ES, KWIN_DISABLE_VULKAN=1,
  Zink vars, без LIBGL_ALWAYS_SOFTWARE).
- **Полная Plasma Mobile (GPU):** `startplasmamobile` (plasma_session -> kwin_wayland
  --drm + plasmashell) под root в tmpfs overlay (p51 ro, `/run/udev` bind ro,
  `/dev/shm` tmpfs, звуковые демоны замаскированы). KWin держит открытыми
  `/mnt/alpha/dev/dri/renderD128` и `card0`, в maps — `libvulkan_powervr_mesa.so`;
  `supportInformation`: `Compositing Type: OpenGL ES`, renderer
  `zink Vulkan 1.2(PowerVR Rogue GE8320 ...)`, OpenGL ES 3.1 Mesa 27.0.0-devel,
  `Atomic Mode Setting on GPU 0: true`, decoration `org.kde.breeze`.
  Работают: домашний экран, app drawer (Settings/Firefox/Vulkan Cube/Xfce Terminal...),
  `plasma-settings` (Display & Monitor -> Night Light), шторка быстрых настроек;
  ввод проверен через `/dev/uinput` touchscreen; lock screen PIN `<redacted>`.
  Скриншоты — `org.kde.KWin.ScreenShot2` (`/dev/fb0` под DRM master пустой):
  `accel/gpu/test14-logs/plasma-gpu-*.png`.
  `glmark2-es2-wayland` внутри полной Plasma: окно 800x1282, типичные сцены 22–38 FPS,
  **Score 24** (тяжёлые terrain/refract/effect2d 1–8 FPS); standalone KWin 800x600 —
  **94** vs llvmpipe **46** (~2x; с поправкой на пиксели ~2.1x). Длительный glmark2 и
  UI-тесты без GPU fault/reset/timeout в dmesg.
- **Квирки/осталось:** Xwayland падает при старте (4 SIGSEGV) и отключается, Wayland
  работает; splash/portal пишет `Could not create scene graph context`, но shell
  рисует; lock screen после простоя белый (PIN <redacted>), дата 2069, батарея в UI 0%
  (нет powerdevil), звук `No audio device` (замаскирован); DVFS/OPP 500/680 и VCORE
  не реализованы (400 МГц/650 мВ); полная сессия живёт в tmpfs overlay и исчезает
  после ребута; p51 не менялся. Скрипт запуска
  `run-plasma-mobile-gpu-overlay.sh` и bundle в share; live на 19:23 сессия
  запущена, SSH/USB работают, звуковые демоны не запущены.
- **Артефакты test14:** recovery `ad04fdeca196550e1597bc92b4f8b984efae9c25c48ab08a039c129a1d51fe8c`,
  tar `91a93538d49dc7452183288ef4f510efc65e3b549e9bc0f7ba683f22fe3f5a2f`,
  DTB `05ee5afe17e0cc92ce54ad740c5bc77334ae5616d575dec92702c987b6f0a29f`,
  initramfs `1f382e7d9601e9469d4ff39dd0b0c185c83d321723d4ab45370bc0b9571cee0e`,
  overlay bundle `b6430f010ea0f76ed512b7f7a3b2cd9d863640cbda3ee12373c64b126d8e0f38`.
  Share: `/root/cheip-os/out/smt220-mainline/` (+ `README-7.3.5-test14-gpu.txt`,
  `sha256sums-7.3.5-test14-gpu.txt`).

---

## 15. 2026-12-22: test15-dvfs — закрепление в p51, автозапуск, GPU DVFS, Xwayland fix

Подробно: `README-7.3.5-test15-dvfs.txt`, `7.3.5-BUILD-RU.md` §18,
`../accel/gpu/INTEGRATION-NOTES-RU.md`, `../accel/gpu/test14-logs/test15-*`.

- **Закрепление:** p51 (ro для overlay) — добавлены `/opt/powervr-gpu` (bundle
  test15, распакованный root, скрипты, backup p39 test14, rollback.sh, autostart),
  `/etc/local.d/90-powervr-gpu.start` (инертен на alpha 4.19 без драйвера powervr,
  без маркера alpha-autostart) и `/usr/share/wayland-sessions/plasma-mobile-gpu.desktop`;
  системные файлы alpha не перезаписывались. p39 (recovery) — новый initramfs
  test15: `/usr/bin/gpu-plasma-start` (одна команда) и `gpu-plasma-autostart`
  (после modprobe powervr читает `/opt/powervr-gpu/autostart` на p51 и запускает
  Plasma). Несколько ребутов в recovery: автозапуск отработал; откат p51 —
  `/opt/powervr-gpu/rollback.sh`, откат p39 — прошить `recovery-7.3.5-test14-gpu.img`.
- **DVFS:** `drivers/gpu/drm/imagination/pvr_devfreq.c` (OPP + devfreq
  simple_ondemand), board DTS OPP 400/500/680 МГц @ 650/700/800 мВ +
  `dvfsrc-vcore-supply`, `MFG_SEL` с `CLK_SET_RATE_PARENT`. Проверено:
  idle 399999939 Гц -> под glmark2 679999817 Гц -> idle 399999939 Гц;
  userspace 500 -> 499999726, 400 -> 399999939, 680 -> 679999817.
  `glmark2-es2-wayland` в полной Plasma (800x1282): **Score 32** на 680 МГц авто
  (simple_ondemand; 33 forced) против **Score 24** на 400 МГц (test14), +33% (+37.5% forced). Температура GPU ~46 C, без GPU
  fault/reset/watchdog. Голосование `dvfsrc-vcore` (regulator_set_voltage)
  возвращает -ETIMEDOUT (-110): legacy SPM/DVFSRC LEVEL не отвечает (mtk-dvfsrc-devfreq
  на boot тоже -110); после первой ошибки pvr отключает голос и продолжает
  масштабирование частоты, rail vcore 800 мВ. Для полноценного VCORE DVFS нужно
  чинить DVFSRC legacy init/SPM.
- **Xwayland:** причина SIGSEGV — symbol interposition: alpha libGL тянет
  libgallium-26.3.2, и libEGL27 (`driCreateNewScreen3` в `dri2_setup_screen`)
  получает pipe_screen Mesa 26 -> `is_format_supported == NULL`. Исправлено
  обёрткой `/usr/bin/Xwayland` в test15 bundle:
  `LD_PRELOAD=/usr/lib/libgallium-27.0.0-devel.so /usr/bin/Xwayland.real`. Проверено:
  Xwayland.real :0 жив, сокеты X0/X1, в plasma-session.log 0 crash/segfault строк.
- **Live:** полная GPU-сессия Plasma Mobile автозапущена после ребута в recovery,
  p51 ro, SSH/USB `configured`, Xwayland жив, звуковые процессы отсутствуют.
- **Артефакты test15:** recovery `9f07596be414a22a4ecef13266edd084781fe3e4d8d1fcc04667ee14255390c9`,
  tar `11704f64e0c797d6dd2d81287e5a70dd8a3719bbc3561f8148fa823ef9386f30`,
  DTB `417cbb8101b5acfee58b67f67eb1f090261030d8caf067a23610712869d8d1eb`,
  initramfs `cba432041433117a0bc5822ccd04c70794ec1112399eb63f8b8075d3e86f7bca`,
  kernel gz `5714fb6a0e151d3b1d72d6bc86a5fb5524d3bb12aefed1b8ddfdef5bc09ed943`,
  overlay bundle `3d12de9acf69186eab600f5c08cf4a7ca792cb99a36fc014d33c392b9bc035c8`.
  Share: `README-7.3.5-test15-dvfs.txt`, `sha256sums-7.3.5-test15-dvfs.txt` и файлы test15.

---

## 16. 2026-12-22: test17-touch — исправление вертикального сдвига панели/тача

- **Диагностика:** EVIOCGABS event2 — `0..799/0..1339` identity; udev-матрицы нет;
  KWin output DSI-1 `0,0 800x1340`, scale 1, Normal; DRM plane/crtc
  `800x1340+0+0`. Причина — не KWin/libinput, а тайминги панели: текущий LCM
  `ft8201ab_dt_qunchuang_inx_vdo_fhdplus2408` (vendor: V sync/back/front 8/8/248,
  H 6/8/7, PLL 251 → 83.667 МГц), а mainline driver использовал gx_hsd mode
  `vfp=4/vsync=32/vbp=212` (vsync start 1344 вместо 1588 → сдвиг изображения
  вниз ~244 строки, ~3 ряда PIN-клавиатуры).
- **Фикс:** `panel-himax-hx83102.c` mode приведён к vendor FT8201AB:
  `clock 83667, 800/807/813/821, 1340/1588/1596/1604`; DRM state подтверждает
  `"800x1340": 64 83667 800 807 813 821 1340 1588 1596 1604`.
  `LIBINPUT_CALIBRATION_MATRIX` не применялась. Прошит
  `recovery-7.3.5-test17-touch.img` (sha `502efeef...`), p51 не менялся;
  Plasma/Xwayland/SSH/USB/звук работают. Физическая проверка тапа «1»/«2»/«3»
  и PIN `<redacted>` запрошена у пользователя; при остаточном сдвиге — fallback
  udev calibration matrix.

---

## 17. 2026-12-22: XFCE на Xorg modesetting (mainline 7.3.5) — быстрее Plasma Mobile

- **Пользователь подтвердил:** XFCE на mainline 7.3.5 отображается на
  физическом экране, тач точный, субъективный отклик ЛУЧШЕ Plasma Mobile на GPU.
- **Чёрный экран:** `Xorg -extension GLX` + `modesetting` на `/dev/dri/card0`
  (`AccelMethod none`) с аппаратным курсором создавал plane-3 `512x512 AR24`;
  при его включении MediaTek DRM получал `Unsupported OVL mode 0x0`
  (`mt6765_ovl_config`), OVL0 выключался, OVL1/RDMA уходили в underflow
  (`status=0x4015`), Xorg зависал в `drm_crtc_commit_wait`. Рабочая связка:
  `Option "Atomic" "false"` + `Option "SWcursor" "true"` (отдельно `Atomic false`
  не помогал); после неё OVL/RDMA ошибок 0, DRM plane только основной
  `Xorg XR24 800x1340`. `ShadowFB`/`glamor`/Xwayland не понадобились.
- **Тач:** evdev давал `[Xi] Too many valuators reported ... Ignoring event`;
  добавлен ранний `InputClass MatchIsTouchscreen -> Driver "libinput"`.
  Тап точно открывает меню Applications; пользователь подтвердил.
- **Метрики:** idle CPU 0–4%, GPU 400 МГц idle, 39.4/39.4/39.1 °C;
  тап→меню 16.3/18.6/19.3 мс (min/avg/max), закрытие 52.0/52.2/52.4 мс;
  активные тапы (30/3 с): Xorg 37.4%, xfce4-panel 31.8%, xfwm4 6.6%, макс.
  ядро 34% (нет насыщения одного ядра), OVL/RDMA ошибок 0; GLX отключён.
  Сравнение с Plasma: ShowFps 11–12 (просадки до 6), KWin 28% + plasmashell
  17% одного ядра, GPU 400→680 МГц — XFCE быстрее по отклику.
- **PTY:** в chroot не был смонтирован devpts; в стартовый скрипт XFCE
  добавлено идемпотентное `mkdir -p /mnt/alpha/dev/pts` + `mount -t devpts -o
  mode=620,ptmxmode=666 devpts /mnt/alpha/dev/pts` (при отсутствии в
  `/proc/mounts`), проверено `pty.openpty()` от anton.
- **Конфиги:** `05-modesetting.conf` (`Atomic=false`, `SWcursor=true`),
  `05-libinput-touchscreen.conf`, `10-fbdev.conf.disabled`; backup/rollback
  `opt/powervr-gpu/backup/xfce-xorg-overlay/rollback.sh`. В test18 initramfs
  добавлены `/usr/local/share/xfce-mainline/*` и `/usr/bin/start-xfce.sh` —
  теперь XFCE-конфиги и devpts mount переживают ребут recovery; p51 не менялся.

---

## 18. 2026-12-22: test18-wifi — Wi‑Fi/CONSYS на mainline 7.3.5

- **Корень bus-protection:** на чистом recovery-буте CONN power-domain уже
  `on` (состояние загрузчика), поэтому genpd не вызывал `scpsys_power_on()`;
  `INFRA_TOPAXI_PROTECTEN` биты 13/14/16/18 оставались (`0x00016098/0x00040040`),
  `consys_check_bus_ready()` отказывал (-EIO). После `pm_runtime_put_sync()`
  домен стал `off-0`, повторный `scpsys_power_on()` снял биты
  (`0x00000098/0x00000040`), и CONSYS заработал.
- **Патч `test18-wifi.patch`:** (1) `mt6765-pm-domains.h` — у CONN убран
  `MTK_SCPD_KEEP_DEFAULT_OFF`, `scpsys_power_on()` выполняется при probe;
  (2) `wmt_autolaunch.c` — ранний wmt_detect-старт до probe function-драйверов
  не запускает WMT, BT ready-callback не выключает CONSYS до Wi‑Fi;
  (3) `gl_init.c` — в `wlanProbe()` обновляются
  `gConEmiPhyBaseFinal/gConEmiSizeFinal` (иначе `initWlan` снимал 0 до WMT
  probe и `wlanDownloadEMISection` падал).
- **Initramfs test18:** WMT/Wi‑Fi firmware в `/lib/firmware` и
  `/lib/firmware/postmarketos`; NVRAM `/usr/share/wmt-connsys/WIFI` +
  `wmt-nvram-wr.bin`; `/usr/bin/wifi-up.sh` (поднимает wlan0, кормит NVRAM,
  wpa_supplicant по профилю ASUS из p51, udhcpc) запускается из `init_2nd.sh`;
  `/usr/local/share/xfce-mainline` + `/usr/bin/start-xfce.sh`.
- **Проверено после чистого recovery-ребута:** `PROTECTEN=0x98/0x40`,
  `CONSYS-HW-PWR-ON finish(0)`, `wlan0` UP, SSID **ASUS** 5 ГГц WPA2, DHCP
  `192.168.1.123/24`, ping `1.1.1.1` ~74–76 мс; SSH по Wi‑Fi `:22` (root/<redacted>)
  и по USB `:2222` работают, USB `configured`; XFCE запущен через
  `/usr/bin/start-xfce.sh`, OVL/RDMA ошибок 0. Быстрый toggle Wi‑Fi off/on
  сразу после probe даёт timeout повторного CONSYS; helper кормит NVRAM без
  toggle (ассоциация работает).
- **Артефакты test18:** recovery
  `b43d940154a17714b5861292530d41eb829464ba0617a68822f3b7fb7fee0bde`,
  tar `6b75f13cc5726b36a6eeea68835c1ef6362eb7250228b049a2b9e9b3437081f6`,
  Image `9c8b94332bf41690060403a70c61987d78eeb680895245d7f6cdd7f36954ac7b`,
  kernel gz `62f0a1bbe67412b45feb2812d235e636eae8e23726fd1912229fa232741564a8`,
  initramfs `011cb005f3c9fbe7c28038d99c061f0ccaa6a6e40d9f0b6056e411a60f595e1a`.
  Share: `README-7.3.5-test18-wifi.txt`, `sha256sums-7.3.5-test18-wifi.txt`,
  `test18-wifi.patch`, файлы test18.


---

## 19. 2026-12-22: удаление Plasma Mobile с alpha p51 (обратимо)

- **Удалено 162 пакета** Plasma/KDE UI (из 43 regex-пакетов + KDE Frameworks/
  kwin/kscreenlocker/plasma-*/milou/qqc2/xdg-desktop-portal-kde и др.);
  освобождено **~469 МиБ** (`df`: 4 239 616 -> 3 759 296 KiB, ~492 МБ);
  осталось 936 пакетов из 1098. 120 общих/general-пакетов (Qt6, llvm/clang,
  font-noto/hack, xdg portals, fuse3, NetworkManager/VPN/samba/krb5, fprintd/
  feedbackd/gmobile, appstream и др.) закреплены в `/etc/apk/world` и сохранены.
- **Бэкапы:** `/opt/powervr-gpu/backup/plasma-remove-2026-12-22/` на p51 и
  `alpha-plasma-remove-backup-2026-12-22.tar.gz` + `plasma-packages-before-remove.txt`
  + `removed-kde-plasma-packages.txt` + `kept-world-packages.txt` в share.
- **Конфиги:** LightDM уже был `user-session=xfce` / `autologin-session=xfce`
  (`90-gta7lite.conf`, бэкап); `plasma-mobile-gpu.desktop` убран. Recovery:
  `run-plasma-mobile-gpu-overlay.sh` сохранён как `.plasma`, на его месте
  wrapper -> `/opt/powervr-gpu/start-xfce.sh` (overlay + GPU-bundle + devpts +
  Xorg/XFCE); p39 `gpu-plasma-start` теперь запускает XFCE.
- **Проверено без ребута:** XFCE стартует через p51-wrapper, терминал
  работает, тач/libinput устройство на месте, `wifi-up.sh` поднимает wlan0
  (ASUS, ping 1.1.1.1), USB/SSH живы, OVL/RDMA 0. Полный отчёт и точная
  команда `apk add` — `ALPHA-PLASMA-REMOVED-RU.md`.

---

## 20. 2026-12-23: test19 — патчи Omamobile, аудит конфига, HZ/ZRAM/logo off, замеры и медиа

Подробно: `/root/cheip-smt220/README-7.3.5-test19.txt`, серия
`devices/samsung-gta7litewifi/kernel/mainline-7.3.5/patches/test19-*.patch`,
конфиг `configs/config-7.3.5-test19`.

- **Патчи (применены):** microSD CD pull-up (`b422b27`, GPIO1 pull-up; dmesg
  CMD8/CMD55=0); gen4m wake IRQ (`2b99d8e`, WoWLAN-only wake); AF6133E
  (`a7b51fc` + vendor sequence `cb1614d`; DTS magnetometer@c, драйвер);
  **ACCDET не применён** — затрагивает ASoC machine driver/звук, который по
  условию не трогаем; отложен до теста с наушниками.
- **Конфиг:** `HZ 250→1000` (по п.2; аудит §9 советовал 250);
  `ZRAM=y`+`ZSMALLOC=y`+default `lz4` (zstd собран); `ZSWAP=y` (default off,
  фактически не активен; аудит советовал n); `PSI=y` уже был; **`CONFIG_LOGO=n`**
  — Rabbit R1/logo_linux_clut224 в vmlinux отсутствуют, `fbcon_prepare_logo`
  stub DONTSHOW, живой `/proc/config.gz`: `# CONFIG_LOGO is not set`.
- **Обязательный фрагмент аудита §8.1 применён и сверен с живым
  `/proc/config.gz`:** `PREEMPT=y`, `PREEMPT_DYNAMIC=y`, `PREEMPT_LAZY` off;
  `SCHED_CLUSTER=y`, `SCHED_SMT` off; `CPU_IDLE_GOV_TEO=y`, `MENU` off;
  `NUMA` off; `TRANSPARENT_HUGEPAGE_MADVISE=y`; `BT_LE=y`;
  `BLK_DEV_LOOP_MIN_COUNT=8`. Баннер `#15 SMP PREEMPT_DYNAMIC`, dmesg
  `PREEMPT(full)`, `/sys/kernel/debug/sched/preempt` = `(full) lazy` (файл
  read-only; переключение `preempt=lazy/voluntary` на этой сборке требует
  cmdline/ребута `[Н]`). Опциональный §8.2 (deadweight) оставлен на test20.
- **Активация AF6133E:** IIO `iio:device3 name=af6133e`,
  `in_magn_scale=0.0015`, raw X/Y/Z = 605/431/284 (сырые, без калибровки).
  `mc34x9`/`tsl2540` ведут себя как в test18 (chip id 0x9f / -ENXIO).
- **Runtime p51 (с бэкапом/откатом):** `/opt/powervr-gpu/runtime-tune.sh`
  (zram0 1024 MiB lz4, priority 100; schedutil `rate_limit_us=4000`),
  вызов из `start-cheip-gpu.sh`/`start-xfce.sh` и
  `/etc/local.d/95-test19-perf.start`; бэкап
  `/opt/powervr-gpu/backup/test19-2026-12-22/` + `rollback-test19.sh`.
  После загрузки: `/proc/swaps` zram0 1024M active 0 used, comp_algorithm
  `[lz4] zstd`, governor schedutil, rate_limit_us=4000 на 8 CPU. Мелочь:
  повторный вызов в той же загрузке не распознаёт `/mnt/alpha/dev/zram0`
  (пишет «configured» повторно, swap остаётся жив).
- **Загрузка test19 (recovery p39, readback sha совпал):** kernel #15,
  Wi-Fi ASUS wlan0 192.168.1.153 (MAC сменился на 00:08:22:xx:xx:xx),
  ping 1.1.1.1 66–75 ms, SSH Wi-Fi `:22` работает; USB gadget `configured`,
  usb0 172.16.42.1/24, unudhcpd/dropbear запущены (внешний proxy
  `.136:2222` не отдаёт баннер после смены DHCP/MAC); touch FT8201AB
  ready/input2/IRQ25; cheip-shell Skia GPU/PRIME жив, DRM plane
  `allocated by=cheip-shell`; OVL=0, RDMA=0; 2 существующих warning gen4m
  scan/ais, GPU fault/reset нет.
- **Время загрузки test18→test19 (dmesg):** Run /init 1.534→1.440;
  powervr 1.911→1.711; p51 mount 2.188→2.091; USB script done
  2.986→2.985; CONSYS power 3.888→3.863; Wi-Fi success 5.135→5.148;
  NVRAM 8.142→8.157; первый USB status 11.879→11.711. Ранние шаги быстрее
  на 0.09–0.20 с, Wi-Fi/USB без изменений; регрессии нет.
- **RAM/CPU/FPS/бенч:** idle test18 190 MB used/1970 avail/Swap 0 →
  test19 176 MB used/2324 avail/Swap 1024 (0 used; после съёмки и хранения
  сырых кадров 658 МБ: 189 used/1625 avail). CPU: big 2.2 ГГц/little
  1.6 ГГц под нагрузкой, idle 0.64–1.62 ГГц. **FPS cheip GPU (uinput
  top-edge drag, kprobe на завершение pageflip `drm_crtc_send_vblank_event`):
  test18 149 flip/10 s = 14.9 fps → test19 200 flip/10 s = 20.0 fps (+34%),
  CPU 4.91→5.93 с/10 с (33.0→29.6 мс/кадр).** dd 1 GiB zero→/dev/null:
  0.22 s (user 0.00, sys 0.21; ~4.65 GB/с); sysbench/openssl нет, baseline
  для dd не снимался — прирост не заявляется.
- **Медиа-доказательство (реальный scanout):** `/dev/fb0` в KMS оказался
  fbcon-консолью (dmesg), а не зеркалом scanout; использован fallback
  `drmModeGetCRTC` + `drmModeGetFB2` + `PRIME_HANDLE_TO_FD` + mmap (XR24).
  Снято 8 PNG 800x1340 (home, lock, controls compact/expanded, Settings,
  Display & touch, Calculator, Detox) и mp4 16.1 с (161 кадр, 10 fps,
  H.264 yuv420p) с реальным FPS по pageflip (среднее 19.14 за всю запись,
  медиана 20.0 в активной фазе 19–21). Ввод — только uinput (синтетический
  тач), палец/глаза `[Н]`. Пакет: `cheip-os/media/` (копия в
  `smt220-mainline/media/`), сырые кадры оставлены на планшете
  `/tmp/media-video2/frames` (658 МБ).
- **Артефакты test19:** recovery
  `b5a2180ec79b5f9098b1b5958ff8323805c776a92fcca0e0ac6dc1e3451e7d8b`,
  tar `782d220682e1231a6b44a3fe38e85379642729f153d1e82beb509559d1182487`,
  Image `9ed116f51664b53a7b005e433a1f6d2cb42d43a546d08a604c9b6e344e4275b0`,
  kernel.gz `2d9ddede80a22ac54dce2f1b8e0a1913ccb057ad2c46e315511a2a51ad47eb50`,
  dtb `f15ef02521dd536b2406ab5aea32ca16759e170d1419c60a594ca06492b1f1b8`,
  initramfs `6b556ee189ba49da1706e36c33e327742ab4b87efd1f9851e10f28ed719e2e99`.
  Share: `README-7.3.5-test19.txt`, `sha256sums-7.3.5-test19.txt`,
  `test19-*.patch`, `config-7.3.5-test19`, `media/`.
- **Осталось `[Н]`:** физический палец/тач и глаза на экране/отсутствие
  логотипа при загрузке; ACCDET/звук; §8.2 deadweight; переключение
  preempt=... рантайм; TSL2540/MC34X9.


---

## test20 (итог: test20d, ядро #18)

Подробно: `README-7.3.5-test20.txt`, `test20-evidence/`; патчи и
`config-7.3.5-test20d` в `patches/` и share.

- **Ядро:** `7.3.5-android17-0-r1-itskenny0+ #18 SMP PREEMPT_DYNAMIC
  Wed Dec 23 16:44:40 UTC 2026`; конфиг `config-7.3.5-test20d` =
  `config-7.3.5-test19` + `CONFIG_SND_SOC_MT6357_ACCDET=y`.
  **§8.2 deadweight не оставлен:** срез 212 y-опций удалял нужные
  `SND_SOC_AW87390`, `MTK_LVTS_THERMAL`, `COMMON_CLK_MT6765_MIPI*`,
  `PSTORE_BLK`, `MAC80211` и др.; с ним ядро test20 не дошло до init.
  Корректный §8.2-аудит — `[Н]`.
- **Патчи test20:** ACCDET (mt6357-accdet + jack, DTS/MFD/ASoC),
  DVFSRC mt6765 (пропуск idle-проверки; **CURRENT_LEVEL читается из
  битов [29:20], а не [31:16]** — иначе сдвиг one-hot на 4 давал
  невалидный уровень 6; poll_timeout 250 мс), WMT/BT — отложенная на
  5 с регистрация HCI после запуска Wi‑Fi.
- **Initramfs:** ранний overlay `/mnt/alpha` (сначала tmpfs, потом
  mkdir upper/work), авто-копирование UCM2, ACF `aw87390_acf.bin`,
  sleep-hooks. USB-gadget `bcdDevice` зафиксирован `0x0100`:
  причина прежнего `REV_0703` — дефолт configfs
  `get_default_bcdDevice()` = bin2bcd(MAJOR)<<8|bin2bcd(PATCHLEVEL)
  (7.3→0x0703, alpha 4.19→0x0419); теперь Windows hardware ID постоянный
  `USB\VID_1D6B&PID_0104&REV_0100&MI_00`, VID/PID/serial/os_desc
  (`RNDIS`/`5162001`) сохранены. Страховка: нет IPv4 на wlan0 600 с →
  `reboot -f` в alpha.
- **Проверки test20d (p39, readback `9008bbf4...`):** boot/init 1.49 с,
  ALPHA-MOUNT `alpha=yes wpa=yes` 1.54 с; Wi‑Fi ASUS `192.168.1.137`
  (MAC 00:08:22:xx:xx:xx), ping ~73–79 мс, SSH `:22`; USB UDC
  configured, usb0 172.16.42.1, bcdDevice `0x0100` (Windows-прокси
  `.136:2222` ждёт однократной привязки RNDIS к REV_0100). ACCDET:
  Headset Jack input2; короткий тест динамика UCM2: RMS 620.1/пик 1214
  против 0.9–2.9 в тишине (физические наушники `[Н]`). BT: hci0
  `BT function on` на 7.19 с (через ~2 с после Wi‑Fi). Датчики: AF6133E
  raw 609/441/291; MC34X9/TSL2540 без изменений `[Н]`. Тач FT8201AB
  fw 0x12, input3/event3, IRQ25 count 0. DVFSRC: ошибок/таймаутов 0,
  `10012000.dvfsrc:dram` devfreq 2392 МГц, GPU devfreq 400/500/680;
  при 680 МГц `dvfsrc-vcore` 650000→800000 мкВ. s2idle 4/4 (success=4,
  fail=0), Wi‑Fi/SSH/USB живы (известный i2c warning gauge при suspend).
  `preempt` full↔lazy (RC=0), voluntary/none EINVAL. OVL=0, RDMA=0,
  cheip-shell GPU работает, DRM plane `allocated by=cheip-shell`.
- **Артефакты:** recovery `9008bbf4dedd05a1efa0bf2be212db42c16f09d2a1f14f1fa9b1d4a4a8840e8d`,
  tar `ff07fa8c3dec95137ad7e773bec3fba07e83721f0b952d4e51e1806b3a68e665`,
  Image `8738dfb62e6d2782aef290e918b03a20bc4aa5c6abe0dbf8c7fe9620d4bb05d0`,
  kernel.gz `f54dd101c5b546157cb46c0b631de940974dc20bfca9c788f74b6fe357e41852`,
  dtb `3262afb24998a3605e587609f3e143845b17381da3e8996c3320d16116d46d12`,
  initramfs `88c0f2731ca85886cb372083cb1df4c880832538a696a80b808eea28ebd25a11`,
  config `d7741d9f0bb0993d6926acb519b8224abac594e1cd244d8b8525391863038d00`.

---

## test20e (итог): mainline recovery по умолчанию, alpha — ручной фолбэк

Подробно: `README-7.3.5-test20e.txt`, `sha256sums-7.3.5-test20e.txt`.

- **Ядро не менялось:** `7.3.5-android17-0-r1-itskenny0+ #18` (Image
  `8738dfb6...`, DTB `3262afb2...`). Пересобран только recovery с cmdline
  `gta7_reboot.next=recovery` (было `next=boot`); initramfs пересобран из
  `/tmp/t20dird` байт-в-байт (`88c0f273...`, 407 записей, содержимое
  идентично). `recovery-7.3.5-test20e.img` sha256 `b5de1cde...`; отличие
  от test20d только в 209 байтах поля cmdline заголовка.
- **Прошивка:** p39 `dd bs=1M conv=fsync`, readback sha256 совпал
  `b5de1cde...`. Перед ребутом runtime:
  `echo recovery > /sys/module/gta7_reboot/parameters/next` → `recovery`.
- **Реальный ребут:** обычный `reboot` из mainline → вернулся **mainline
  recovery**, не alpha: `uname -r` = `7.3.5-android17-0-r1-itskenny0+`
  (#18), cmdline `gta7_reboot.next=recovery`, sysfs `next=recovery`,
  dmesg `gta7_reboot: reboot-mode word at 0x10e118` (0.235 с). После
  ребута новый DHCP IP **192.168.1.182** (SSH root:<redacted> :22), Wi‑Fi
  `wlan0` up, USB UDC `configured`, usb0 172.16.42.1, cheip-shell PID 664
  (GPU Skia/OpenGL, plane `allocated by = cheip-shell`, OVL/RDMA ошибок
  0), экран включён (brightness 1501). p51 не менялся.
- **Переключение:** mainline→alpha: `echo boot > /sys/module/gta7_reboot/parameters/next; reboot`;
  alpha→mainline: syscall `RESTART2` `"recovery"` — статический бинарник
  `reboot-recovery` (`out/smt220-mainline/reboot-recovery`, исходник
  `reboot-recovery.c`, sha `27728b78...`).
- **Почему ядро не в boot:** штатный `dtbo` — ПОЛНЫЙ вендорный DTB (не
  оверлей); LK при прошивке в boot подменил бы им дерево mainline.
  Поэтому mainline остаётся в recovery p39, а LK теперь по умолчанию
  нацелен на recovery; alpha в boot — ручной фолбэк.
- **Исходники/артефакты:** `make-test20-image.py` обновлён на
  `gta7_reboot.next=recovery`; `make-test20e-recovery.py` — сборщик
  test20e; в share добавлены `recovery-7.3.5-test20e.img`,
  `smt220-7.3.5-test20e-recovery.tar`, `initramfs-debug-test20e.cpio.gz`,
  `reboot-recovery`, `reboot-recovery.c`, `README-7.3.5-test20e.txt`,
  `sha256sums-7.3.5-test20e.txt`.

---

## test21 (итог): встроенный Vcodec, H.264 mainline декодер работает

Подробно: `README-7.3.5-test21.txt`, `vcodec/REPORT-RU.md` §8,
`vcodec/test21/` (логи, md5, chroot-манифест). Ядро #19
`7.3.5-android17-0-r1-itskenny0+`, Image `db3be93c...`, recovery
`44d85c4e...`, tar `4ead5509...`, dtb `154ae5a5...`, config `86b00960...`,
initramfs прежний `88c0f273...`.

- **R1-стек уже был в дереве:** `mtk-ion-compat`, `mtk-vcodec-compat`,
  SMI mt6765 gen2/arbiter, `mt6765_iommu_isr`, узел `vcodec` в dtsi и
  `CONFIG_COMPAT/CMA/DMABUF_HEAPS/MFD_SYSCON/STAGING/MTK_ION_COMPAT/
  MTK_VCODEC_COMPAT` уже были в 7.3.5 и собраны; `/dev/ion` уже создавался.
  `casper-ion` конфликтует по misc-имени `ion`, поэтому использован
  готовый полный R1-стек. Изменения: `&vcodec { status="okay"; }` в board
  DTS и CMA 32->64 МБ (`CmaTotal=65536 kB`).
- **Прошивка/загрузка:** p39 `dd`, readback `44d85c4e...`; обычный `reboot`
  остался в mainline (`uname` #19, cmdline `gta7_reboot.next=recovery`,
  `next=recovery`), новый IP **192.168.1.227** (SSH root:<redacted>), Wi‑Fi/USB/
  cheip-shell PID 664 живы, экран включался. `/dev/Vcodec` 10:262,
  `/dev/ion` 10:259, драйвер `17020000.video-codec -> mtk-vcodec-compat`,
  `/dev/dma_heap/{mtk_mm,mtk_mm-uncached,...}`, runtime `suspended` после
  тестов; новых ошибок IOMMU/SMI/vcodec нет.
- **32-битный chroot `/tmp/android`** (RAM, ~12 МБ): vendor 32-bit libs из
  `/root/vendor.img` + system libs Android 12.1 из phhusson
  treble_experimentations v416
  `system-squeak-arm32_binder64-ab-vanilla.img.xz` (SDK32/armeabi-v7a;
  linker/libc/libm/libdl/libdl_android из runtime APEX; libbase, libc++,
  libcutils, libhidlbase, libion, liblog, libunwindstack, libutils,
  ld-android и зависимости из /system/lib). Тесты TCL `vdtest`/`vdpipe`/
  `liblogshim.so`. Проприетарные ELF в share не копировались; локальный
  архив `/tmp/android_chroot.tar.gz` sha `f1280f3a...`, рецепт
  `vcodec/test21/make_chroot.py`.
- **H.264:** `vdpipe` 320x240 — 20/20 bit-exact (md5
  `5c6035b7087e3e7d5bdca5d52edd254c`), 306.8 fps; 720p 120 кадров —
  md5 hw = sw = `d8741b9385f835799ed59371e97985ae`, 0 ошибок, 133.1 fps
  в `/dev/null` (~65% одного ядра CPU, 0.90 с), 55.5 fps через md5sum pipe
  (~100% ядра включая md5sum). `vdtest` на 320x240 даёт MC-ошибки в логе
  vendor-библиотеки, но `vdpipe` на том же стеке bit-exact. После тестов
  runtime `suspended`, новых kernel-ошибок нет.
- **Осталось `[Н]`:** 1080p, HEVC, энкодер, Codec2 HAL, mpv-пайплайн;
  chroot в RAM (после ребута пропадает — перенести на p51/раздел с
  бэкапом или распаковывать архив на старте).

---

## Датчики mainline (2026-12-24): разбор TSL2540/MC3419 → LIS2DW12 + MN29005

Подробно: `../sensors/mainline/REPORT-RU.md`.

- **Найдено без прошивки/ребута (read-only):** TSL2540 на i2c1 0x39 отсутствует
  (`-ENXIO`, NACK). Реальный ALS — **Uascent MN29005** на i2c1 **0x49**
  (ID reg 0x03 = 0x88), в SCP sensorlist `als=mn29005`. Реальный акселерометр
  по SCP — **ST `lis2doc`** (SPI reg 0x0F = 0x44, совместим с **LIS2DW12**);
  `mc34x9` читал чужой протокол/регистр 0x18 и получал 0x9f. AF6133E (i2c1 0x0c)
  подтверждён, не менялся.
- **Локально подготовлено/собрано (НЕ прошивалось):** DTS `st,lis2dw12` +
  `uascent,mn29005@49`; новый минимальный драйвер `drivers/iio/light/mn29005.c`;
  в конфиге включены `CONFIG_IIO_ST_ACCEL_3AXIS`, `CONFIG_IIO_ST_ACCEL_SPI_3AXIS`,
  `CONFIG_MN29005`; сборка RC=0, артефакты и патчи в
  `../sensors/mainline/{build,patches}/`.
- **Статус:** готово к прошивке/тесту после ребута
  (`recovery-7.3.5-test22-sensors.img`, sha `03a3e3e2...`), но **не прошивалось**;
  планшет, p51, звук, BT, `up_param` не трогались.
- **Осталось `[Н]`:** работа драйверов на железе, калибровка/люксы MN29005
  (в драйвере `scale=1`, raw), ориентация LIS2DW12.

---

## Bluetooth mainline (2026-12-24): BlueZ 5.88, HCI/MGMT и сканирование

Подробно и логи: `../bluetooth/mainline-userspace/` (`logs/`, `scripts/`).
Ядро/загрузчик/prod-разделы не менялись (test21 #19, без ребута); p51
правился обратимо и снова смонтирован `ro`.

- **Причина «0 контроллеров»:** драйвер `btmtk_wmt` при включении читает
  ROM-адрес MediaTek CONSYS `00:00:46:76:63:01`, ставит
  `HCI_QUIRK_INVALID_BDADDR` и оставляет `hci0` в `HCI_UNCONFIGURED`.
  Штатный `bluetoothd` видит только сконфигурированные контроллеры
  (`READ_INDEX_LIST`), поэтому без записи адреса из userspace адаптер не
  появляется. Kernel MGMT `SET_PUBLIC_ADDRESS` (0x0039) задаёт
  `hdev->public_addr`, после чего `set_bdaddr` (`btmtk_wmt` vendor cmd
  `0xfc1a`) прошивает адрес и контроллер уходит в обычный init.
- **BlueZ уже был в alpha rootfs:** `bluez 5.88-r0`, `dbus`, плагины
  Bluetooth в alpha; `apk` ничего не устанавливал. В Alpine-пакете
  `bluez` нет `btmgmt`/`hciconfig`/`hcitool`, поэтому адрес задаётся
  маленьким скриптом `bt-public-addr.py` через MGMT control socket
  (`AF_BLUETOOTH/HCI_CHANNEL_CONTROL`; из Python — через `ctypes`, т.к.
  CPython отвечает `bind(): wrong format` на `sockaddr_hci`).
- **Адрес:** стабильный локально-администрируемый unicast `02:B3:89:0C:08:6A`
  = SHA-256(`cheip-bt-addr:` + `/etc/machine-id`), первый октет `0x02`.
  Заводской `BT_Addr` из NVRAM не извлекался `[Н]`; выбранный адрес
  штатно принимается HCI/BlueZ. После старта: `bluetoothctl list/show` —
  `Controller 02:B3:89:0C:08:6A BlueZ 5.88 [default]`, `Powered: yes`,
  `PowerState: on`; raw HCI `Read Local Version`/`Read BD_ADDR` status=0
  (BD_ADDR `02:B3:89:0C:08:6A`), `rfkill` hci0 soft=0/hard=0/state=1.
- **Сканирование:** 15 с `scan on` — найдено 5 устройств: `MeshCore-Alpha
  Pocket`, `MeshCore-6C6CFDF2` (LE random, Nordic UART), `FC-8F-90-19-A4-DC`
  (LE+BREDR), `Телевизор в гостиной`, `Android TV` (BREDR). У всех в `info`
  `Paired/Bonded/Connected: no`; сопряжение/подключение не выполнялось
  (физическое сопряжение с телефоном — `[Н]`). В логе BlueZ ожидаемое
  `bnep_init: kernel lacks bnep-protocol support` (PAN недоступен,
  сканирование/BLE/BREDR не блокирует) и `broken local ext features page 2`
  (quirk драйвера).
- **Персистентность (p51, backup + rollback):** добавлены
  `/opt/bluetooth/{bt-public-addr.py,start-bt.sh,rollback.sh,README.txt}`;
  в конец `/opt/powervr-gpu/start-cheip-gpu.sh` — фоновый вызов
  `start-bt.sh`. Оригинал сохранён в
  `/opt/powervr-gpu/backup/bluetooth-2026-12-24/start-cheip-gpu.sh.orig`
  (sha256 `20e5f7c7...`, patched `f89a2490...`). `start-bt.sh` поднимает
  D-Bus (чистит stale pid/socket), ждёт `hci0`, задаёт адрес, запускает
  `bluetoothd`, делает `rfkill unblock bluetooth` и `power on`.
  `rollback.sh` восстанавливает оригинал, удаляет `/opt/bluetooth` и
  возвращает p51 в `ro`. Проверка скрипта вживую: после остановки ручных
  D-Bus/bluetoothd он поднял их (PID 26806/26809), контроллер снова был
  `Powered: yes`. Автозапуск именно после ребута проверен в test22
  (см. раздел «test22» в конце).
  Данные сопряжений в `/var/lib/bluetooth` живут в tmpfs-overlay и после
  ребута теряются (пока не переносились на p51).
- **Регрессии:** uptime 11 ч 15 мин без ребута; Wi‑Fi `wlan0`
  192.168.1.227, SSH/USB `configured`/usb0 172.16.42.1 живы; cheip-shell
  PID 664, DRM plane-0 `allocated by = cheip-shell`, OVL/RDMA ошибок 0;
  brightness 1501, `bl_power=0`, `fb_blank=0`. Звук, `up_param`, alpha и
  ядро не трогались.

---

## test22 (итог): датчики LIS2DW12 + MN29005 и автозапуск Bluetooth после ребута

Подробно: `../sensors/mainline/REPORT-RU.md` §8,
`../bluetooth/mainline-userspace/logs/11-reboot-test22-bt.txt`,
`../../smt220-mainline/README-7.3.5-test22.txt`. Ядро #20
`7.3.5-android17-0-r1-itskenny0+`, recovery
`recovery-7.3.5-test22-sensors.img` sha256 `03a3e3e2...`.

- **Прошивка/загрузка:** текущий p39 (test21 `44d85c4e...`) сохранён в
  `out/smt220-mainline/recovery-7.3.5-test21.img`; test22 записан в p39
  `dd bs=1M conv=fsync`, readback первых 32 МиБ совпал `03a3e3e2...`,
  обычный `reboot` вернулся в mainline recovery test22: `uname` #20,
  cmdline `gta7_reboot.next=recovery`, `next=recovery`; новый DHCP IP
  **192.168.1.153** (SSH root:<redacted>:22).
- **Базовое состояние:** `wlan0` 192.168.1.153 (SSID ASUS, WPA connected),
  `usb0` 172.16.42.1, UDC `configured`, SSH живой; cheip-shell PID 658,
  DRM plane-0 `allocated by = cheip-shell`, OVL/RDMA ошибок 0;
  `brightness=1496/1501`, `bl_power=0`, `fb_blank=0`; p51 `ro`, звук/
  `up_param`/alpha не трогались.
- **Датчики:** `iio:device0` `lis2dw12` (spi4.0, `st-accel-spi`,
  scale `0.009571`, sampling_frequency 1 Гц) — 5 замеров X/Y около 0,
  Z 1007..1017 LSB ≈ 9.64..9.73 м/с² (**≈0.99 g**), планшет лежит
  плашмя; `iio:device4` `mn29005` (i2c1 0x49, driver `mn29005`,
  `in_illuminance_scale=1.0`) — raw 39..66 в замерах (сырые отсчёты, не
  люксы). Ошибок probe в dmesg нет (только dummy-regulator/`no
  spi_device_id` для прочих ST-совместимых и отсутствие узла 1-0039).
  Реакция на свет/движение, калибровка MN29005 и ориентация LIS2DW12 —
  `[Н]`.
- **BT автозапуск после ребута:** хук `start-cheip-gpu.sh` поднял
  `start-bt.sh`: D-Bus PID 718, `bluetoothd` PID 740; ранние 2 попытки
  MGMT-записи до готовности hci0 дали traceback `OSError [Errno 0]`, затем
  `SET_PUBLIC_ADDRESS 02:B3:89:0C:08:6A status=0x00`, `rc=0 attempts=2`.
  `bluetoothctl show`: `Powered: yes`, `PowerState: on`; rfkill hci0
  unblocked/state=1; скан 10 с нашёл 7 устройств; Wi‑Fi/SSH после скана
  живы (ping шлюза 0% loss). Pairing-данные в tmpfs-overlay (после ребута
  теряются); физическое сопряжение — `[Н]`.

## test23 (#21): удалённый probe камер (2026-12-24)

- Прошит `recovery-7.3.5-test23-camera.img` (`c36698b8…`, откат test22
  `03a3e3e2…`) в p39, readback совпал; после `reboot` загружен mainline #21,
  новый IP **192.168.1.199** (Wi‑Fi ASUS, SSH живой).
- Проба одного слота за раз через `gta7-camera-probe` (`power_state`),
  watchdog: `mtk-wdt` 31 с (уже active) + `softdog` 90 с; зависаний нет,
  после пробы `power_state=off`. Лог: `camera/remote-probe/probe-run2.log`.
- **Задняя (cam0, i2c2):** ACK `0x31`, ID raw `0x8054` → **GC8054** (HLT/CXT);
  также ACK `0x0c` (AF). **Фронтальная (cam1, i2c4):** ACK `0x37`, ID raw
  `0x02e0` → **GC02M1 (SUB CXT)**. S5K4H7/HI846/OV02B10/SC800CS не отвечают.
- После пробы: `cheip-shell` PID 663, `wlan0` up, USB configured,
  `brightness=1496`, `bl_power=0`, `fb_blank=0`, OVL/RDMA ошибок нет,
  `power_state=off`; p51 `ro`, звук/up_param/alpha не трогались.
- Отчёт/патчи: `camera/remote-probe/` (`README-RU.md`, `kernel-camera-probe.patch`),
  `camera/REPORT-RU.md` §9.

---

## test30b (#25): обе камеры, реальный кадр с фронтальной GC02M1 (2026-12-24)

Подробно: `../camera/REPORT-RU.md` §11, `../camera/bringup/README-RU.md`.

- Прошит `recovery-7.3.5-test30b-gc02m1.img` (sha256 `7726f320a75f…`),
  ядро `7.3.5-android17-0-r1-itskenny0+ #25`; откат — `test30-gc02m1`
  (`c18ed00e…`, промежуточный) и `test29-csi1` (`fbabad05…`). После ребута
  Wi‑Fi/SSH/USB/экран/OVL/RDMA/датчики/BT живы, `power_state=off`,
  `cheip-shell` работает, `p51` смонтирован `ro` в `/mnt/alpha-ro`.
- **GC02M1 (фронт, i2c4 0x37, 1 lane)** → CSI0/SENINF1 (port 0) → CAMSV1 →
  `/dev/video0`: драйвер `drivers/media/i2c/gc02m1.c` (`CONFIG_VIDEO_GC02M1=y`),
  1600×1200 SRGGB10; получен **реальный кадр** — потолок с балками и
  светильником: `camera/bringup/frame-front*.raw/png` (штатный и с
  `0xb6=0x02` gain index 2). Тест-паттерн выключен.
- **GC8054 (зад, i2c2 0x31, 4 lane)** → CSI1/SENINF3 (port 1) → CAMSV2
  (`1a051000`) → `/dev/video1`: поток работает, тест-паттерн `0x008c=1`
  цветные полосы; усиление/экспозиция (`0x0202/3`, `0x0204/5`) меняют
  яркость, но кадр остаётся шумом — камера смотрит в тёмную поверхность;
  нужен подъём планшета.
- `mipi_csi0` (CDPHY) работает только в 4D1C; включать `num-lanes=<1>` нельзя
  (seninf probe падает). SENINF включает один lane (`data-lanes=<1>`).
- Helper `gta7-cam-capture` сам находит media-тракт и выбирает `/dev/video0/1`.
- Артефакты и команды: `out/smt220-mainline/README-7.3.5-test30b-gc02m1.txt`,
  `out/smt220-research/camera/bringup/`.


## test31-oc2400 (#25): камеры — поток/AE/unsharp и /opt/camera (2026-12-24)

- Непрерывный поток `stream-cam` (static aarch64): GC8054 3264×2448 — 30.34 fps
  при shutter 2304 (7.08 fps при 10833), GC02M1 1600×1200 — 9.83 fps при
  shutter 4000 и 21.83 fps после AE (shutter 1789). AE на лету на фронте
  сошёлся за 1 шаг, 30 с стабильно (652 кадра, gaps=0, p99≈605–610, без
  ошибок dmesg). Задняя в этой сессии смотрит в тёмную поверхность (кадр
  чёрный); запись регистров/AG проверена. Квирк #25: после потока фронта
  задняя в той же загрузке не даёт кадров до перезагрузки.
- `softisp`: добавлен `unsharp=amount[,radius]`; рекомендован мягкий
  `unsharp=0.45,1.2` (без гало), кропы/метрики в `camera/stream/isp/`.
- Установлено в `/opt/camera` на p51 (бэкап `/opt/powervr-gpu/backup/camera-20261224/`,
  откат `rollback.sh`); p51 снова `ro`; проверены sha256, softisp+unsharp и
  stream-cam из overlay. Из-за orphan inode на p51 `remount,rw` не работал —
  выполнен `e2fsck -fy`, запись через loop-монтирование.
- Подробно: `../camera/REPORT-RU.md` §16, `../camera/bringup/README-RU.md` §16.
- Планшет: IP 192.168.1.107, `power_state=off`, SSH/Wi‑Fi живы; cheip-shell
  остановлен по указанию пользователя, Xorg/XFCE не трогались.
