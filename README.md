# PIVOPASCAL v0.3.0 · Submit20 Ambient Soft

Сборка для Windows x64 и NVIDIA GeForce GTX 10 (Pascal). Для запуска нужен процессор с поддержкой x86-64-v3 и собственные файлы версии игры для Xbox Series. Игра в архив не входит.

## Что изменилось в v0.3.0

- Ambient Specular и Ambient Soft смягчают пересвет в дневных интерьерах на Pascal. Отдельные яркие блики на тканях и краткий пересвет при выходе на улицу ещё возможны.
- Добавлены динамическое распределение задач рендера, повторное использование дескрипторов и блоков GPU-запросов, пакетная обработка текстур и прогрев кэша драйвера.
- Обновлены управление мышью и клавиатурой, подсказки и профили компиляции шейдеров.
- Сохранён режим Hybrid с Submit Ahead. Lighting Split и Phase 11 Split выключены. Прирост FPS относительно v0.2.0 не измерялся.

Ambient Specular основан на работе [cgz12345](https://github.com/cgz12345/vodka-legacy). Для чистой установки распакуйте ZIP в новую папку. Для переноса прогресса сначала сделайте резервную копию папки **data**.

## Как запустить

1. Скачайте **PIVOPASCAL-v0.3.0-Windows-x64.zip** из раздела Assets и распакуйте в отдельную папку с правом записи.
2. Запустите **Run Game Pascal.cmd**.
3. Введите путь к папке, где лежит `game_scarlett_master.exe`, или путь к самому файлу. Нажмите Enter.

На первом запуске создаётся локальный кэш шейдеров и пайплайнов. Сохранения и настройки находятся в папке `data`. Перед обновлением сохраните копию этой папки.

## Что входит в сборку

- Submit Ahead и пакетная обработка геометрии Hybrid с 24 окнами по 32 МиБ.
- Фиолетово-оранжевое меню F10. При первом запуске на русской Windows включается русский, на остальных системах английский. Изменить язык можно в разделе «Управление».
- F9 переключает режимы статистики. Расширенная панель показывает модели CPU и GPU, память игры и общий объём ОЗУ.
- Начальные настройки — 1920×1080, FSR Performance, резкость 0,3. Генерация кадров и подробное логирование отключены.

## Quick start

Extract **PIVOPASCAL-v0.3.0-Windows-x64.zip** to a writable folder. Run **Run Game Pascal.cmd** and enter the directory containing your own Xbox Series game files or the full path to `game_scarlett_master.exe`. The first run builds local caches. Use F9 for statistics and F10 for settings. Choose English or Russian under Controls. Back up `data` before updating.

Built on [vodka-gtx10](https://github.com/CrazzyScorpion/vodka-gtx10/tree/aae0a7d6ac622f2ab58e1dfe39f9834720f67f79), [Vodka](https://github.com/skuza-oss/vodka) and [LARP](https://github.com/larpcity/larp). [Corresponding source](https://github.com/lex021/PIVOPASCAL/tree/v0.3.0). See LICENSE and the bundled third-party notices.

## Build Submit20

Use the Windows MSVC toolchain and the dependencies listed in [the upstream guide](README.upstream.md). From the repository root in PowerShell run

```powershell
$env:RUSTFLAGS = '-C target-cpu=x86-64-v3'
cargo build --release --locked -p larp --target x86_64-pc-windows-msvc
```

The executable is in `target/x86_64-pc-windows-msvc/release`. The portable launcher and initial profile are in `distribution/submit20`. The release ZIP includes the runtime DLLs and compiled GTX 10 shader replacements. For a local rebuild, extract the package and replace vodka.exe with your build. The upstream packaging script has its own compiler settings.
