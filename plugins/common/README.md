# Shared user interface / Interfaz común

`omt_ui_common` (static library): what the editors of OMT Receive, OMT Receive Multi and OMT Send share. MIT license, except the author's mark and the OMT logo (see `resources/NOTICE.md`).

| File | What |
|---|---|
| `include/omt_ui/theme.h` | Colours of the dark and light themes |
| `include/omt_ui/widgets.h` | OMT logo, menus, sliders, numbers that can be typed, meters, channel map, author's mark |
| `include/omt_ui/editor_base.h` | Base class of the editors: window, header, status, notice, footer, themes, language |
| `include/omt_ui/strings.h` | `tr(Str::key)`: texts in the current language |
| `lang/*.inc` | The texts, one file per language |
| `source/platform_*.cpp` | The only operating system calls (system language, settings folder) |
| `source/text_input_win.cpp` | Windows: while a text field is in use, the typing keys go to it before the DAW sees them (accents, letters that are shortcuts) |

## Add a language / Agregar un idioma

You only need a text editor, and one line of code. Example: Portuguese (`pt`).

1. Copy `lang/en.inc` to `lang/pt.inc` and translate the texts between quotes. Keep the keys. `{0}`, `{1}`… are values: keep them all, in any order. Save as UTF-8.
2. In `source/strings.cpp`, copy the function `spanish()` as `portuguese()` with `#include "../lang/pt.inc"`, and add `{{"pt", "Português"}, portuguese()},` to the list in `entries()`.
3. Add `lang/pt.inc` to `CMakeLists.txt`.
4. Build and run `ctest -R omt_ui_common_test` (missing texts, wrong `{n}`). To check that everything fits, add `"pt"` to the languages in `receive_snapshot.cpp` and `send_snapshot.cpp` and run them: they list every text that does not fit.

A text without translation is shown in English. With *Auto*, the new language is used on any system in that language.

Solo hace falta un editor de texto y una línea de código: copiar `lang/en.inc`, traducir los textos entre comillas sin tocar las claves ni los `{0}`, y registrar el idioma en `source/strings.cpp` y `CMakeLists.txt`. Lo que falte se muestra en inglés.

**Always in English:** parameter names and values shown by the DAW (automation), bus names, and the default source names ("DAW Audio", "Multitrack"), so projects do not depend on the language. Error details from libomt come as they are.

## Language setting / Idioma elegido

The menu next to the theme button: *Auto*, *English*, *Español*. It applies at once to every open editor of the DAW, and to all projects. It is stored in `settings.ini` (`language=auto|en|es`):

- Windows: `%APPDATA%\OMT Audio Bridge\`
- macOS: `~/Library/Application Support/OMT Audio Bridge/`

## Display scale / Escala de pantalla

The window follows the scale that the DAW gives through `IPlugViewContentScaleSupport` (Windows, 125 %, 150 %…). Write every position for 100 %: `EditorBase` zooms the whole frame. The scale is limited so that the window fits in the monitor with the DAW's frame around it (`fittingScale()` in `include/omt_ui/screen_scale.h`); the limit never goes below 100 %. A DAW that does not give it shows the window at 100 %.

## Write an editor / Hacer un editor

Derive from `EditorBase`, add the controls in `buildContent()` and refresh them in `updateContent()` (20 times per second). Forget the view pointers in `contentRemoved()`: the views are built again when the language changes. A new text is a new line in `lang/en.inc` and `lang/es.inc`.
