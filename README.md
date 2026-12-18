# PIVOPASCAL v0.6.0 · Corner FPS

**Submit20-23 · Windows x64 · GeForce GTX 10 (Pascal)**

[Скачать ZIP](https://github.com/lex021/PIVOPASCAL/releases/download/v0.6.0/PIVOPASCAL-v0.6.0-Windows-x64.zip) · [SHA-256](https://github.com/lex021/PIVOPASCAL/releases/download/v0.6.0/PIVOPASCAL-v0.6.0-Windows-x64.zip.sha256) · [Исходники](https://github.com/lex021/PIVOPASCAL/tree/v0.6.0)

Для запуска нужны процессор с поддержкой x86-64-v3 и собственные файлы версии игры для Xbox Series. В архив входят лаунчер, библиотеки и шейдеры. Игру и озвучку нужно установить отдельно.

## Установка и обновление

1. Распакуйте ZIP в новую папку с правом записи. Сохраните старую сборку до проверки прогресса.
2. Если переходите с прошлой версии, закройте игру и сделайте резервную копию папки `data`. Скопируйте `data/7952987A/saves` в тот же каталог новой сборки. Чтобы сохранить настройки F10, перенесите и `data/7952987A/settings.ini`.
3. Запустите **Run Game Pascal.cmd** и укажите папку с `game_scarlett_master.exe` или путь к файлу. Первый запуск может занять время на подготовку кэша.

**F9** переключает компактный счётчик, подробную панель и скрытый режим. **F10** открывает настройки. Язык меню можно поменять в разделе «Управление». Обычный запуск использует сохранённые настройки. При отсутствии `settings.ini` создаётся профиль с FSR Balanced и выключенной генерацией кадров.

## Что изменилось

- Corner пропускает предварительное заполнение индексного буфера, когда шейдер сам записывает все нужные индексы. В совместимых проходах глубины и теней индексы уплотняются на GPU.
- Повторное использование временных буферов требует меньше переходов между состояниями. Heap Scatter может обработать два независимых диапазона в одной группе потоков.
- В сборке Quiet отключены подробное логирование и профилирование. Все каскады теней сохранены по умолчанию. Экспериментальный режим `LARP_SKIP_SHADOW_MESH=far` может сильно ухудшить дальние тени.

**Производительность.** Устойчивый прирост FPS относительно Turbo пока не подтверждён. Для сравнения используйте одну сцену после прогрева кэша, одинаковые настройки и выключенную генерацию кадров. [Подробнее о проверке Corner](https://github.com/lex021/PIVOPASCAL/blob/v0.6.0/docs/corner-pascal.md).

**Известная проблема.** Примерно через два часа игры возможно резкое снижение FPS. Причина пока не подтверждена.

## Варианты запуска

| Файл | Масштабирование | Генерация |
| --- | --- | --- |
| Run Game Pascal.cmd | Из настроек игры | Из настроек игры |
| Play XeSS.cmd | Intel XeSS | Выключена |
| Play XeSS MVFG 4x.cmd | Intel XeSS | MVFG ×4 |
| Play FSR MVFG 4x.cmd | AMD FSR | MVFG ×4 |

Профили Play действуют на один запуск. Для выбора в игре откройте обычный запуск и меню F10. Укажите MVFG и множитель 2x, 3x или 4x. При 4x на один отрисованный кадр приходится до трёх промежуточных. Задержка управления зависит от частоты исходных кадров. Возможны искажения на границах движущихся объектов.

При первом запуске Play XeSS лаунчер загружает [Intel XeSS SDK 3.0.2](https://github.com/intel/xess/releases/tag/v3.0.2) и проверяет SHA-256 архива и файлов. Для установки без сети выполните в PowerShell `./Install-XeSS.ps1 -Archive 'D:\XeSS_SDK_3.0.2.zip'`. Существующие файлы в папке xess не заменяются.

Код MVFG и HLSL адаптирован из [Amer](https://github.com/MorizBrasco/amer/tree/4091d57837b94cbed96f1c859ddc833feba170c4). Вывод кадров и отделение интерфейса адаптированы из [pascalvodka v0.8.2](https://github.com/CheatoOfficial/pascalvodka/tree/v0.8.2) и [v0.9.0](https://github.com/CheatoOfficial/pascalvodka/tree/v0.9.0).

Ambient Specular основан на работе [cgz12345](https://github.com/cgz12345/vodka-legacy).

## Quick start

Extract **PIVOPASCAL-v0.6.0-Windows-x64.zip** to a new writable folder. With the game closed, back up your previous `data` folder. Copy `data/7952987A/saves` and optionally `settings.ini` from the same profile to the new location. Run **Run Game Pascal.cmd** and select the folder containing your own Xbox Series `game_scarlett_master.exe`. The first run builds local caches.

Press **F9** to cycle through compact, detailed and hidden statistics. Use **F10** for settings. The optional **Play** scripts select XeSS or MVFG for one session. The first XeSS launch downloads and verifies the Intel SDK. Frame generation can introduce visual artifacts. A sustained FPS improvement over Turbo has yet to be verified. Frame rate may drop after about two hours of play.

Built on [vodka-gtx10](https://github.com/CrazzyScorpion/vodka-gtx10/tree/aae0a7d6ac622f2ab58e1dfe39f9834720f67f79), [Vodka](https://github.com/skuza-oss/vodka) and [LARP](https://github.com/larpcity/larp). [Corresponding source](https://github.com/lex021/PIVOPASCAL/tree/v0.6.0). See LICENSE and the bundled third-party notices.

## Build Corner FPS

Install the Windows MSVC toolchain and the dependencies in [the upstream guide](README.upstream.md). Run this command from the repository root in PowerShell.

```powershell
cargo build --release --locked --target x86_64-pc-windows-msvc -p larp --bin vodka --no-default-features --features quiet
```

The executable is `target/x86_64-pc-windows-msvc/release/vodka.exe`. The portable launcher and initial profile are in [distribution/submit20](distribution/submit20). To try your build, extract the release ZIP into a separate directory and replace its `vodka.exe`. Keep the bundled runtime libraries, shaders and license files.
