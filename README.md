# Kalamus

A Markdown editor for KDE Plasma that formats your text as you write.

If you've used Typora, the idea will feel familiar: one pane, styled as you type, with the
Markdown syntax out of the way. Kalamus is built natively for KDE with Qt 6 and KDE
Frameworks 6, it's free software (GPL-3.0-or-later), and your file stays exactly the
Markdown you wrote.

Named after the *calamus*, the reed pen scribes wrote with.

![Typing a note in Kalamus: the Markdown formats itself as you write, and its markers hide when you leave the line](docs/typing.gif)

![Kalamus editing a document with headings, a task list, a table, a formula and Python code](docs/screenshot.png)

<details>
<summary>In dark mode</summary>

![The same document in Breeze Dark](docs/screenshot-dark.png)

</details>

## Features

**Writing**
- Live formatting in the editor itself, with no separate preview pane: headings
  (`#` and underlined `===` / `---`, also over several lines), bold, italic,
  strikethrough, inline code, links, lists, task lists and quotes, including lists
  inside quotes. Emphasis and code may span lines.
- Markdown syntax hides except on the line you are editing; the file on disk stays
  plain Markdown, exactly as you wrote it. Turn off View → WYSIWYG Editing (Ctrl+/)
  to see and edit the full Markdown source on every line.
- Enter continues lists and quotes, Tab and Shift+Tab indent list items, and the
  Format menu and toolbar wrap or unwrap the selection.

**Tables, math, images and code**
- Tables drawn as grids when the cursor is elsewhere; inside one, aligned source with
  spreadsheet-style keys, a Table menu and right-click actions (add or delete rows and
  columns, align columns, tidy the table).
- Math: `$…$` and `$$…$$` drawn as formulas, LaTeX source while you edit them, and a
  red underline on formulas that don't parse.
- Images drawn in place (local files, the web and `data:` URLs), scaled to the text
  width. Paste an image or drop image files and they are saved in an `assets/` folder
  next to the document; missing images get a red underline.
- Code blocks coloured by KSyntaxHighlighting, the engine behind Kate (300+
  languages), on a full-width background.

**Finding your way**
- Files panel showing the Markdown files in a folder, and an Outline panel of
  headings: click one to jump to it, and the current section is highlighted.
- Find and replace in a bar under the page: live search, match count, match case,
  whole words, regular expressions with `\1` in replacements, Replace All as one
  undo step. Matches are highlighted in tables too.
- Recent files (File → Open Recent), also listed in Plasma's Recent Files; the last
  file reopens at the next start unless you closed it.
- Word and character count in the status bar, for the document or the selection,
  counted in the text as it reads (markers and link addresses don't count).

**Checking and sharing**
- Spell checking with Sonnet, of prose only (never code, math, links or paths), with
  suggestions, Add to Dictionary and Ignore on right-click.
- Export to HTML (math via KaTeX) and PDF (built in, code in colour, formulas and
  images included), or to Word and ODT with [pandoc](https://pandoc.org).

**KDE through and through**
- Breeze colours and Plasma fonts; a light/dark switch at the bottom left, or any
  colour scheme in Settings.
- KXmlGui menus, toolbars and configurable shortcuts; standard KDE dialogs.
- Settings for colour scheme, text and code fonts, a comfortable reading width,
  spelling, and whether to load images from the web.

## Principles

- **Your file is the truth.** The editor shows the Markdown source styled like the
  finished page. It never rewrites your Markdown behind your back.
- **Syntax gets out of the way.** Markers such as `#`, `**` and `[](url)` are hidden
  except on the line you are editing.
- **KDE first.** Breeze colours, Plasma fonts, KXmlGui menus/toolbars/shortcuts,
  single-click setting, standard dialogs.

## Install

**Flatpak:** download `kalamus-0.2.2-x86_64.flatpak` from the
[0.2.2 release](https://github.com/shorawitz/kalamus/releases/tag/v0.2.2) and install it
(newer releases don't have a bundle yet; build from source for their fixes):

```bash
flatpak install --user kalamus-0.2.2-x86_64.flatpak
```

Flatpak fetches the KDE runtime from Flathub if you don't have it yet. Kalamus then
appears in your application menu under Office. This bundle doesn't update itself: to
update, install the bundle from a newer release. See
[Flatpak or build from source?](#flatpak) for what differs from a build from source.

**From source:** see [Build](#build) below. Tested on Ubuntu 26.04 with Plasma 6.6;
any distribution with Qt 6.6 and KDE Frameworks 6 should work.

## Build

```bash
scripts/install-deps.sh          # once, needs sudo
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug
cmake --build build
QT_QPA_PLATFORM=offscreen ctest --test-dir build   # tests
./build/bin/kalamus [file-or-folder]

# Install for your user (app menu entry + `kalamus` on PATH); re-run after rebuilding
cmake -B build -DCMAKE_INSTALL_PREFIX=$HOME/.local   # once
cmake --install build
```

The first configure downloads JKQtPlotter (pinned commit, see `3rdparty/CMakeLists.txt`);
only its LaTeX math renderer is compiled in, and none of JKQtPlotter is installed.

To build without network access (distribution packages, Flatpak), download the source
archive of that commit and pass it in:

```bash
cmake -B build -DKALAMUS_JKQTPLOTTER_ARCHIVE=/path/to/JKQtPlotter-<commit>.tar.gz
```

### Flatpak

To build and run the Flatpak (needs `flatpak-builder`, or
`flatpak install flathub org.flatpak.Builder` and `flatpak run org.flatpak.Builder` in its place):

```bash
flatpak-builder --user --install --force-clean build-flatpak io.github.shorawitz.Kalamus.yml
flatpak run io.github.shorawitz.Kalamus
```

**Flatpak or build from source?** The Flatpak is easier to install and updates itself
through Discover, but it runs in a sandbox, so a few things differ from a build from
source:

- **No Word or ODT export.** Those use pandoc, which isn't available inside the
  Flatpak. HTML and PDF export work as usual.
- **Files in your home folder only.** Elsewhere (another drive, `/mnt`, `/media`) you
  can still open a single file through the Open dialog, but the Files panel, images
  with relative paths and saving pasted images to `assets/` need the file's folder,
  which the Flatpak can't see.
- **Only the Breeze color schemes** are listed in Settings; schemes you installed
  yourself aren't visible inside the sandbox. Following Plasma's color scheme and fonts
  works as usual.
- **Separate settings.** The Flatpak keeps its settings, recent files and personal
  spelling dictionary in `~/.var/app/io.github.shorawitz.Kalamus`, apart from a
  Kalamus built from source.
- **Spelling dictionaries** come with the Flatpak rather than from your system.

## Shortcuts

| Keys | Does |
|---|---|
| Ctrl+B / Ctrl+I | Bold / italic (wraps the selection, or toggles it off) |
| Alt+Shift+5 | Strikethrough |
| Ctrl+Shift+\` | Inline code |
| Ctrl+Shift+K | Code block (asks for the language) |
| Ctrl+K | Link |
| Ctrl+1 … Ctrl+6, Ctrl+0 | Heading level, paragraph |
| Enter in a list or quote | Continues it; Enter on an empty item ends it |
| Tab / Shift+Tab in a list | Indent / outdent the item |
| Shift+Enter | Plain new line |
| Ctrl+W | Close the document |
| Ctrl+Shift+O | Open folder in the Files panel |
| F9 | Show/hide the Files panel |
| Shift+F9 | Show/hide the Outline panel (click a heading to jump to it) |
| Ctrl+/ | WYSIWYG editing on/off (off shows the Markdown source on every line) |
| Ctrl+Shift+, | Settings |
| Shift+F7 | Spell checking on/off (right-click a word for suggestions) |
| Ctrl+F / Ctrl+R | Find / find and replace (bar under the page; Esc closes) |
| F3 / Shift+F3 | Next / previous match |
| Ctrl+E | Export to PDF |
| Ctrl+T | Insert a table |
| Ctrl+Shift+I | Insert an image (or paste one, or drop image files) |
| Tab / Shift+Tab in a table | Next / previous cell (Tab past the last cell adds a row) |
| Enter in a table | New row below; Enter on an empty last row leaves the table |

## Roadmap

- Focus and typewriter modes
- Mermaid diagrams
- Remote files through KIO

## Contributing

Kalamus is young, and help is very welcome, whether you write code or not:

- **Try it and report what you find.** Bugs, rough edges and ideas all go in the
  [issue tracker](https://github.com/shorawitz/kalamus/issues). A Markdown snippet that
  shows the problem helps a lot.
- **Pick up an issue.** Ones labelled
  [good first issue](https://github.com/shorawitz/kalamus/labels/good%20first%20issue)
  or [help wanted](https://github.com/shorawitz/kalamus/labels/help%20wanted) are a good
  place to start; say in the issue that you're on it.
- **Send a pull request.** Build it as described above, add a test under `autotests/`
  for what you change, and make sure `QT_QPA_PLATFORM=offscreen ctest --test-dir build`
  passes. Keep each pull request to one change, and follow the
  [KDE Human Interface Guidelines](https://develop.kde.org/hig/) for anything you see.
- **Translate it.** See [Translating](#translating) below.
- **Package it, write about it.** Packages for other distributions and screenshots of
  Kalamus in use are contributions too.

By contributing you agree that your work is released under the GPL-3.0-or-later.

### Translating

Kalamus's menus, messages and settings can be translated into any language. The
strings to translate are in [`po/kalamus.pot`](po/kalamus.pot); each translation is a
file `po/<language>/kalamus.po`, using the language code (for example `de`, `pt_BR`).

1. Start your language, or bring an existing translation up to date with the latest
   strings (needs the `gettext` package):
   ```bash
   scripts/update-translations.sh de
   ```
2. Translate `po/de/kalamus.po` with a translation editor such as
   [Lokalize](https://apps.kde.org/lokalize/), or any text editor. Keep `&` (it marks
   the keyboard shortcut letter) and placeholders such as `%1` in your translation.
3. Rebuild and install (see [Build](#build)), then try it with
   `LANGUAGE=de kalamus`.
4. Send `po/de/kalamus.po` as a pull request.

If a pull request adds or changes text people see, run `scripts/update-translations.sh`
in it too, so `po/kalamus.pot` stays current.

Kalamus shows your language wherever it has a translation, and English elsewhere, so a
partial translation is still welcome. The standard menus (File, Edit, Settings, Help)
come translated from KDE already.

## Third-party code

- **JKQTMathText** from [JKQtPlotter](https://github.com/jkriege2/JKQtPlotter), LGPL-2.1-or-later,
  with a few rendering fixes in `3rdparty/jkqtmathtext-kalamus.patch`
- **XITS math fonts** (bundled with JKQTMathText), SIL Open Font License 1.1
- **cmark-gfm**, BSD-2-Clause (system library)
