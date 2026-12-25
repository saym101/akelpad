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

- `AkelFiles/Plugs/Coder/Plugs/Coder/`: добавлены `sh.coder`, `md.coder`, `yaml.coder`; в `sh.coder` служебные фолды скрыты из списка CodeFold (остались только `function`).

## Структура

- `AkelPad.c`, `Edit.c`, `AkelEdit/` — ядро редактора
- `AkelFiles/Plugs/<Плагин>/Source` — исходники плагинов, `AkelFiles/Plugs/<Плагин>/Plugs` — runtime-файлы плагина
- `scripts/build.ps1` — сборка x64
