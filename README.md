# Balance Revival

Experimental Windows x64 ASIO driver for the Propellerhead Balance USB audio interface. It provides two inputs and two outputs using Windows USB Audio 2.0 and event-driven WASAPI Exclusive. The USB audio format is 24-bit PCM in a 32-bit container.

[English](#install-on-windows) · [Русский](#установка-в-windows) · [Releases / Релизы](https://github.com/tripontape/balance-revival/releases)

## Install on Windows

1. Download and run [Balance Revival v0.1.0-alpha.4 Setup for Windows x64](https://github.com/tripontape/balance-revival/releases/download/v0.1.0-alpha.4/BalanceRevival-v0.1.0-alpha.4-win-x64-Setup.exe). Close your DAW first. The unsigned installer requests administrator approval, then opens an English or Russian setup wizard.
2. Connect Balance and check that Windows exposes its input and output.
3. Open your 64-bit DAW, select **ASIO** as the audio system and choose **Balance Revival**. Start with **48 kHz, 480 samples**.

To uninstall, close the DAW, then open **Settings → Apps → Installed apps → Balance Revival → Uninstall**. To use the portable ZIP with manual registration, see the [advanced instructions](ASIO/README.md).

### If ASIO cannot start

Balance Revival lists the Windows endpoints during discovery and opens the hardware on ASIO Start. It initializes capture before playback. Stop any Multivers Analog Bridge route or other audio stream using the same Balance input or output, then retry. To run both programs simultaneously, assign separate physical devices. If the driver reports that Windows has disabled exclusive mode, check the Advanced properties of the reported input or output. If Windows rejects the selected format, free both Balance endpoints and check the session sample rate. Try 48 kHz first.

The portable test host can check initialization and callbacks with silent output and without a loopback cable. [WASAPI initialization errors](https://learn.microsoft.com/windows/win32/api/audioclient/nf-audioclient-iaudioclient-initialize)

```powershell
.\build\SmokeHost.exe .\build\BalanceRevival.dll 48000 4 --silent
```

## Adjust the ASIO buffer

Stop recording, open **ASIO Configuration** for Balance Revival in your DAW and select a buffer. Reopen the audio device if your DAW does not refresh its settings. The choice is saved per Windows user.

| Buffer period | 44.1 kHz | 48 kHz | 96 kHz |
|---|---:|---:|---:|
| 3 ms, experimental | — | 144 | — |
| 4 ms, experimental | — | 192 | — |
| 5 ms | 221 | 240 | 480 |
| 10 ms, default | 441 | 480 | 960 |

Switching from 48 kHz with a 3 or 4 ms setting to 44.1 or 96 kHz uses 5 ms. At 48 kHz, clean 240-sample runs measured **22–23 ms round trip**. The packaged DLL completed an 8-second run at 480 samples with **38.17 ms round trip** and zero reported overloads. Runs at 144 and 192 samples dropped blocks, and some 240-sample runs also reported overloads. Use 480 samples if you encounter dropouts. Windows rejected a 2.67 ms period at all three sample rates. See the [latency test log](ASIO/Buffer-latency-verification.txt).

You can test the driver without machine-wide registration. Connect Main Out L/R to Line 1 L/R, select Line 1 on both channels and turn off direct monitoring. Then run:

```powershell
.\build\SmokeHost.exe .\build\BalanceRevival.dll 48000 8
```

## First test results (alpha.1)

Tests ran on a physical Balance passed through to a Windows VMware guest, with an analog stereo loopback from Main Out to Line 1. The test host loaded the DLL and exchanged both input and output channels through ASIO.

| Sample rate | ASIO buffer | Final-build loopback |
|---|---:|---|
| 44.1 kHz | 441 samples | Both channels passed, 10 seconds, no reported overloads |
| 48 kHz | 480 samples | Both channels passed, 45 seconds, 4,501 callbacks, no reported overloads or timestamp errors |
| 96 kHz | 960 samples | Both channels passed, 10 seconds, no reported overloads after adding one capture block of startup headroom |

The legacy and time-info callback paths passed. Loading the x64 DLL through temporary per-user COM registration also passed. Commercial DAW integration, sleep and resume, USB reconnect and long-duration stability are pending. See the [original ASIO test log](docs/ASIO-test-log.txt) and [earlier WASAPI baseline](Baseline.md).

## Build from source

From the repository root, build with PowerShell 7.2 or later and the x86-64 UCRT target of [LLVM-MinGW 20251216](https://github.com/mstorsjo/llvm-mingw/releases/tag/20251216):

```powershell
.\ASIO\Build.ps1 -Compiler 'C:\path\to\llvm-mingw\bin\x86_64-w64-mingw32-clang++.exe'
```

The DLL and test host go to `ASIO\build`. The repository supplies the ASIO SDK 2.3 headers used by this build. To build the installer after building the DLL, run `ISCC.exe .\ASIO\Installer\BalanceRevival.iss` with Inno Setup 6.7.4. The WASAPI-only diagnostic is available with `pwsh -NoProfile -File .\Measure-Balance.ps1 -Mode Formats`.

## Установка в Windows

1. Закройте DAW, скачайте и запустите [установщик Balance Revival v0.1.0-alpha.4 для Windows x64](https://github.com/tripontape/balance-revival/releases/download/v0.1.0-alpha.4/BalanceRevival-v0.1.0-alpha.4-win-x64-Setup.exe). Установщик без цифровой подписи. Windows запросит права администратора, затем откроется мастер на русском или английском.
2. Подключите Balance и убедитесь, что Windows видит её вход и выход.
3. В 64-битной DAW выберите аудиосистему **ASIO** и драйвер **Balance Revival**. Начните с **48 кГц, 480 отсчётов**.

Для удаления закройте DAW и откройте **Параметры → Приложения → Установленные приложения → Balance Revival → Удалить**. Для portable ZIP с ручной регистрацией см. [расширенную инструкцию](ASIO/README.md).

### Если ASIO не запускается

Balance Revival перечисляет конечные точки Windows при обнаружении устройства и открывает сами потоки при запуске ASIO. Вход открывается первым. Если тот же вход или выход Balance использует маршрут Multivers Analog Bridge или другой аудиопоток, остановите его и повторите запуск. Для одновременной работы назначьте приложениям разные физические устройства. Если Windows запрещает монопольный доступ, проверьте дополнительные свойства указанного входа или выхода. При отказе формата освободите оба порта Balance и проверьте частоту проекта. Начните с 48 кГц.

Автономный тестовый хост из portable ZIP проверяет инициализацию и вызовы ASIO с тишиной на выходах. Для этой проверки патч-корды не нужны. [Коды ошибок WASAPI](https://learn.microsoft.com/windows/win32/api/audioclient/nf-audioclient-iaudioclient-initialize)

```powershell
.\build\SmokeHost.exe .\build\BalanceRevival.dll 48000 4 --silent
```

## Настройка буфера ASIO

Остановите запись, откройте **ASIO Configuration** для Balance Revival в DAW и выберите буфер. Если DAW не обновила настройки, переоткройте аудиоустройство. Значение сохраняется для текущего пользователя Windows.

| Период буфера | 44,1 кГц | 48 кГц | 96 кГц |
|---|---:|---:|---:|
| 3 мс, тестовый | — | 144 | — |
| 4 мс, тестовый | — | 192 | — |
| 5 мс | 221 | 240 | 480 |
| 10 мс, по умолчанию | 441 | 480 | 960 |

При переключении с 48 кГц на 44,1 или 96 кГц при выбранных 3 или 4 мс используется 5 мс. На 48 кГц чистые прогоны с 240 отсчётами дали **22–23 мс сквозной задержки**. DLL из установщика прошла восьмисекундный тест на 480 отсчётах с задержкой **38,17 мс** без сообщений о перегрузке. На 144 и 192 отсчётах наблюдались пропуски. На 240 отсчётах в отдельных прогонах тоже возникали перегрузки. При пропусках выберите 480 отсчётов. Windows отклонила период 2,67 мс на всех трёх частотах. См. [журнал измерения задержки](ASIO/Buffer-latency-verification.txt).

Для проверки без системной регистрации соедините Main Out L/R с Line 1 L/R, выберите Line 1 на обоих каналах, выключите прямой мониторинг и выполните:

```powershell
.\build\SmokeHost.exe .\build\BalanceRevival.dll 48000 8
```

## Результаты первых тестов (alpha.1)

Физическая Balance была подключена к гостевой Windows в VMware через USB. Выходы Main Out были соединены со входами Line 1 аналоговой стереопетлёй. Тестовый хост загрузил DLL и одновременно передавал и принимал по два канала через ASIO.

| Частота | Буфер ASIO | Результат финальной сборки |
|---|---:|---|
| 44,1 кГц | 441 отсчёт | Оба канала прошли тест, 10 секунд без сообщений о перегрузке |
| 48 кГц | 480 отсчётов | Оба канала прошли тест, 45 секунд и 4 501 вызов, без сообщений о перегрузке и ошибок временных меток |
| 96 кГц | 960 отсчётов | Оба канала прошли тест, 10 секунд без сообщений о перегрузке после добавления одного входного блока при запуске |

Проверены обычный ASIO callback, callback с временными метками и загрузка DLL через временную COM-регистрацию для текущего пользователя. Проверки в коммерческой DAW, переподключения USB, сна и длительной работы ещё предстоят. См. [первый журнал ASIO](docs/ASIO-test-log.txt) и [исходные измерения WASAPI](Baseline.md).

## Сборка из исходников

Из корня репозитория запустите в PowerShell 7.2 или новее, указав компилятор x86-64 UCRT из [LLVM-MinGW 20251216](https://github.com/mstorsjo/llvm-mingw/releases/tag/20251216):

```powershell
.\ASIO\Build.ps1 -Compiler 'C:\path\to\llvm-mingw\bin\x86_64-w64-mingw32-clang++.exe'
```

DLL и тестовый хост появятся в `ASIO\build`. Заголовки ASIO SDK 2.3 для этой сборки входят в репозиторий. После сборки DLL запустите `ISCC.exe .\ASIO\Installer\BalanceRevival.iss` в Inno Setup 6.7.4, чтобы собрать установщик. Диагностика WASAPI запускается командой `pwsh -NoProfile -File .\Measure-Balance.ps1 -Mode Formats`.

## License / Лицензия

Balance Revival is distributed under [GPL-3.0-only](LICENSE). The included ASIO SDK headers are used under the SDK’s GPLv3 option. Third-party notices are in [ASIO/licenses](ASIO/licenses) and [the SDK directory](ASIO/vendor/asio-sdk). ASIO is a trademark of Steinberg Media Technologies GmbH.

Balance Revival распространяется по [GPL-3.0-only](LICENSE). Включённые заголовки ASIO SDK используются на условиях GPLv3. Уведомления о сторонних компонентах находятся в [ASIO/licenses](ASIO/licenses) и [папке SDK](ASIO/vendor/asio-sdk). ASIO — товарный знак Steinberg Media Technologies GmbH.
