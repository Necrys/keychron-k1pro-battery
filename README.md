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
- Индикатор: **native C++ Win32 app**, **tray-only**, установлен в
  `%LOCALAPPDATA%\Programs\KeychronBattery`; окно скрыто, статус — по клику на
  иконку. Python-tray оставлен как fallback.
- Прошивка **собрана и залита** на реальную K1 Pro ANSI RGB.
- Raw HID и Bluetooth beacon проверены на реальной клавиатуре: приходят
  валидные процент, напряжение, флаги и статус зарядки.
- Native C++ app проверен: трей-иконка зарегистрирована у установленной копии,
  заряд обновляется через raw HID и Bluetooth beacon.
- Причина прежней ошибки `Shell_NotifyIcon` error 5: exe из папки проекта
  запускался под sandbox-контекстом (Low integrity). Установленная копия вне
  sandbox работает с Medium integrity и регистрирует иконку.
- Уведомление о разряде — **ниже 10%**, через tray balloon.
- Опциональный патч beacon hysteresis + 5-минутный refresh — на ветке
  `beacon-hysteresis`, к main/прошивке не применён.
- Прошивка: `flash-gui.cmd` (мышью, рекомендуется) или `flash.ps1` (CLI);
  откат: кнопка **Restore stock firmware** в GUI или `flash.ps1 -Rollback`.
- GUI прошивальщика ждёт DFU в фоне и запускает `dfu-util` сам, поэтому ввод
  с клавиатуры на ПК не нужен — это важно, когда K1 Pro единственная клавиатура.
- Если `dfu-util` пишет `LIBUSB_ERROR_NOT_SUPPORTED` — это драйвер Windows.
  Один раз установить WinUSB через `tools\zadig.exe` (кнопка в GUI), затем
  повторить прошивку.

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
- [x] Написано Python-tray-приложение (оставлено как fallback/референс):
  - чтение raw HID по USB;
  - чтение consumer-beacon по Bluetooth;
  - иконка с процентом/цветом, tooltip, Refresh;
  - уведомления 20%/10%, автозапуск, лог, конфиг;
  - защита от второго экземпляра.
- [x] Написано **нативное Windows-приложение на C++** (`native/`, Win32/GDI):
  - без Python и сторонних runtime;
  - tray-only: окно скрыто по умолчанию, иконка живёт в области уведомлений;
  - по клику на иконку показывается окно статуса (процент/зарядка/источник);
  - чтение raw HID по USB и Bluetooth consumer beacon;
  - уведомление о разряде **ниже 10%** через tray balloon;
  - меню Refresh/Show status/Start with Windows/Open log/Quit;
  - сборка CMake + VS 2026 (MinGW fallback), установка `native/install.ps1`.
- [x] Native C++ app установлен в `%LOCALAPPDATA%\Programs\KeychronBattery`,
  трей-иконка зарегистрирована, окно скрыто, beacon приходит.
- [x] Найдена причина прежней ошибки `Shell_NotifyIcon` error 5: exe запускался
  из папки проекта под sandbox-контекстом (Low integrity). Установленная копия
  вне sandbox работает с Medium integrity и регистрирует иконку.
- [x] Патч beacon hysteresis + 5-минутный refresh сохранён на ветке
  `beacon-hysteresis` (не применён к main).
- [x] Написаны `flash.ps1` (+ `-Rollback`) и диагностика `tools/test_battery.py`.
- [x] Сделан GUI-прошивальщик `flash_gui.pyw` + `flash-gui.cmd`:
  - запуск двойным кликом, управление только мышью;
  - фоновое ожидание `0483:df11`, автопрошивка;
  - кнопка отката на stock, проверка SHA256, лог `flash_gui.log`.
- [x] Диагностирована ошибка `LIBUSB_ERROR_NOT_SUPPORTED` при первой прошивке:
  Windows находит `0483:df11`, но текущий драйвер не WinUSB/libusb. В `tools/`
  добавлен **Zadig**, в GUI — кнопка установки WinUSB-драйвера.
- [x] Патч к Keychron/QMK сохранён как `firmware/k1_pro_battery.patch`.
- [x] Прошивка залита на реальную клавиатуру через `flash-gui.cmd`.
- [x] Raw HID по USB проверен: приходят процент, напряжение, `charging=true`.
- [x] Bluetooth beacon проверен: приходит после набора, процент и статус
  зарядки корректны.
- [x] Трей-иконка зарегистрирована у установленной копии (`Tray icon registered`);
  окно по умолчанию скрыто, статус показывается по клику на иконку.
- [x] Native C++ raw HID проверен в **Cable**: процент, напряжение,
  `charging=true`, `transport=1` (USB). В Cable sample — последний из BT
  и стареет (см. ниже).
- [x] Проверено уведомление при разряде ниже 10% (ручной тест пройден).
- [x] Проверен автозапуск из установленной копии: запись в `HKCU\...\Run`
  указывает на установленный exe, приложение стартует при входе в Windows.
- [x] Кривая процента/пороги проверены: подстройка не потребовалась, заряд
  отображается корректно.

---

## Текущий статус

На момент последнего обновления README:

- Прошивка залита, клавиатура работает, DFU больше не нужен.
- **Основное приложение — native C++**, установлено в
  `%LOCALAPPDATA%\Programs\KeychronBattery\KeychronBattery.exe`.
- Трей-иконка зарегистрирована (`Tray icon registered`); окно по умолчанию
  **скрыто**, статус показывается по клику на иконку.
- Причина прежней ошибки `Shell_NotifyIcon` error 5: exe запускался из папки
  проекта под sandbox-контекстом (Low integrity). Установленная копия вне
  sandbox работает с Medium integrity и иконка регистрируется.
- Native C++ raw HID проверен в **Cable**: приходят процент, напряжение,
  `charging=true`, `transport=1` (USB). В Cable режиме sample — последний из BT
  и стареет, потому что `battery_task()` измеряет только в BT.
- В BT-режиме live-заряд идёт через Bluetooth beacon; USB composite с raw HID
  при этом может не появиться (зависит от ревизии/порядка подключения кабеля).
- Low battery warning: срабатывает при заряде **ниже 10%**, через tray balloon;
  ручной тест пройден.
- Автозапуск из установленной копии проверен: запись в `HKCU\...\Run` указывает
  на установленный exe, после перезагрузки приложение стартует само.
- Кривая процента и пороги подстройки не требуют: заряд отображается корректно.
- Патч beacon hysteresis + 5-минутный refresh лежит на ветке
  `beacon-hysteresis`; к main/прошивке не применён.

Рекомендации по использованию:
1. Найти иконку батареи в трее. Если она в overflow — открыть `^` и перетащить
   на панель или включить в **Settings → Personalization → Taskbar → Other
   system tray icons**.
2. Клик по иконке — окно статуса; правый клик — Refresh/Show status/Start with
   Windows/Open log/Quit.
3. Воткнуть USB-кабель при переключателе в режиме Bluetooth — приложение
   раз в 5 секунд опросит raw HID и покажет точный процент/напряжение, если
   устройство доступно.
4. Учитывать, что процент — оценка по напряжению, а не топливный датчик.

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

В режиме **Cable** в системе появляется USB composite `VID_3434&PID_0210` и
raw HID (`usage 0xFF60`) отвечает. В BT-режиме USB composite может не
появиться, если кабель был подключён после старта в BT (возможно, нужен кабель
при старте или поведение зависит от ревизии — не проверено). В BT live-заряд
идёт через beacon.

Нюанс: `battery_task()` измеряет батарею только в BT. Поэтому в Cable raw HID
отдаёт последний BT sample (процент/напряжение) с возрастом; он не обновляется,
пока клавиатура в Cable.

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
native/
  CMakeLists.txt                             — сборка native C++ приложения
  build.ps1                                  — сборка через MSVC/CMake (MinGW fallback)
  install.ps1                                — установка в %LOCALAPPDATA%\Programs и ярлыки
  KeychronBattery.exe                        — готовое native-приложение
  src/main.cpp                               — Win32 widget/tray, меню, уведомления
  src/battery_monitor.cpp/.h                 — потоки raw HID / beacon
  src/hid_device.cpp/.h                      — HID enumeration и протокол
  src/log.cpp/.h                             — файловый лог
app/
  keychron_battery.py                        — Python-tray (fallback/референс)
  battery_widget.pyw                         — Python-виджет (fallback)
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

SHA256:

```
battery  08B6C560DFDEB0A4C6338B270606217CB4DCA9F4CAB41EC279379D19F6693F80
stock    ADE2E7D40CE5F7D4189798B8C8E6D7612E5135098CAAEA123D42B2C4A7B820DD
```

---

## Native C++ приложение

Основной индикатор — **нативное Win32-приложение** в `native/`, без Python.
По умолчанию оно **tray-only**: окно скрыто, иконка живёт в области уведомлений.

Возможности:
- иконка батареи в трее с цветом/процентом и tooltip;
- клик по иконке — окно статуса (процент, charging/discharging, USB/BT, mV);
- окно можно скрыть обратно (меню Hide status или закрытие);
- чтение raw HID по USB (`0xAC`) и Bluetooth consumer beacon;
- уведомление о разряде **ниже 10%** через tray balloon;
- `Refresh now`, `Show/Hide status`, `Start with Windows`, `Open log folder`, `Quit`;
- защита от второго экземпляра; лог `%LOCALAPPDATA%\KeychronK1ProBattery\native.log`.

Почему нужна установка:
- при запуске exe из папки проекта в ограниченном/песочном окружении процесс
  может получить **Low integrity**, и `Shell_NotifyIcon` получает access denied
  (**error 5**);
- `install.ps1` копирует exe в `%LOCALAPPDATA%\Programs\KeychronBattery` — вне
  таких ограничений; установленная копия запускается с **Medium integrity**,
  и иконка регистрируется.

Сборка и установка (Visual Studio 2026 + CMake; MinGW fallback):

```powershell
cd "C:\path\to\keychron-k1pro-battery\native"
.\build.ps1
.\install.ps1
```

`install.ps1` создаёт ярлыки на рабочем столе и в Start Menu и запускает
приложение из `%LOCALAPPDATA%\Programs\KeychronBattery`.

Если иконка не видна: открой `^` (overflow) и перетащи её на панель, либо включи
в **Settings → Personalization → Taskbar → Other system tray icons**. Окно
статуса показывается по клику на иконку; флаг `--show` показывает его сразу
(для отладки).

Python-приложение в `app/` оставлено как fallback и референс; native-версия
является основной.

---

## Быстрый старт

### 1. Прошивка

> Заменяется только STM32-часть (QMK). Модуль CKBT51 и сопряжения не
> затрагиваются. Откат — stock-бинарником.

#### Вариант A — мышью, без ввода с клавиатуры (рекомендуется)

Это основной сценарий, если K1 Pro — единственная клавиатура в системе: при
входе в DFU она перестаёт работать как клавиатура, и ввод с неё невозможен.
GUI запускается мышью и дальше ждёт DFU сам.

1. Двойной клик по `flash-gui.cmd` (или `pyw -3 flash_gui.pyw`).
2. Нажми **Flash custom firmware** (для отката — **Restore stock firmware**).
3. Переведи клавиатуру в DFU:
   - переключатель на боковой панели — **Off**;
   - подключи USB-кабель;
   - зажми **Esc** (или reset-кнопку под пробелом);
   - удерживая Esc, переведи переключатель в **Cable**.
4. GUI сам увидит `0483:df11` и прошьёт. Дождись надписи **Done**.
5. Переключи клавиатуру обратно в **Bluetooth** и подключи к ПК.

GUI пишет лог в `flash_gui.log`. Если окно не появилось — смотри этот файл.
Кнопка **Cancel waiting** отменяет ожидание DFU. Кнопка **Quit** не закроет
окно во время прошивки, чтобы случайно не прервать запись.

#### Вариант B — командная строка

Подходит, если есть вторая клавиатура/консоль или команда запускается до
перевода клавиатуры в DFU.

1. Переключатель на боковой панели — в **Off**.
2. Подключить USB-кабель.
3. Зажать **Esc** (или reset-кнопку под пробелом).
4. Удерживая Esc, перевести переключатель в **Cable** — клавиатура войдёт в DFU.
5. Запустить:

```powershell
cd "C:\path\to\keychron-k1pro-battery"
.\flash.ps1
```

Скрипт ждёт `0483:df11` и прошивает `firmware\keychron_k1_pro_ansi_rgb_via_battery.bin`.

Откат:

```powershell
.\flash.ps1 -Rollback
```

После прошивки — обратно на **Bluetooth** и подключить к ПК.

### 2. Приложение (native C++, основное)

Установка:

```powershell
cd "C:\path\to\keychron-k1pro-battery\native"
.\install.ps1
```

Скрипт копирует приложение в `%LOCALAPPDATA%\Programs\KeychronBattery`, создаёт
ярлыки и запускает его. Приложение стартует **tray-only**: окна нет, есть только
иконка в области уведомлений.

- клик по иконке — показать/скрыть окно статуса;
- правый клик — **Refresh now**, **Show/Hide status**, **Start with Windows**,
  **Open log folder**, **Quit**;
- уведомление о разряде — один раз при падении **ниже 10%**, через tray balloon;
- при воткнутом USB-кабеле (режим Bluetooth) раз в 5 секунд опрашивается raw HID;
- без кабеля — Bluetooth beacon обновляется при наборе.

Если иконка не видна, открой `^` и перетащи её на панель или включи в
**Settings → Personalization → Taskbar → Other system tray icons**.

Python fallback (если native-версия недоступна):

```powershell
cd "C:\path\to\keychron-k1pro-battery\app"
.\setup.ps1
.\run.cmd
```

### 3. Диагностика

```powershell
cd "C:\path\to\keychron-k1pro-battery\app"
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
- В режиме переключателя **Cable** прошивка Keychron не измеряет батарею;
  raw HID может вернуть последний BT sample (он стареет) или «нет sample», если
  sample ещё не было.
- USB data (raw HID) появляется в **Cable**; в BT-режиме с кабелем,
  подключённым после старта, USB composite может не появиться.
  Live-заряд в BT идёт через beacon.
- Beacon приходит только после набора текста и не чаще раза в минуту — это
  сделано специально, чтобы не будить ПК и не ломать key-repeat.
- Windows не покажет заряд в «Параметры → Bluetooth»: это Classic HID, а не BLE.
  Заряд виден в трее и в уведомлениях.
- Трей-иконка у нового приложения может оказаться в overflow (`^`). Её нужно
  перетащить на панель или включить в настройках taskbar.
- Запускать нужно **установленную копию** из `%LOCALAPPDATA%\Programs\KeychronBattery`,
  а не exe из папки проекта под sandbox-контекстом (иначе Shell_NotifyIcon error 5).
- Скрипт/приложение не подписываны; SmartScreen может предупреждать.

---

## Если DFU не открывается (LIBUSB_ERROR_NOT_SUPPORTED)

Симптом в `flash_gui.log` / `dfu-util`:

```
Cannot open DFU device 0483:df11 (LIBUSB_ERROR_NOT_SUPPORTED)
No DFU capable USB device available
dfu-util exited with code 74
```

Это значит, что Windows **видит** STM32 DFU, но текущий драйвер устройства не
WinUSB/libusb-совместимый, поэтому `dfu-util` не может его открыть. Прошивка
здесь не при чём.

Лечение (один раз), только мышью:

1. Оставь клавиатуру в DFU (`Off` → USB → `Esc` → `Cable`).
2. В GUI нажми **Install DFU driver (Zadig)**. Откроется `tools\zadig.exe`.
3. В Zadig: **Options → List All Devices**.
4. Выбери **STM32 BOOTLOADER** (или устройство с `0483:DF11`).
5. В поле драйвера выбери **WinUSB (v6.1.7600.16385)** (подойдёт и libusbK).
6. Нажми **Replace Driver** / **Install Driver** и дождись успеха.
7. Закрой Zadig и нажми **Flash custom firmware** снова.

Если после установки драйвера устройство не видно — переподключи USB-кабель и
снова войди в DFU. Если Zadig не может поставить драйвер, запусти его от имени
администратора (правый клик → Run as administrator) и разреши UAC.

Драйвер меняется только у DFU-устройства `0483:df11`; сама клавиатура
(`VID 0x3434`) и Bluetooth-сопряжения не затрагиваются. После установки WinUSB
в будущем DFU уже будет открываться сразу.

Zadig в комплекте: `tools\zadig.exe`, SHA256
`4ECAA95DF3DA3621486A043AEF8B3050B8BAFE7C901402871E816229EF82039B`
(подпись Akeo Consulting проверена). Альтернатива — установить драйвер через
QMK Toolbox (кнопка установки драйверов), но Zadig проще.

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
- **`KEEP_USB_CONNECTION_IN_BLUETOOTH_MODE`** объявлен, но в BT-режиме
  USB composite может не подняться; raw HID проверен в Cable. В BT live-заряд
  идёт через beacon.
- **`battery_task()` меряет только в BT-режиме** — в Cable raw HID отдаёт
  последний BT sample, который стареет.
- **Прошивка с мышью**: GUI запускает `dfu-util` в фоне и ждёт `0483:df11`,
  поэтому Enter/команды с клавиатуры не нужны. Это критично, когда K1 Pro —
  единственная клавиатура в системе.
- **DFU-драйвер**: Windows может не дать libusb открыть `0483:df11`
  (`LIBUSB_ERROR_NOT_SUPPORTED`). Нужен WinUSB через Zadig; это проблема
  драйвера, а не прошивки. После установки WinUSB прошивка идёт штатно.
- **Native C++ приложение** использует Win32 HID API напрямую
  (`HidD_*`, `SetupAPI`) и не требует Python. Собирается через CMake + MSVC.
- **Tray-only + установка вне sandbox**: exe из папки проекта запускается с
  Low integrity, и `Shell_NotifyIcon` получает error 5. `install.ps1` копирует
  его в `%LOCALAPPDATA%\Programs\KeychronBattery`; оттуда процесс стартует с
  Medium integrity, и иконка регистрируется. Окно скрыто по умолчанию.
- **Уведомление о разряде** — один раз при падении **ниже 10%**; при заряде или
  подъёме до 15% флаг сбрасывается.
- **Процент — оценка по напряжению**, а не gas gauge.
- **Прошивка не трогает CKBT51** — сопряжения и BT-настройки сохраняются.
- **EEPROM/VIA keymap** не должны пострадать (та же раскладка памяти), но на
  всякий случай сделайте экспорт раскладки в Launcher/VIA перед прошивкой.

---

## Лицензия

Прошивка — GPL-2.0-or-later (производная от QMK/Keychron). Приложение — MIT.
Проект не связан с Keychron.
