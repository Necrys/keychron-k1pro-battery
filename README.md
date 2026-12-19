# Keychron K1 Pro battery monitor

Неофициальная QMK-прошивка и Windows-приложение для отображения заряда
батареи **Keychron K1 Pro ANSI RGB** (`VID 0x3434`, `PID 0x0210`).

Штатно Windows не видит заряд этой клавиатуры: она подключается как Bluetooth
Classic HID, а в её HID-дескрипторе нет battery usage. Keychron Launcher/VIA
также не показывают заряд. Проект решает задачу двумя каналами телеметрии:
raw HID по USB и Consumer-page beacon по Bluetooth.

---

## Возможности

- **QMK-модуль `battery_report`**:
  - raw HID-команда `0xAC` возвращает процент, напряжение, флаги, транспорт и
    возраст sample;
  - Consumer-page beacon передаёт процент по Bluetooth в неиспользуемых usage
    `0x0300 + pct` (разряд) / `0x0380 + pct` (зарядка);
  - защита от interleaving и частый отчёт не чаще раза в минуту;
  - не затрагивает CKBT51 и Bluetooth-сопряжения.
- **Native Windows tray на C++ (Win32/GDI)** без Python и сторонних runtime:
  - tray-only: окно скрыто, статус открывается по клику на иконку;
  - иконка с процентом, цветом и индикатором зарядки, tooltip;
  - окно статуса: процент, charging/discharging, USB/BT, напряжение;
  - уведомление о разряде ниже 10% через tray balloon;
  - меню `Refresh now`, `Show/Hide status`, `Start with Windows`,
    `Open log folder`, `Quit`;
  - защита от второго экземпляра, лог в `%LOCALAPPDATA%\KeychronK1ProBattery\native.log`.
- **Python fallback**: tray-приложение и плавающий виджет для систем, где
  native-иконка недоступна.
- **Прошивальщик**:
  - `flash-gui.cmd` — GUI, управляемый только мышью: ждёт DFU в фоне,
    автоматически запускает `dfu-util`, проверяет SHA256, умеет откатывать
    stock-прошивку и открывать Zadig для установки WinUSB;
  - `flash.ps1` — CLI-прошивка и `-Rollback`;
  - `tools/test_battery.py` — диагностика raw HID и Bluetooth beacon.

---

## Как это работает

Keychron K1 Pro — QMK/VIA-клавиатура с двумя процессорами:

| Часть | Роль |
|---|---|
| STM32L432 | QMK: матрица, подсветка, USB HID, VIA |
| CKBT51 | Bluetooth-стек, включая HID-дескриптор |

QMK не работает с Bluetooth напрямую: он передаёт отчёты в CKBT51 по UART, а
модуль представляется хосту как клавиатура. Батарею измеряет CKBT51
(`ckbt51_read_state_reg(0x05, 0x02)`), QMK использует результат для `Fn+B` и
low-battery индикации.

Почему не подходит стандартный путь:

- Windows получает заряд из BLE GATT Battery Service (`0x180F/0x2A19`) или
  PnP-свойства, которого для Classic HID без battery usage нет.
- В HID-дескрипторе CKBT51 отсутствуют `Battery Strength` (`0x06/0x20`) и
  `Power Device` (`0x84`).
- В stock-прошивке raw HID-команды `0xAA/0xAB` батарею не отдают.
- `DEVPKEY_Device_BatteryLevel` для клавиатуры недоступен, Keychron Launcher/VIA
  заряд не показывают.

### Raw HID (USB)

В `via_command_kb` добавлена команда `0xAC`:

```
host -> keyboard: AC 01 00 ... (32 байта)
keyboard -> host: AC 81 01 percent voltage_lo voltage_hi flags transport bt_state 00 age_lo age_hi ... checksum
```

`flags`: bit0 — USB-питание, bit1 — валидный sample, bit2 — пусто,
bit3 — критический заряд. `percent = 0xFF` означает, что sample ещё не было.

USB composite `VID_3434&PID_0210` с raw HID (`usage 0xFF60`) доступен в режиме
переключателя **Cable**. В режиме **Bluetooth** USB composite может не
появиться — это зависит от ревизии и порядка подключения кабеля; live-заряд в
этом режиме приходит через Bluetooth beacon.

`battery_task()` измеряет батарею только в Bluetooth-режиме. Поэтому в Cable
raw HID отдаёт последний Bluetooth sample (процент/напряжение) с возрастом; он
не обновляется, пока клавиатура находится в Cable.

### Bluetooth beacon

`battery_report_task()` после активности и паузы 400 мс отправляет
`bluetooth_send_consumer(0x0300 + percent)`, затем через 20 мс release
`0x0000`. При зарядке используется база `0x0380`. Это не media-клавиша:
Windows такие usage игнорирует, но сырой input report читает наше приложение.

Ограничения beacon:

- отправляется только после набора текста (в пределах 60 секунд);
- не чаще раза в минуту;
- не во время удержания клавиши;
- при смене процента или статуса зарядки отправляется вне очереди.

### Архитектура

```
┌────────────────────────── keyboard ──────────────────────────┐
│  STM32L432 (QMK)                         CKBT51 (closed)     │
│                                                              │
│  battery_report.c ── raw HID 0xAC ──┐      USB HID           │
│    percent / voltage / flags        │                        │
│                                     └──▶ USB                  │
│                                                                
│  battery_report.c ── consumer usage ──▶ BT HID report        │
│    0x0300+pct / 0x0380+pct             (Bluetooth Classic)   │
└──────────────────────────────────────────────────────────────┘
             │ raw HID (USB)                  │ consumer (BT)
             ▼                                ▼
        KeychronBattery
          ├── raw HID reader
          ├── BT consumer reader
          ├── tray icon / tooltip / status window
          ├── low-battery notifications
          └── autostart / log
```

---

## Структура репозитория

```
firmware/
  keychron_k1_pro_ansi_rgb_via_battery.bin  — кастомная прошивка
  keychron_k1_pro_ansi_rgb_via_stock.bin    — официальная stock для отката
  battery_report.c/.h                        — исходники QMK-модуля
  k1_pro_battery.patch                       — git-патч к Keychron/qmk_firmware
native/
  CMakeLists.txt                             — сборка native C++ приложения
  build.ps1                                  — сборка через MSVC/CMake (MinGW fallback)
  install.ps1                                — установка в %LOCALAPPDATA%\Programs и ярлыки
  KeychronBattery.exe                        — готовое native-приложение
  src/main.cpp                               — Win32 tray/окно, меню, уведомления
  src/battery_monitor.cpp/.h                 — потоки raw HID / beacon
  src/hid_device.cpp/.h                      — HID enumeration и протокол
  src/log.cpp/.h                             — файловый лог
app/
  keychron_battery.py                        — Python-tray (fallback/референс)
  battery_widget.pyw                         — плавающий Python-виджет
  requirements.txt                           — hidapi, pystray, pillow
  setup.ps1                                  — создать .venv и поставить зависимости
  run.cmd                                    — запустить Python-tray
tools/
  dfu-util.exe                               — статический dfu-util
  zadig.exe                                  — установщик WinUSB-драйвера для DFU
  test_battery.py                            — диагностика raw HID / beacon
flash_gui.pyw                                — GUI-прошивальщик (Tkinter, только мышь)
flash-gui.cmd                                — двойной клик для запуска GUI
flash.ps1                                    — прошивка / откат из командной строки
```

SHA256 прошивок:

```
battery  08B6C560DFDEB0A4C6338B270606217CB4DCA9F4CAB41EC279379D19F6693F80
stock    ADE2E7D40CE5F7D4189798B8C8E6D7612E5135098CAAEA123D42B2C4A7B820DD
```

---

## Быстрый старт

### 1. Прошивка

> Заменяется только STM32-часть (QMK). Модуль CKBT51 и Bluetooth-сопряжения не
> затрагиваются. Откат — stock-бинарником.

#### Вариант A — мышью, без ввода с клавиатуры (рекомендуется)

Это основной сценарий, если K1 Pro — единственная клавиатура в системе: в DFU
она перестаёт работать как клавиатура, поэтому ввод с неё на ПК невозможен.

1. Запусти `flash-gui.cmd` (или `pyw -3 flash_gui.pyw`).
2. Нажми **Flash custom firmware** (для отката — **Restore stock firmware**).
3. Переведи клавиатуру в DFU:
   - переключатель на боковой панели — **Off**;
   - подключи USB-кабель;
   - зажми **Esc** (или reset-кнопку под пробелом);
   - удерживая Esc, переведи переключатель в **Cable**.
4. GUI сам увидит `0483:df11` и прошьёт. Дождись надписи **Done**.
5. Переключи клавиатуру обратно в **Bluetooth** и подключи к ПК.

GUI пишет лог в `flash_gui.log`. Кнопка **Cancel waiting** отменяет ожидание
DFU. Кнопка **Quit** не закроет окно во время записи.

#### Вариант B — командная строка

1. Переключатель на боковой панели — в **Off**.
2. Подключить USB-кабель.
3. Зажать **Esc** (или reset-кнопку под пробелом).
4. Удерживая Esc, перевести переключатель в **Cable** — клавиатура войдёт в DFU.
5. Запустить:

```powershell
cd "C:\path\to\keychron-k1pro-battery"
.\flash.ps1
```

Скрипт ждёт `0483:df11` и прошивает
`firmware\keychron_k1_pro_ansi_rgb_via_battery.bin`.

Откат:

```powershell
.\flash.ps1 -Rollback
```

После прошивки — обратно на **Bluetooth** и подключить к ПК.

#### Если DFU не открывается (`LIBUSB_ERROR_NOT_SUPPORTED`)

Симптом в `flash_gui.log` / `dfu-util`:

```
Cannot open DFU device 0483:df11 (LIBUSB_ERROR_NOT_SUPPORTED)
No DFU capable USB device available
dfu-util exited with code 74
```

Windows видит STM32 DFU, но текущий драйвер не WinUSB/libusb-совместимый.
Лечение (один раз), только мышью:

1. Оставь клавиатуру в DFU (`Off` → USB → `Esc` → `Cable`).
2. В GUI нажми **Install DFU driver (Zadig)**.
3. В Zadig: **Options → List All Devices**.
4. Выбери **STM32 BOOTLOADER** (или устройство с `0483:DF11`).
5. В поле драйвера выбери **WinUSB (v6.1.7600.16385)** (подойдёт и libusbK).
6. Нажми **Replace Driver** / **Install Driver** и дождись успеха.
7. Закрой Zadig и нажми **Flash custom firmware** снова.

Если после установки драйвера устройство не видно — переподключи USB-кабель и
снова войди в DFU. Если Zadig не может поставить драйвер, запусти его от имени
администратора.

Драйвер меняется только у DFU-устройства `0483:df11`; сама клавиатура
(`VID 0x3434`) и Bluetooth-сопряжения не затрагиваются. После установки WinUSB
DFU будет открываться сразу.

Zadig в комплекте: `tools\zadig.exe`, SHA256
`4ECAA95DF3DA3621486A043AEF8B3050B8BAFE7C901402871E816229EF82039B`.
Альтернатива — установить драйвер через QMK Toolbox.

### 2. Приложение (native C++, основное)

Установка:

```powershell
cd "C:\path\to\keychron-k1pro-battery\native"
.\install.ps1
```

Скрипт копирует приложение в `%LOCALAPPDATA%\Programs\KeychronBattery`, создаёт
ярлыки на рабочем столе и в Start Menu и запускает его. Приложение стартует
**tray-only**: окна нет, есть только иконка в области уведомлений.

- клик по иконке — показать/скрыть окно статуса;
- правый клик — **Refresh now**, **Show/Hide status**, **Start with Windows**,
  **Open log folder**, **Quit**;
- уведомление о разряде — один раз при падении **ниже 10%**, через tray balloon;
- при доступном USB raw HID приложение опрашивает его раз в 5 секунд;
- без USB-канала заряд обновляется через Bluetooth beacon при наборе текста.

Рекомендуется запускать установленную копию из
`%LOCALAPPDATA%\Programs\KeychronBattery`.

Если иконка не видна, открой `^` (overflow) и перетащи её на панель или включи
в **Settings → Personalization → Taskbar → Other system tray icons**. Окно
статуса показывается по клику на иконку; флаг `--show` показывает его сразу
для отладки.

Сборка и установка (Visual Studio 2026 + CMake; MinGW fallback):

```powershell
cd "C:\path\to\keychron-k1pro-battery\native"
.\build.ps1
.\install.ps1
```

### 3. Python fallback и диагностика

```powershell
cd "C:\path\to\keychron-k1pro-battery\app"
.\setup.ps1
.\run.cmd
```

Для плавающего виджета: `app\battery-widget.cmd`.

Диагностика:

```powershell
cd "C:\path\to\keychron-k1pro-battery\app"
.\.venv\Scripts\python.exe ..\tools\test_battery.py --raw
.\.venv\Scripts\python.exe ..\tools\test_battery.py --listen 30
```

`--raw` опрашивает USB raw HID, `--listen` печатает сырые consumer-отчёты
(наберите текст, чтобы получить beacon).

---

## Сборка прошивки

Патч лежит в `firmware/k1_pro_battery.patch`. Он собран против
[Keychron/qmk_firmware, ветка `bluetooth_playground`](https://github.com/Keychron/qmk_firmware/tree/bluetooth_playground/keyboards/keychron/k1_pro).

```powershell
git clone --depth 1 --branch bluetooth_playground https://github.com/Keychron/qmk_firmware.git
cd qmk_firmware
git submodule update --init lib/chibios lib/chibios-contrib lib/lufa lib/printf
git apply ..\firmware\k1_pro_battery.patch
make keychron/k1_pro/ansi/rgb:via
```

Нужны `arm-none-eabi-gcc`, GNU make и Python-зависимости из `requirements.txt`
форка. Готовый бинарник появится в `.build/keychron_k1_pro_ansi_rgb_via.bin`.

Особенности сборки на Windows:

- Keychron-форк не содержит `bin/qmk`; нужен локальный shim, который выставляет
  `ORIG_CWD`/`PYTHONPATH` и вызывает `qmk.cli`.
- `qmk list-keyboards` на Windows печатает пути с `\`; для make-парсера нужно
  заменить их на `/` (патч в build-инфраструктуре, не в прошивке).
- Нужны сабмодули `lib/chibios`, `lib/chibios-contrib`, `lib/lufa`, `lib/printf`.

---

## Ограничения

- Процент считается по напряжению (кривая Keychron 3300–3500–4100 мВ), это не
  топливный датчик: возможны несколько процентов дрожания, особенно при
  подсветке или зарядке.
- В режиме **Cable** прошивка Keychron не измеряет батарею; raw HID может
  вернуть последний Bluetooth sample (он стареет) или «нет sample», если sample
  ещё не было.
- USB raw HID доступен в **Cable**; в Bluetooth-режиме USB composite может не
  появиться. Live-заряд в BT идёт через beacon.
- Beacon приходит только после набора текста и не чаще раза в минуту — чтобы не
  будить ПК и не ломать key-repeat.
- Windows не покажет заряд в «Параметры → Bluetooth»: это Classic HID, а не BLE.
  Заряд виден в трее и в уведомлениях.
- Трей-иконка может оказаться в overflow (`^`). Её нужно перетащить на панель
  или включить в настройках taskbar.
- Скрипт и приложение не подписаны; SmartScreen может предупреждать.

---

## Заметки по реализации

- **Raw HID-команда `0xAC`** выбрана после Keychron `0xAA` (BT DFU) и `0xAB`
  (factory test), чтобы не конфликтовать с Launcher/VIA.
- **Beacon через consumer usage**, а не через keyboard/mouse report:
  keyboard report сломал бы ввод, mouse report двинул бы курсор, а consumer
  usage выше `0x02A0` не назначен и игнорируется Windows.
- **`bluetooth_send_consumer`, а не `ckbt51_send_consumer` напрямую** — чтобы
  не терять key-repeat.
- **Пауза 400 мс после последнего key event** — чтобы не вклиниваться в поток
  отчётов и не терять нажатия.
- **`battery_task()` измеряет батарею только в BT-режиме** — в Cable raw HID
  отдаёт последний BT sample, который стареет.
- **Прошивка с мышью**: GUI запускает `dfu-util` в фоне и ждёт `0483:df11`,
  поэтому ввод с клавиатуры на ПК не нужен.
- **Прошивка не трогает CKBT51** — сопряжения и Bluetooth-настройки сохраняются.
- **EEPROM/VIA keymap** не должны пострадать (та же раскладка памяти), но перед
  прошивкой стоит сделать экспорт раскладки в Launcher/VIA.
- Опциональный патч beacon hysteresis + 5-минутный refresh лежит в ветке
  `beacon-hysteresis` и к main не применён.

---

## Использованные проекты и ссылки

- [Keychron/qmk_firmware](https://github.com/Keychron/qmk_firmware) — форк QMK,
  на ветке `bluetooth_playground` основана прошивка.
- [QMK Firmware](https://github.com/qmk/qmk_firmware) — QMK, raw HID и
  API-модули.
- [QMK ChibiOS](https://github.com/qmk/ChibiOS) и
  [ChibiOS-Contrib](https://github.com/qmk/ChibiOS-Contrib) — RTOS-сабмодули
  QMK.
- [QMK LUFA](https://github.com/qmk/lufa) — USB-стек QMK.
- [xPack ARM GCC](https://github.com/xpack-dev-tools/arm-none-eabi-gcc-xpack) —
  тулчейн для сборки прошивки.
- [dfu-util](https://dfu-util.sourceforge.net/) — прошивка STM32 DFU.
- [Zadig / libwdi](https://github.com/pbatard/libwdi) и
  [zadig.akeo.ie](https://zadig.akeo.ie/) — установка WinUSB-драйвера для DFU.
- [QMK Toolbox](https://github.com/qmk/qmk_toolbox) — альтернативный способ
  установки драйвера DFU.
- [hidapi](https://github.com/libusb/hidapi) — чтение raw HID и consumer
  reports в Python-версии.
- [pystray](https://github.com/moses-palmer/pystray) и
  [Pillow](https://github.com/python-pillow/Pillow) — Python-tray и иконка.

---

## Лицензия

Прошивка — GPL-2.0-or-later (производная от QMK/Keychron). Приложение — MIT.
Проект не связан с Keychron.
