# AkelPad Fork — «Блокнот для .md и не только»

[Русский](#русский) · [English](#english)

---

## Русский

Личный лёгкий форк текстового редактора **AkelPad** для Windows: быстрый запуск, минимум памяти, `.txt` / `.md` и код, без Electron и тяжёлых библиотек.

> **В основе — AkelPad** — открытый редактор под лицензией BSD.  
> Исходный проект: [AkelPad](https://sourceforge.net/projects/akelpad/), SVN trunk `r4554` (4.10.0 dev, 04.12.2026). Всё, что ниже, — доработки форка поверх него.

### Что добавлено и изменено

- **Markdown-панель форматирования** — вторая строка инструментов для `.md` (жирный, курсив, зачёркнутый, код, блок кода, H1–H3, списки, цитата, ссылка, таблица, разделитель). Скрипт: `AkelFiles/Plugs/Scripts/Plugs/Scripts/Markdown.js`.
- **Единая правая панель `SidePanel`** с вкладками внизу: **Файлы · Просмотр · XML · YAML · Структура**.
  - `Просмотр` — встроенный предпросмотр Markdown (WebBrowser/IE), синхронизирован с курсором по строке; открывается только по кнопке/вкладке, при переключении документа закрывается.
  - `XML` — дерево XML: элементы с атрибутами, текст, комментарии, `CDATA`, `<?...?>`, `<!DOCTYPE>`; клик по узлу переводит курсор в редактор, курсор в тексте выделяет узел.
  - `YAML` — проверка активного `.yaml`/`.yml`: отступы, табуляция, дубликаты ключей, кавычки/скобки, двоеточия в значениях, блочные скаляры, flow-коллекции; ошибки со строкой/столбцом, клик переводит к месту ошибки; предупреждение о CRLF.
  - `Структура` — список функций/заголовков по данным `AEM_GETFOLDSTACK` (CodeFold), клик переходит к строке; все уровни раскрыты.
  - `Файлы` — дерево проекта или папки текущего файла (полный путь в корне дерева). Папки + `.md`; файлы, не указанные ссылками в корневом `INDEX.md`, помечаются иконкой.
- **Проекты и `INDEX.md`** — `Файл → Открыть проект…` и кнопка на панели. При выборе папки открывается корневой `INDEX.md` (или предлагается создать его с заголовком `# <имя папки>` и курсором на 3-й строке). Автосоздаётся только корневой `INDEX.md`; содержимое без согласия не меняется. В контекстном меню дерева: «Открыть как проект», «Добавить в избранное», «Открыть», «Обновить», «Открыть папку в Проводнике».
- **Избранное** поддерживает и файлы, и папки проектов: выбор папки в избранном открывает её как проект.
- **Автовыбор вкладки по расширению**: `.md` → «Структура», `.xml` и родственные → «XML», `.yaml`/`.yml` → «YAML». Для обычных текстовых файлов вне проекта панель скрывается; при закрытии последнего документа тоже. Кнопка «Показать/скрыть боковую панель» — в конце основной панели инструментов.
- **Diff** — сравнение активной вкладки с вкладкой слева прямо в окне редактора (двухколоночный HTML-просмотр, общая прокрутка, номера строк, подсветка различий); ведущие отступы игнорируются. Кнопка в основной панели.
- **Подсветка и CodeFold**: `md.coder` (заголовки `#`–`######` различаются цветом/фоном/начертанием, работают и с пробелом, и с табуляцией), `sh.coder` (POSIX-функции), `yaml.coder`, `csv.coder`, `conf.coder`, `log.coder`, `txt.coder`; тема `Fork Light` (`scripts/coder-vivid-theme.py`).
- **Запуск во внешней программе** — кнопка «Запустить в связанной программе» (`RunFile.dll`): `ShellExecute` по системному сопоставлению (`.bat`/`.cmd` → консоль, `.html` → браузер и т.д.); при изменённом файле предлагает сохранить.
- **Копирование с LF** — кнопка «Копировать в буфер с LF (для Linux)» (`CopyLF.js`): выделение или весь документ копируется с Unix-переводами строк, без `\r`.
- **Таблицы (`TableEdit`)** — кнопка «Редактор таблиц» (`TableEdit::Main`, 1) открывает диалог-сетку (по умолчанию 5×20; существующая GFM/HTML-таблица под курсором или выделенная таблица открывается для правки): добавление/удаление строк и столбцов, объединение и разъединение ячеек (клик по первой, Shift+клик по последней), выравнивание Л/Ц/П, цвет ячеек, ширина столбца. Сохранение — в Markdown (GFM) или HTML-таблицу (`<table>` с цветами, объединениями и шириной столбцов). Кнопка «Выровнять выделенные строки по столбцам» (`TableEdit::Main`, 2) выравнивает выделенные строки по табам или 2+ пробелам (одиночный пробел остаётся внутри ячейки) — удобно для «рваных» списков в `.txt`/`.md`.
- **Один экземпляр и вкладки**: `SingleOpenProgram=1`, `SingleOpenFile=1` — файлы открываются вкладками в одном окне, повторное открытие активирует существующую вкладку.
- **Пропавший файл**: если файл удалён или переименована его папка, вкладка остаётся, на иконке появляется красная точка; `Ctrl+S` пересоздаёт файл по тому же пути; при закрытии предлагается сохранить.
- **Сохранение нового файла**: имя подставляется из первой строки (отбрасывается всё до первой буквы, недопустимые символы заменяются пробелами, имя без расширения ограничено 20 символами, добавляется `.md`); новые файлы — UTF-8 без BOM; расширение по умолчанию — `.md`.
- **Контекстное меню Проводника**: `scripts/shell/install_shell64.cmd` / `uninstall_shell64.cmd` — «Open in AkelPad» для файлов и «Open AkelPad here» для фона папки (HKCU, без администратора).

### Сборка (x64, MinGW-w64)

Нужен портативный [w64devkit](https://github.com/skeeto/w64devkit) (GCC + make). Путь по умолчанию: `C:\Dev\tools\w64devkit\w64devkit\bin`. PowerShell 5+, Node.js — только для теста скрипта Markdown.

```powershell
.\scripts\build.ps1
```

Собрать и обновить портативный стенд (пример):

```powershell
.\scripts\build.ps1 -Stage C:\Dev\akelpad-research\dist-x64 `
  -ScriptsDll C:\Dev\akelpad-research\plugsx64\Plugs\Scripts.dll
```

Что собирается: `AkelPad.exe`, языковые модули `Russian.dll` / `English.dll`, плагины с MinGW makefile (`Coder`, `ContextMenu`, `ToolBar`, `Diff`, `MdPreview`, `YamlCheck`, `XmlTree`, `SidePanel`, `RunFile`, `TableEdit` и др.).
`Scripts.dll` под MinGW не собирается (нужны MIDL/ML64) — берётся готовый x64 из PlugsPack или указывается через `-ScriptsDll`.

Проверка скрипта Markdown без редактора:

```powershell
node tests/markdown-script.test.js
```

### Структура репозитория

- `AkelPad.c`, `Edit.c`, `Edit.h`, `AkelEdit/` — ядро редактора и движок AkelEdit (исходный AkelPad + правки форка).
- `AkelFiles/Plugs/<Плагин>/Source` — исходники плагинов; `AkelFiles/Plugs/*/Plugs` — runtime-файлы плагинов (скрипты, синтаксисы, ini).
- `AkelFiles/ICO/` — иконки панели инструментов и плагинов.
- `config/ToolBar.txt`, `config/ToolBar.ini` — читаемое описание и сгенерированная панель инструментов.
- `scripts/` — сборка, генераторы `ToolBar.ini`/иконок, тема Coder, скрипты контекстного меню Проводника.
- `tests/` — тесты скрипта Markdown.

Сборочные артефакты (`*.o`, `*.dll`, `*.exe`, `*.res`) в репозиторий не входят и перечислены в `.gitignore`. Портативные стенды и пользовательские `AkelPad.ini` / `Coder.ini` / `ContextMenu.ini` лежат вне репозитория.

### Лицензия и благодарности

- **AkelPad** — © Shengalts Aleksander aka Instructor и участники проекта, лицензия BSD.
- Плагины и код форка — на условиях той же лицензии BSD.
- Спасибо автору AkelPad за отличный лёгкий редактор, а также авторам `Coder`, `ContextMenu`, `ToolBar`, `Scripts` и других плагинов, на которых построен форк.

---

## English

A lightweight personal fork of **AkelPad** for Windows: fast startup, low memory usage, `.txt` / `.md` and code editing, no Electron, no heavy dependencies.

> **Based on AkelPad**, an open-source editor under the BSD license.  
> Upstream: [AkelPad](https://sourceforge.net/projects/akelpad/), SVN trunk `r4554` (4.10.0 dev, 2026-12-04). Everything below is fork work on top of it.

### What was added / changed

- **Markdown formatting toolbar** — a second toolbar row for `.md` (bold, italic, strikethrough, inline code, code block, H1–H3, lists, quote, link, table, horizontal rule). Script: `AkelFiles/Plugs/Scripts/Plugs/Scripts/Markdown.js`.
- **Unified right side panel `SidePanel`** with bottom tabs: **Files · Preview · XML · YAML · Structure**.
  - `Preview` — embedded Markdown preview (WebBrowser/IE), scroll-synced with the caret line; opened explicitly via its tab/button and closed when switching documents.
  - `XML` — XML tree with attributes, text, comments, `CDATA`, `<?...?>`, `<!DOCTYPE>`; clicking a node jumps to its line/column, moving the caret highlights the matching node.
  - `YAML` — validation of the active `.yaml`/`.yml`: indentation, tabs, duplicate keys, quotes/brackets, unquoted `: `, block scalars, flow collections; errors with line/column and click-to-jump; CRLF warning.
  - `Structure` — functions/headings from AkelEdit's `AEM_GETFOLDSTACK` (CodeFold) with click-to-line navigation; all levels expanded.
  - `Files` — project tree or the current file's folder (full path as root). Folders + `.md` files; files not referenced by the root `INDEX.md` get a marker icon.
- **Projects and `INDEX.md`** — `File → Open Project…` and toolbar button. Picking a folder opens its root `INDEX.md` (or offers to create one with `# <folder name>` and caret on line 3). Only the root `INDEX.md` is auto-created, never edited without consent. Tree context menu: “Open as project”, “Add to favorites”, “Open”, “Refresh”, “Open folder in Explorer”.
- **Favorites** supports both files and project folders; selecting a folder opens it as a project.
- **Extension-driven tab selection**: `.md` → Structure, `.xml` and friends → XML, `.yaml`/`.yml` → YAML. The panel is hidden for plain text files outside a project and when the last document is closed. “Show/hide side panel” button sits at the end of the main toolbar.
- **Diff** — compare the active tab with the tab to its left inside the editor window (two-column HTML view, shared scrolling, line numbers, diff highlighting); leading indentation is ignored.
- **Highlighting and CodeFold**: `md.coder` (heading levels `#`–`######` differ by color/background/weight; space and tab after hashes work), `sh.coder` (POSIX functions), `yaml.coder`, `csv.coder`, `conf.coder`, `log.coder`, `txt.coder`; `Fork Light` theme (`scripts/coder-vivid-theme.py`).
- **Run in external application** — “Run in associated application” (`RunFile.dll`): `ShellExecute` through the system association (`.bat`/`.cmd` → console, `.html` → default browser, etc.); offers to save a modified file first.
- **Copy with LF** — “Copy to clipboard with LF (for Linux)” (`CopyLF.js`): copies the selection or whole document with Unix LF only, no `\r`.
- **Tables (`TableEdit`)** — the “Table editor” button (`TableEdit::Main`, 1) opens a grid dialog (5×20 by default; an existing GFM/HTML table under the caret or selected is opened for editing): add/delete rows and columns, merge/split cells (click first cell, Shift+click last), align left/center/right, cell color, column width. Saves as Markdown (GFM) or an HTML table (`<table>` with colors, merges and column widths). The “Align selected lines by columns” button (`TableEdit::Main`, 2) aligns selected lines by tabs or 2+ spaces (a single space stays inside the cell) — handy for ragged lists in `.txt`/`.md`.
- **Single instance / tabs**: `SingleOpenProgram=1`, `SingleOpenFile=1` — files open as tabs in one window, reopening an already open file activates its tab.
- **Missing files**: if a file is deleted or its folder renamed, the tab stays open with a red-dot icon; `Ctrl+S` recreates the file at the same path; closing the tab prompts to save.
- **Saving new files**: name is suggested from the first line (everything before the first letter is dropped, invalid characters become spaces, base name limited to 20 characters, `.md` appended); new files are UTF-8 without BOM; default extension is `.md`.
- **Explorer context menu**: `scripts/shell/install_shell64.cmd` / `uninstall_shell64.cmd` add “Open in AkelPad” for files and “Open AkelPad here” for folder background (HKCU, no admin required).

### Build (x64, MinGW-w64)

Requires portable [w64devkit](https://github.com/skeeto/w64devkit) (GCC + make). Default path: `C:\Dev\tools\w64devkit\w64devkit\bin`. PowerShell 5+; Node.js only for the Markdown script tests.

```powershell
.\scripts\build.ps1
```

Build and stage a portable test directory:

```powershell
.\scripts\build.ps1 -Stage C:\Dev\akelpad-research\dist-x64 `
  -ScriptsDll C:\Dev\akelpad-research\plugsx64\Plugs\Scripts.dll
```

Built targets: `AkelPad.exe`, language modules `Russian.dll` / `English.dll`, and plugins with a MinGW makefile (`Coder`, `ContextMenu`, `ToolBar`, `Diff`, `MdPreview`, `YamlCheck`, `XmlTree`, `SidePanel`, `RunFile`, `TableEdit`, etc.).
`Scripts.dll` is not built by MinGW (requires MIDL/ML64) — use the prebuilt x64 binary from PlugsPack via `-ScriptsDll`.

Markdown script tests:

```powershell
node tests/markdown-script.test.js
```

### Repository layout

- `AkelPad.c`, `Edit.c`, `Edit.h`, `AkelEdit/` — editor core and AkelEdit engine (upstream AkelPad + fork changes).
- `AkelFiles/Plugs/<Plugin>/Source` — plugin sources; `AkelFiles/Plugs/*/Plugs` — runtime plugin files (scripts, syntax files, ini).
- `AkelFiles/ICO/` — toolbar and plugin icons.
- `config/ToolBar.txt`, `config/ToolBar.ini` — readable toolbar source and generated toolbar config.
- `scripts/` — build script, `ToolBar.ini`/icon generators, Coder theme, Explorer context-menu scripts.
- `tests/` — Markdown script tests.

Build artifacts (`*.o`, `*.dll`, `*.exe`, `*.res`) are not committed and are listed in `.gitignore`. Portable test directories and user-specific `AkelPad.ini` / `Coder.ini` / `ContextMenu.ini` live outside the repository.

### License and credits

- **AkelPad** — © Shengalts Aleksander aka Instructor and contributors, BSD license.
- Fork code and plugins are distributed under the same BSD license.
- Thanks to the AkelPad author for a great lightweight editor, and to the authors of `Coder`, `ContextMenu`, `ToolBar`, `Scripts` and other plugins the fork builds upon.
