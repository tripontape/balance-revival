# Balance Revival — ASIO x64

Экспериментальная 64-битная DLL для Propellerhead Balance. Она предоставляет DAW два входа и два выхода через штатный драйвер Windows USB Audio 2.0. На USB используется 24-битный PCM в 32-битном контейнере. ASIO-хост получает два набора раздельных буферов каналов в формате `ASIOSTInt32LSB` с 24 старшими значащими битами.

Драйвер открывает WASAPI Exclusive сначала на входе, затем на выходе. Поддерживаемые частоты — 44,1, 48 и 96 кГц. Размер буфера проверяется при открытии потоков. ASIO-временные метки основаны на счётчике QPC, а значения входной и выходной задержки, сообщаемые хосту, являются оценками. При ошибке аудиопотока драйвер поддерживает запрос сброса для хоста. Физическое переподключение, сон и возобновление работы ещё предстоит проверить.

## Буфер записи / Recording buffer

Остановите запись и откройте **ASIO Configuration** для Balance Revival в DAW. Выберите период и нажмите **OK**. Если DAW не переподключила устройство, переоткройте его в настройках звука. Значение сохраняется для текущего пользователя Windows. По умолчанию используется 10 мс.

Stop recording, open **ASIO Configuration** for Balance Revival in your DAW, choose the buffer period and select **OK**. Reopen the audio device if the DAW does not refresh it. The setting is saved per Windows user. The default is 10 ms.

| Период / Period | 44,1 кГц | 48 кГц | 96 кГц |
|---|---:|---:|---:|
| 3 мс / ms (тестовый / experimental) | — | 144 | — |
| 4 мс / ms (тестовый / experimental) | — | 192 | — |
| 5 мс / ms | 221 | 240 | 480 |
| 10 мс / ms | 441 | 480 | 960 |

Режимы 3 и 4 мс доступны на 48 кГц. При переключении с ними на 44,1 или 96 кГц фактический период составит 5 мс. Период обозначает длительность одного буфера. Сквозная задержка с аналоговой петлёй включает входной и выходной тракт, а также обработку и буферизацию в Windows. Если короткий период вызывает пропуски или устройство не открывается, увеличьте буфер.

The 3 and 4 ms settings are available at 48 kHz. Switching to 44.1 or 96 kHz with either setting uses 5 ms. The period is the duration of one buffer. Analog round-trip latency includes both directions and Windows buffering.

Для записи начните с **48 кГц, 5 мс (240 отсчётов)**. В чистых прогонах на тестовом стенде с USB-пробросом сквозная задержка составила **22–23 мс**. При 3 и 4 мс возникали пропуски. Отдельный повторный прогон на 5 мс также показал перегрузки. В этом случае переключитесь на **10 мс (480 отсчётов)**. Windows отклонила запрос периода 2,67 мс на всех трёх частотах.

Start tracking at **48 kHz, 5 ms (240 samples)**. Clean runs measured about **22–23 ms** round trip in the Windows USB-passthrough test setup. The 3 and 4 ms runs showed dropouts, and a later 5 ms run also reported overloads. Use **10 ms (480 samples)** if that happens. Windows rejected a 2.67 ms period at all three sample rates.

## Запуск теста

Тестовый хост загружает COM-класс непосредственно из DLL. Он открывает стереодуплекс через ASIO, подаёт на выходы тона −24 dBFS и проверяет найденный тон на каждом входе. Используйте петлю Main Out L/R → Line 1 L/R с выключенным прямым мониторингом.

```powershell
.\build\SmokeHost.exe .\build\BalanceRevival.dll 48000 8
.\build\SmokeHost.exe .\build\BalanceRevival.dll 48000 8 --legacy
.\build\SmokeHost.exe .\build\BalanceRevival.dll 48000 4 --silent
.\build\SmokeHost.exe .\build\BalanceRevival.dll 48000 10 --latency
.\build\SmokeHost.exe .\build\BalanceRevival.dll 48000 --settings
```

`--silent` проверяет открытие входа и выхода и обработку ASIO-блоков с нулевым сигналом на выходах. Патч-корды для этого режима не нужны. Если начальная проверка устройства проходит, а запуск сообщает, что порт занят, остановите использующий его аудиопоток и повторите запуск. Перебор устройств проходит до открытия аудиопотоков.

Для обычной установки используйте [графический установщик](../README.md#установка-в-windows). Если вы выбрали portable ZIP, распакуйте его в постоянную папку, закройте DAW и откройте эту папку в 64-битном Windows PowerShell 5.1 или PowerShell 7 от имени администратора. Запись указывает на выбранный файл DLL, поэтому сохраняйте его по тому же пути.

```powershell
.\Register.ps1 -Machine
.\Register.ps1 -Machine -Unregister  # Удаление регистрации
```

Регистрация без `-Machine` доступна для проверки COM из текущего профиля. Режим `SmokeHost.exe --registered 48000 8` запускает драйвер через зарегистрированный COM-класс. Для portable ZIP регистрация удаляется той же командой с ключом `-Unregister`. Установленная через Setup версия удаляется через список приложений Windows.

## Сборка

После сборки DLL и тестового хоста запустите `ISCC.exe .\ASIO\Installer\BalanceRevival.iss` из корня репозитория. Установщик собран Inno Setup 6.7.4, результат появится в `ASIO\build`.

Использованы LLVM-MinGW 20251216 UCRT x86-64 и заголовки Steinberg ASIO SDK 2.3 из снимка `audiosdk/asio@496a0765b8bb9c26f764f22f9a9712a937177db2`. Укажите путь к распакованному компилятору и SDK. В сборку входят исходники DLL и тестового хоста. Лицензии зависимостей приведены в `licenses`.

```powershell
.\Build.ps1 -Sdk 'C:\path\to\asio-sdk' -Compiler 'C:\path\to\llvm-mingw\bin\x86_64-w64-mingw32-clang++.exe'
```

[ASIO SDK](https://github.com/audiosdk/asio/tree/496a0765b8bb9c26f764f22f9a9712a937177db2) · [LLVM-MinGW](https://github.com/mstorsjo/llvm-mingw/releases/tag/20251216) · [Документация WASAPI Exclusive](https://learn.microsoft.com/windows/win32/coreaudio/exclusive-mode-streams)
