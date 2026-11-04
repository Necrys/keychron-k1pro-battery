# Keychron K1 Pro battery monitor

Неофициальная прошивка и Windows-tray для отображения заряда батареи
**Keychron K1 Pro ANSI RGB** (`VID 0x3434`, `PID 0x0210`).

Проект нужен потому, что штатно Windows не видит заряд этой клавиатуры, а
Keychron не показывает его ни в Launcher, ни в системе. Единственное, что есть
из коробки — `Fn+B` (анимация на цифровом ряду) и красный low-battery LED.

---

## TL;DR для будущего контекста

- Клавиатура: **K1 Pro ANSI RGB**, PID `0x0210` (не ISO/white — они `0x0211/0x0213/0x0214`).
- Подключение: **Bluetooth Classic HID** (`BTHENUM`), не BLE.
- Штатного battery API нет: модуль **CKBT51** Classic-only, в его HID-дескрипторе
  нет Battery Strength/Power Device; Windows не получает `DEVPKEY_Device_BatteryLevel`.
- Решение: кастомная QMK-прошивка добавляет два канала:
  1. **Raw HID по USB**, команда `0xAC` — точный процент, напряжение, флаги.
  2. **Consumer-page beacon по Bluetooth** — процент в неиспользуемых usage
     `0x0300 + pct` (разряд) / `0x0380 + pct` (зарядка).
- Windows-tray читает оба канала, показывает иконку и шлёт уведомления о низком заряде.
- Прошивка **собрана**, приложение **написано**. На реальной клавиатуре на момент
  последнего обновления README ещё **не прошито/не проверено** — это следующий шаг.
- Прошивка: `flash.ps1`; откат: `flash.ps1 -Rollback` (stock-бинарник в комплекте).

---

## О чём проект

Keychron K1 Pro — QMK/VIA-клавиатура с двумя процессорами:

| Часть | Роль |
|---|---|
| STM32L432 | QMK: матрица, подсветка, USB HID, VIA |
| CKBT51 | весь Bluetooth-стек, включая HID-дескриптор |

QMK не говорит по Bluetooth: он передаёт отчёты в CKBT51 по UART, а модуль
представляется хосту как клавиатура. Батарею измеряет именно модуль
(`ckbt51_read_state_reg(0x05, 0x02)`), а QMK лишь использует результат для
`Fn+B` и low-battery индикации.

Проблема:
- Windows видит Classic HID, а не BLE GATT Battery Service (`0x180F/0x2A19`).
- В HID-дескрипторе CKBT51 нет battery usage.
- В stock-прошивке raw HID команды `0xAA/0xAB` батарею не отдают.
- Keychron Launcher/VIA заряд не показывает.

Поэтому единственный надёжный путь — модифицировать прошивку и читать данные
из неё.

---

## Что сделано

- [x] Разобрана аппаратная/программная архитектура K1 Pro и ограничения CKBT51.
- [x] Собран toolchain под Windows (xPack ARM GCC 13.3.1, GNU Make, QMK CLI).
- [x] Собрана stock-прошивка `keychron/k1_pro/ansi/rgb:via` (проверка сборки).
- [x] Написан QMK-модуль `battery_report.c/.h`:
  - raw HID команда `0xAC` с ответом `0xAC 0x81 ...`;
  - consumer-beacon по Bluetooth с release-отчётом;
  - защита от interleaving: только после 400 мс тишины, не чаще раза в минуту;
  - age/valid-sample/charging флаги.
- [x] Прошивка собрана: `firmware/keychron_k1_pro_ansi_rgb_via_battery.bin`.
- [x] Сохранена официальная stock-прошивка для отката.
- [x] Написано Windows-tray-приложение:
  - чтение raw HID по USB;
  - чтение consumer-beacon по Bluetooth;
  - иконка с процентом/цветом, tooltip, Refresh;
  - уведомления 20%/10%, автозапуск, лог, конфиг;
  - защита от второго экземпляра.
- [x] Написаны `flash.ps1` (+ `-Rollback`) и диагностика `tools/test_battery.py`.
- [x] Патч к Keychron/QMK сохранён как `firmware/k1_pro_battery.patch`.
- [ ] Прошить на реальную клавиатуру.
- [ ] Проверить raw HID по USB.
- [ ] Проверить Bluetooth beacon (типографика → tray).
- [ ] При необходимости поправить протокол/частоты и обновить README.

---

## Текущий статус

На момент последнего обновления README:

- Прошивка собрана без ошибок, размер `53 264` байта (stock — `53 032`).
- Приложение запускается, находит consumer-коллекцию, корректно парсит
  синтетические beacon-отчёты и не падает без raw HID.
- Реальная проверка на железе ещё впереди: нужно войти в DFU, прошить
  `firmware/keychron_k1_pro_ansi_rgb_via_battery.bin`, затем проверить оба канала.

Следующие шаги:
1. `.\flash.ps1` (DFU: Off → USB → Esc → Cable).
2. Переключить клавиатуру на Bluetooth, запустить `app\run.cmd`.
3. Набрать текст — должен прийти beacon.
4. Воткнуть USB-кабель, не меняя режим Bluetooth — `Refresh now` должен дать
   точный процент/напряжение.
5. Если beacon не приходит — смотреть `%LOCALAPPDATA%\KeychronK1ProBattery\app.log`
   и проверить, что Windows отдаёт raw input report consumer-коллекции.

---

## Архитектура

```
┌────────────────────────── keyboard ──────────────────────────┐
│  STM32L432 (QMK)                         CKBT51 (closed)     │
│                                                              │
│  battery_report.c ── raw HID 0xAC ──┐      USB HID           │
│    percent / voltage / flags        │                        │
│                                     └──▶ USB (KEEP_USB_...)  │
│                                                                
│  battery_report.c ── consumer usage ──▶ BT HID report        │
│    0x0300+pct / 0x0380+pct             (Bluetooth Classic)   │
└──────────────────────────────────────────────────────────────┘
             │ raw HID (USB)                  │ consumer (BT)
             ▼                                ▼
        KeychronBattery (Python tray)
          ├── raw HID reader (hidapi)
          ├── BT consumer reader (hidapi)
          ├── tray icon / tooltip
          ├── low-battery notifications
          └── autostart / config / log
```

### Raw HID (USB)

В `via_command_kb` добавлена команда `0xAC`:

```
host -> keyboard: AC 01 00 ... (32 байта)
keyboard -> host: AC 81 01 percent voltage_lo voltage_hi flags transport bt_state 00 age_lo age_hi ... checksum
```

`flags`: bit0 — USB-питание, bit1 — валидный sample, bit2 — пусто, bit3 — критический заряд.
`percent = 0xFF` — sample ещё не было.

Работает, когда переключатель режима стоит на **Bluetooth**, но воткнут USB-кабель:
K1 Pro определяет `KEEP_USB_CONNECTION_IN_BLUETOOTH_MODE`, поэтому USB-интерфейс
остаётся enumerated.

### Bluetooth beacon

`battery_report_task()` после активности и паузы 400 мс отправляет
`bluetooth_send_consumer(0x0300 + percent)`, затем через 20 мс release `0x0000`.
При зарядке база `0x0380`. Это не media-клавиша: Windows usage игнорирует, но
сырой input report видит наше приложение.

Ограничения beacon:
- только после набора текста (в пределах 60 секунд);
- не чаще раза в минуту;
- не во время удержания клавиши;
- при смене процента/charging — внеочередной отчёт.

---

## Структура репозитория

```
firmware/
  keychron_k1_pro_ansi_rgb_via_battery.bin  — кастомная прошивка
  keychron_k1_pro_ansi_rgb_via_stock.bin    — официальная stock для отката
  battery_report.c/.h                        — исходники патча
  k1_pro_battery.patch                       — git-патч к Keychron/qmk_firmware
app/
  keychron_battery.py                        — tray-приложение
  keychron_battery.pyw                       — запуск без консоли
  requirements.txt                           — hidapi, pystray, pillow
  setup.ps1                                  — создать .venv и поставить зависимости
  run.cmd                                    — запустить tray
tools/
  dfu-util.exe                               — статический dfu-util
  test_battery.py                            — диагностика raw HID / beacon
flash.ps1                                    — прошивка / откат
```

SHA256:

```
battery  08B6C560DFDEB0A4C6338B270606217CB4DCA9F4CAB41EC279379D19F6693F80
stock    ADE2E7D40CE5F7D4189798B8C8E6D7612E5135098CAAEA123D42B2C4A7B820DD
```

---

## Быстрый старт

### 1. Прошивка

> Заменяется только STM32-часть (QMK). Модуль CKBT51 и сопряжения не
> затрагиваются. Откат — тем же `dfu-util` со stock-бинарником.

1. Переключатель на боковой панели — в **Off**.
2. Подключить USB-кабель.
3. Зажать **Esc** (или reset-кнопку под пробелом).
4. Удерживая Esc, перевести переключатель в **Cable** — клавиатура войдёт в DFU.
5. Запустить:

```powershell
cd "H:\git\keychron-k1pro-battery"
.\flash.ps1
```

Скрипт ждёт `0483:df11` и прошивает `firmware\keychron_k1_pro_ansi_rgb_via_battery.bin`.

Откат:

```powershell
.\flash.ps1 -Rollback
```

После прошивки — обратно на **Bluetooth** и подключить к ПК.

### 2. Приложение

```powershell
cd "H:\git\keychron-k1pro-battery\app"
.\setup.ps1
.\run.cmd
```

`run.cmd` запускает `keychron_battery.pyw` через локальный `.venv` без окна
консоли. В трее появится иконка батареи. Правый клик:

- **Refresh now** — опросить raw HID (если воткнут кабель); по Bluetooth
  попросит набрать текст, потому что beacon отправляется только при активности.
- **Start with Windows** — автозапуск через `HKCU\...\Run`.
- **Open data folder** — конфиг и лог.
- **Quit**.

Порог уведомлений по умолчанию: 20% и 10% (настраивается в
`%APPDATA%\KeychronK1ProBattery\config.json`).

### 3. Диагностика

```powershell
cd "H:\git\keychron-k1pro-battery\app"
.\.venv\Scripts\python.exe ..\tools\test_battery.py --raw
.\.venv\Scripts\python.exe ..\tools\test_battery.py --listen 30
```

`--raw` опрашивает USB raw HID, `--listen` печатает сырые consumer-отчёты
(наберите текст, чтобы получить beacon).

---

## Почему штатно нельзя

- K1 Pro подключается как **Bluetooth Classic HID**, а не BLE.
- Windows получает заряд только из BLE GATT Battery Service или PnP-свойства,
  которого для Classic HID без battery usage нет.
- В HID-дескрипторе CKBT51 отсутствуют `Battery Strength` (0x06/0x20) и
  `Power Device` (0x84), поэтому даже теоретически нечего читать.
- В stock-прошивке K1 Pro `battery_get_percentage()` используется только для
  `BAT_LVL` (`Fn+B`) и low-battery LED; raw HID команды батарею не отдают.
- Keychron Launcher/VIA не предоставляют battery telemetry для этой модели.

---

## Ограничения

- Процент считается по напряжению (кривая Keychron 3300–3500–4100 мВ), это не
  топливный датчик: возможны несколько процентов дрожания, особенно при
  подсветке/зарядке.
- В режиме переключателя **Cable** прошивка Keychron не измеряет батарею,
  поэтому raw HID вернёт «нет sample». Для точных значений держи режим
  **Bluetooth** и воткнутый кабель.
- Beacon приходит только после набора текста и не чаще раза в минуту — это
  сделано специально, чтобы не будить ПК и не ломать key-repeat.
- Windows не покажет заряд в «Параметры → Bluetooth»: это Classic HID, а не BLE.
  Заряд виден в трее и в уведомлениях.
- Скрипт/приложение не подписываны; SmartScreen может предупреждать.

---

## Сборка прошивки

Патч лежит в `firmware/k1_pro_battery.patch`. Он собран против
[Keychron/qmk_firmware, ветка `bluetooth_playground`](https://github.com/Keychron/qmk_firmware/tree/bluetooth_playground/keyboards/keychron/k1_pro).

Кратко:

```powershell
git clone --depth 1 --branch bluetooth_playground https://github.com/Keychron/qmk_firmware.git
cd qmk_firmware
git submodule update --init lib/chibios lib/chibios-contrib lib/lufa lib/printf
git apply ..\firmware\k1_pro_battery.patch
make keychron/k1_pro/ansi/rgb:via
```

Нужны `arm-none-eabi-gcc` (использовалась 13.3.1), GNU make и Python-зависимости
из `requirements.txt` форка. Готовый бинарник появится в
`.build/keychron_k1_pro_ansi_rgb_via.bin`.

Особенности сборки на Windows:
- Keychron-форк не содержит `bin/qmk`; нужен локальный shim, который выставляет
  `ORIG_CWD`/`PYTHONPATH` и вызывает `qmk.cli`.
- `qmk list-keyboards` на Windows печатает пути с `\`; для make-парсера нужно
  заменить их на `/` (патч в build-инфраструктуре, не в прошивке).
- Нужны сабмодули `lib/chibios`, `lib/chibios-contrib`, `lib/lufa`, `lib/printf`.

---

## Ключевые технические решения и грабли

- **Не использовать стандартный HID battery path** — его нет в CKBT51.
- **Raw HID команда `0xAC`** выбрана сразу после Keychron `0xAA` (BT DFU) и
  `0xAB` (factory test), чтобы не конфликтовать с Launcher/VIA.
- **Beacon через consumer usage**, а не через keyboard/mouse report:
  - keyboard report — сломает ввод;
  - mouse report — двинет курсор;
  - consumer usage > `0x02A0` не назначен и игнорируется Windows.
- **`bluetooth_send_consumer`, а не `ckbt51_send_consumer` напрямую** — иначе
  можно потерять key-repeat (проверено в родственном проекте для K10 Pro).
- **Пауза 400 мс после последнего key event** — чтобы не вклиниваться в поток
  отчётов и не терять нажатия.
- **`KEEP_USB_CONNECTION_IN_BLUETOOTH_MODE`** — благодаря этому raw HID доступен
  по USB, даже когда клавиатура работает по Bluetooth.
- **`battery_task()` меряет только в BT-режиме** — в Cable sample не появится.
- **Процент — оценка по напряжению**, а не gas gauge.
- **Прошивка не трогает CKBT51** — сопряжения и BT-настройки сохраняются.
- **EEPROM/VIA keymap** не должны пострадать (та же раскладка памяти), но на
  всякий случай сделайте экспорт раскладки в Launcher/VIA перед прошивкой.

---

## Лицензия

Прошивка — GPL-2.0-or-later (производная от QMK/Keychron). Приложение — MIT.
Проект не связан с Keychron.
