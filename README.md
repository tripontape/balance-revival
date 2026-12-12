# Balance Revival

Experimental Windows x64 ASIO driver for the Propellerhead Balance USB audio interface. It provides two inputs and two outputs using Windows USB Audio 2.0 and event-driven WASAPI Exclusive. The USB audio format is 24-bit PCM in a 32-bit container.

[English](#install-on-windows) · [Русский](#установка-в-windows) · [Releases / Релизы](https://github.com/tripontape/balance-revival/releases)

## Install on Windows

1. Download the [preview ZIP](https://github.com/tripontape/balance-revival/releases/tag/v0.1.0-alpha.1) and extract it to a permanent local folder. Keep the `build` folder next to `Register.ps1`. The prototype DLL is unsigned. The release includes the ZIP's SHA-256 checksum.
2. Connect Balance and check that Windows exposes its input and output. Close your DAW before registering the driver.
3. Open **64-bit PowerShell 7.2 or later as Administrator**, switch to the extracted folder and register the driver:

   ```powershell
   pwsh -NoProfile -File .\Register.ps1 -Machine
   ```

4. Open your 64-bit DAW, select **ASIO** as the audio system and choose **Balance Revival**. Start with **48 kHz, 480 samples**. The first prototype uses a fixed buffer per sample rate.

To unregister, close the DAW and run `pwsh -NoProfile -File .\Register.ps1 -Machine -Unregister` from the extracted folder, as Administrator.

You can test the driver without machine-wide registration. Connect Main Out L/R to Line 1 L/R, select Line 1 on both channels and turn off direct monitoring. Then run:

```powershell
.\build\SmokeHost.exe .\build\BalanceRevival.dll 48000 8
```

## First test results

Tests ran on a physical Balance passed through to a Windows VMware guest, with an analog stereo loopback from Main Out to Line 1. The test host loaded the DLL and exchanged both input and output channels through ASIO.

| Sample rate | ASIO buffer | Final-build loopback |
|---|---:|---|
| 44.1 kHz | 441 samples | Both channels passed, 10 seconds, no reported overloads |
| 48 kHz | 480 samples | Both channels passed, 45 seconds, 4,501 callbacks, no reported overloads or timestamp errors |
| 96 kHz | 960 samples | Both channels passed, 10 seconds, no reported overloads after adding one capture block of startup headroom |

The legacy and time-info callback paths passed. Loading the x64 DLL through temporary per-user COM registration also passed. Commercial DAW integration, sleep and resume, USB reconnect and long-duration stability are pending. The nominal 10 ms block duration describes buffering in each direction. End-to-end ASIO latency has yet to be measured. See the [ASIO test log](docs/ASIO-test-log.txt) and [earlier WASAPI baseline](Baseline.md).

## Build from source

From the repository root, build with PowerShell 7.2 or later and the x86-64 UCRT target of [LLVM-MinGW 20251216](https://github.com/mstorsjo/llvm-mingw/releases/tag/20251216):

```powershell
.\ASIO\Build.ps1 -Compiler 'C:\path\to\llvm-mingw\bin\x86_64-w64-mingw32-clang++.exe'
```

The DLL and test host go to `ASIO\build`. The repository supplies the ASIO SDK 2.3 headers used by this build. The WASAPI-only diagnostic is available with `pwsh -NoProfile -File .\Measure-Balance.ps1 -Mode Formats`.

## Установка в Windows

1. Скачайте [тестовый ZIP](https://github.com/tripontape/balance-revival/releases/tag/v0.1.0-alpha.1) и распакуйте его в постоянную локальную папку. Папка `build` должна находиться рядом с `Register.ps1`. DLL прототипа без цифровой подписи. Контрольная сумма SHA-256 для ZIP приложена к релизу.
2. Подключите Balance и убедитесь, что Windows видит её вход и выход. Перед регистрацией закройте DAW.
3. Откройте **64-битный PowerShell 7.2 или новее от имени администратора**, перейдите в распакованную папку и зарегистрируйте драйвер:

   ```powershell
   pwsh -NoProfile -File .\Register.ps1 -Machine
   ```

4. В 64-битной DAW выберите аудиосистему **ASIO** и драйвер **Balance Revival**. Начните с **48 кГц, 480 отсчётов**. Для каждой частоты у первого прототипа предусмотрен один размер буфера.

Для удаления регистрации закройте DAW и выполните `pwsh -NoProfile -File .\Register.ps1 -Machine -Unregister` из распакованной папки от имени администратора.

Для проверки без системной регистрации соедините Main Out L/R с Line 1 L/R, выберите Line 1 на обоих каналах, выключите прямой мониторинг и выполните:

```powershell
.\build\SmokeHost.exe .\build\BalanceRevival.dll 48000 8
```

## Результаты первых тестов

Физическая Balance была подключена к гостевой Windows в VMware через USB. Выходы Main Out были соединены со входами Line 1 аналоговой стереопетлёй. Тестовый хост загрузил DLL и одновременно передавал и принимал по два канала через ASIO.

| Частота | Буфер ASIO | Результат финальной сборки |
|---|---:|---|
| 44,1 кГц | 441 отсчёт | Оба канала прошли тест, 10 секунд без сообщений о перегрузке |
| 48 кГц | 480 отсчётов | Оба канала прошли тест, 45 секунд и 4 501 вызов, без сообщений о перегрузке и ошибок временных меток |
| 96 кГц | 960 отсчётов | Оба канала прошли тест, 10 секунд без сообщений о перегрузке после добавления одного входного блока при запуске |

Проверены обычный ASIO callback, callback с временными метками и загрузка DLL через временную COM-регистрацию для текущего пользователя. Проверки в коммерческой DAW, переподключения USB, сна и длительной работы ещё предстоят. 10 мс — номинальная длительность одного буфера. Сквозная задержка ASIO пока не измерялась. См. [журнал ASIO](docs/ASIO-test-log.txt) и [исходные измерения WASAPI](Baseline.md).

## Сборка из исходников

Из корня репозитория запустите в PowerShell 7.2 или новее, указав компилятор x86-64 UCRT из [LLVM-MinGW 20251216](https://github.com/mstorsjo/llvm-mingw/releases/tag/20251216):

```powershell
.\ASIO\Build.ps1 -Compiler 'C:\path\to\llvm-mingw\bin\x86_64-w64-mingw32-clang++.exe'
```

DLL и тестовый хост появятся в `ASIO\build`. Заголовки ASIO SDK 2.3 для этой сборки входят в репозиторий. Диагностика WASAPI запускается командой `pwsh -NoProfile -File .\Measure-Balance.ps1 -Mode Formats`.

## License / Лицензия

Balance Revival is distributed under [GPL-3.0-only](LICENSE). The included ASIO SDK headers are used under the SDK’s GPLv3 option. Third-party notices are in [ASIO/licenses](ASIO/licenses) and [the SDK directory](ASIO/vendor/asio-sdk). ASIO is a trademark of Steinberg Media Technologies GmbH.

Balance Revival распространяется по [GPL-3.0-only](LICENSE). Включённые заголовки ASIO SDK используются на условиях GPLv3. Уведомления о сторонних компонентах находятся в [ASIO/licenses](ASIO/licenses) и [папке SDK](ASIO/vendor/asio-sdk). ASIO — товарный знак Steinberg Media Technologies GmbH.
