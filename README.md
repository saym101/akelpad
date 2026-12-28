# AkelPad (форк)

Личный форк текстового редактора AkelPad для Windows.

- База: SVN trunk `r4554` (версия 4.10.0 dev, 04.12.2026), исходники с `https://svn.code.sf.net/p/akelpad/codesvn/trunk/akelpad_4/`
- Лицензия: BSD (см. исходный проект)
- Цель: быстрый лёгкий редактор для `.txt`/`.md`, плюс Markdown-превью, панель форматирования, diff, проверка YAML, просмотр XML-деревом

## Сборка (x64, MinGW-w64)

Нужен w64devkit (GCC + make): путь по умолчанию `C:\Dev\tools\w64devkit\w64devkit\bin`.

```powershell
.\scripts\build.ps1
```

Собрать и обновить тестовый портативный стенд:

```powershell
.\scripts\build.ps1 -Stage C:\Dev\akelpad-research\dist-x64 -ScriptsDll C:\Dev\akelpad-research\plugsx64\Plugs\Scripts.dll
```

Что собирается: `AkelPad.exe`, языковые модули `Russian.dll`/`English.dll`, плагины с MinGW makefile (Coder, ContextMenu, Explorer, ToolBar и др.).
`Scripts.dll` под MinGW не собирается (нужны MIDL/ML64) — берётся готовый x64 из PlugsPack.

## Отличия от апстрима

- `AkelFiles/Plugs/Coder/Plugs/Coder/`: добавлены `sh.coder`, `md.coder`, `yaml.coder`, `csv.coder`, `conf.coder`, `log.coder`; в `sh.coder` служебные фолды скрыты из списка CodeFold (остались только `function`). В `md.coder` заголовки подсвечиваются и сворачиваются как после пробела, так и после табуляции.
- Для больших логов в `Coder.ini` стенда увеличено `CharsLimit` (до 20 000 000 символов), иначе файлы больше 1 млн символов остаются без подсветки.
- В `AkelPad.ini` стенда включено `SingleOpenProgram=1` (при `MDI=1`): файлы, открываемые из Проводника или командной строки, открываются во вкладках уже запущенного AkelPad, а не в новых окнах.
- `scripts/shell/install_shell64.cmd` и `uninstall_shell64.cmd` (копируются в папку рядом с `AkelPad.exe`): добавляют/удаляют пункт «Open in AkelPad» в контекстное меню файлов и «Open AkelPad here» для фона папок (HKCU, без прав администратора).
- `config/ToolBar.txt` + `config/ToolBar.ini`: компактная панель в одну строку как у Notepad3 (файл, буфер, поиск, масштаб, перенос). Для файлов `.md` автоматически появляется вторая строка форматирования Markdown.
- `AkelFiles/Plugs/ToolBar/Source/ToolBar.c`: условные ряды (`SET(64, If(...))`) пересчитываются после старта и при переключении документов.
- `AkelFiles/Plugs/Scripts/Plugs/Scripts/Markdown.js`: форматирование Markdown (жирный, курсив, зачёркнутый, код, блок кода, H1–H3, списки, цитата, ссылка, таблица, разделитель). Скрипт в UTF-16LE.
- `AkelFiles/ICO/Markdown/`: 14 иконок 16×16 для кнопок Markdown.
- `AkelFiles/Plugs/MdPreview/`: плагин предпросмотра Markdown (dock-панель слева, встроенный WebBrowser/IE, обновление по таймеру 250 мс). Показывается только для `.md`/`.markdown`/`.mdown`/`.mkdn`; для остальных файлов скрывается. Превью синхронизировано с курсором: строка под курсором прокручивается в центр панели.
- Во всех makefile плагинов добавлен `-fno-strict-aliasing`: без него GCC 16 ломал разбор параметров `MethodFunc.h` (не работали кнопки ToolBar с `Command(...)` и пункты меню ContextMenu).
- `AkelFiles/Plugs/Diff/`: построчное сравнение **активной вкладки с вкладкой слева** (как ComparePlus в Notepad++), прямо внутри окна AkelPad — поверх области редактора открывается двухколоночный просмотр с выравниванием строк, номерами строк и подсветкой различий (красный — удалено, зелёный — добавлено), прокрутка общая. Повторное нажатие кнопки или переключение вкладки закрывает режим. Ведущие пробелы/табы в начале строк при сравнении игнорируются (отступы не считаются различием), сами строки показываются как есть.
- `AkelFiles/Plugs/YamlCheck/`: проверка активного `.yaml`/`.yml` (кнопка «Проверить YAML» в первом ряду панели). Проверяет структуру блоков и отступов, табуляцию в отступе, дубликаты ключей, незакрытые кавычки/скобки, `: ` в значении без кавычек, блочные скаляры и flow-коллекции; выводит список ошибок с номерами строки/столбца в dock-панели слева, клик по ошибке переводит курсор в редакторе на нужную позицию. Для файлов с Windows CRLF показывает предупреждение (для Linux-конфигов лучше LF: `Правка → Формат перевода строки → Unix`).
- `AkelFiles/Plugs/Scripts/Plugs/Scripts/CopyLF.js` (кнопка «Копировать в буфер с LF»): копирует выделение (или весь документ, если ничего не выделено) в буфер обмена с Unix-переводами строк LF — чтобы вставка в SSH-консоль/конфиг Linux не добавляла `\r`.
- `scripts/make-toolbar-ini.ps1`, `scripts/make-md-icons.ps1`, `scripts/make-diff-icon.ps1`, `scripts/make-tool-icons.ps1` — генераторы `ToolBar.ini` и иконок.

Проверка скрипта форматирования без AkelPad:

```powershell
node tests/markdown-script.test.js
```

## Структура

- `AkelPad.c`, `Edit.c`, `AkelEdit/` — ядро редактора
- `AkelFiles/Plugs/<Плагин>/Source` — исходники плагинов, `AkelFiles/Plugs/<Плагин>/Plugs` — runtime-файлы плагина
- `scripts/build.ps1` — сборка x64
