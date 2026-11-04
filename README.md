# Keychron K1 Pro battery monitor

Неофициальная прошивка + Windows-tray для отображения заряда батареи
Keychron K1 Pro (ANSI RGB, PID `0x0210`).

Штатно Windows не видит заряд этой клавиатуры: она подключается как
Bluetooth Classic HID, а модуль CKBT51 не отдаёт battery service. В прошивке
Keychron заряд используется только для `Fn+B` и красного low-battery LED.

Эта прошивка добавляет два канала:

1. **Raw HID по USB** — точный процент, напряжение и флаги. Работает, когда
   переключатель режима стоит на **Bluetooth**, но воткнут USB-кабель
   (`KEEP_USB_CONNECTION_IN_BLUETOOTH_MODE`).
2. **Consumer-page beacon по Bluetooth** — процент кодируется в неиспользуемых
   Consumer usage (`0x0300 + процент` при разряде, `0x0380 + процент` при
   зарядке). Приложение читает сырой HID-отчёт. Beacon отправляется только
   после набора текста (не чаще раза в минуту), чтобы не будить компьютер.

## Что внутри

```
firmware/
  keychron_k1_pro_ansi_rgb_via_battery.bin  — кастомная прошивка
  keychron_k1_pro_ansi_rgb_via_stock.bin    — официальная stock-прошивка для отката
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
flash.ps1                                    — прошивка / откат
```

SHA256:

```
battery  08B6C560DFDEB0A4C6338B270606217CB4DCA9F4CAB41EC279379D19F6693F80
stock    ADE2E7D40CE5F7D4189798B8C8E6D7612E5135098CAAEA123D42B2C4A7B820DD
```

## Прошивка

> Прошивка заменяет только STM32-часть (QMK). Модуль CKBT51 и сопряжения
> не затрагиваются. Откат — тем же `dfu-util` со stock-бинарником.

1. Поставь переключатель на боковой панели в **Off**.
2. Подключи USB-кабель.
3. Зажми **Esc** (или нажми reset-кнопку под пробелом).
4. Удерживая Esc, переведи переключатель в **Cable** — клавиатура войдёт в DFU.
5. Запусти:

```powershell
cd "H:\git\keychron-k1pro-battery"
.\flash.ps1
```

Скрипт ждёт устройство `0483:df11` и прошивает
`firmware\keychron_k1_pro_ansi_rgb_via_battery.bin`.

Откат:

```powershell
.\flash.ps1 -Rollback
```

После прошивки переключи клавиатуру обратно в **Bluetooth** и подключи её к ПК.

## Приложение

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

## Как это работает

### Raw HID (USB)

В `via_command_kb` добавлена команда `0xAC`:

```
host -> keyboard: AC 01 00 ... (32 байта)
keyboard -> host: AC 81 01 percent voltage_lo voltage_hi flags transport bt_state 00 age_lo age_hi ... checksum
```

`flags`: bit0 — есть USB-питание, bit1 — есть валидный sample, bit2 — пусто,
bit3 — критический заряд. `percent = 0xFF` означает «sample ещё не было».

### Bluetooth beacon

В `battery_report_task()` после активности и паузы 400 мс отправляется
consumer-отчёт вида `bluetooth_send_consumer(0x0300 + percent)`, затем через
20 мс — release `0x0000`. При зарядке база `0x0380`. Это не media-клавиша,
Windows его игнорирует, но сырой report видит наше приложение.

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

## Лицензия

Прошивка — GPL-2.0-or-later (производная от QMK/Keychron). Приложение — MIT.
Проект не связан с Keychron.
