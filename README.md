# PIVOPASCAL v0.5.0

Сборка для Windows x64 и NVIDIA GeForce GTX 10 (Pascal). Для запуска нужен процессор с поддержкой x86-64-v3 и собственные файлы версии игры для Xbox Series. Игра в архив не входит.

## Submit20-22 · Windows x64

[Скачать ZIP](https://github.com/lex021/PIVOPASCAL/releases/download/v0.5.0/PIVOPASCAL-v0.5.0-Windows-x64.zip) · [SHA-256](https://github.com/lex021/PIVOPASCAL/releases/download/v0.5.0/PIVOPASCAL-v0.5.0-Windows-x64.zip.sha256) · [Исходники](https://github.com/lex021/PIVOPASCAL/tree/v0.5.0)

**Известная проблема.** Примерно через два часа игры FPS может резко снизиться. Причина пока не подтверждена. Перед долгой сессией сохраните прогресс. Для диагностики запустите в PowerShell `./Start-Submit20.ps1 -MemoryReport`. Отчёт о памяти появится в папке `logs`.

### Производительность

На GTX 1070 Ti 8 ГБ с Ryzen 7 3800X и 32 ГБ ОЗУ игрок наблюдал около **20 FPS** в отдельных сценах при 1920×1080 с FSR Balanced без генерации кадров. Это ориентир для конкретных сцен. Средний FPS за маршрут и 1% low для этой версии пока не измерены.

| Режим | Результат ручного сравнения |
| --- | --- |
| Все каскады теней, по умолчанию | Лучше сохраняются тени вдали |
| Пропуск дальних каскадов Mesh | Местами около +1 FPS при заметной потере качества теней |

### Что изменилось с v0.4.0

- Исправлен чёрный экран после подготовки пайплайнов, проявлявшийся в промежуточной сборке 21.
- Подготовка команд адаптируется к длине очереди. Повторно используются таблицы ресурсов и дескрипторы.
- Обновления текстур выполняются пакетами. Обработка mip-уровней может завершаться вне потока отправки команд.
- Heap Scatter объединяет подходящие загрузки. Совместимые копирования используют общий список команд.
- Сохранены Ambient Soft, русское меню и управление мышью и клавиатурой.

### Установка

Распакуйте ZIP в новую папку с правом записи. Запустите **Run Game Pascal.cmd** и укажите папку с `game_scarlett_master.exe`. Для переноса прогресса закройте игру, сделайте резервную копию `data` и скопируйте `data/7952987A/saves` из предыдущей сборки. Игровые файлы в ZIP не входят.

Для эксперимента с дальними тенями выполните в CMD в папке сборки

```bat
set "LARP_SKIP_SHADOW_MESH=far"
call "Run Game Pascal.cmd"
```

Обычный запуск из Проводника сохраняет все каскады, если переменная не задана в системе.

## Что входит в сборку

- Submit Ahead и пакетная обработка геометрии Hybrid с 24 окнами по 32 МиБ.
- Фиолетово-оранжевое меню F10. При первом запуске на русской Windows включается русский, на остальных системах английский. Изменить язык можно в разделе «Управление».
- F9 переключает режимы статистики. Расширенная панель показывает модели CPU и GPU, память игры и общий объём ОЗУ.
- Начальные настройки — 1920×1080, FSR Balanced, резкость 1. Генерация кадров и подробное логирование отключены.

Ambient Specular основан на работе [cgz12345](https://github.com/cgz12345/vodka-legacy).

## Quick start

Frame rate may drop after about two hours of play. All shadow cascades are enabled by default.

Extract **PIVOPASCAL-v0.5.0-Windows-x64.zip** to a writable folder. Run **Run Game Pascal.cmd** and enter the directory containing your own Xbox Series game files or the full path to `game_scarlett_master.exe`. The first run builds local caches. Use F9 for statistics and F10 for settings. Choose English or Russian under Controls. Back up `data` before updating.

Built on [vodka-gtx10](https://github.com/CrazzyScorpion/vodka-gtx10/tree/aae0a7d6ac622f2ab58e1dfe39f9834720f67f79), [Vodka](https://github.com/skuza-oss/vodka) and [LARP](https://github.com/larpcity/larp). [Corresponding source](https://github.com/lex021/PIVOPASCAL/tree/v0.5.0). See LICENSE and the bundled third-party notices.

## Build Submit20

Use the Windows MSVC toolchain and the dependencies listed in [the upstream guide](README.upstream.md). From the repository root in PowerShell run

```powershell
cargo build --release --locked -p larp --target x86_64-pc-windows-msvc
```

The executable is in `target/x86_64-pc-windows-msvc/release`. The portable launcher and initial profile are in `distribution/submit20`. The release ZIP includes the runtime DLLs and compiled GTX 10 shader replacements. For a local rebuild, extract the package and replace vodka.exe with your build. The upstream packaging script has its own compiler settings.
