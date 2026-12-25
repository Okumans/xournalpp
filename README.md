# <img src="ui/pixmaps/com.github.xournalpp.xournalpp.svg" align="left" width="100" height="100">  <br> Xournal++


[![Build](https://github.com/Okumans/xournalpp/actions/workflows/continuous-integration.yml/badge.svg?branch=dev)](https://github.com/Okumans/xournalpp/actions/workflows/continuous-integration.yml)

## About this fork

This is a development fork of [upstream Xournal++](https://github.com/xournalpp/xournalpp).
It runs on GTK 4.10+ and Libadwaita 1.4+ and keeps the upstream application and
documentation while focusing on a simpler, keyboard-first interface,
quality-of-life improvements for writing and text editing,
rich-text formatting, and consistent PDF annotations, with a smaller PDF
page-loading performance improvement. This fork is not an official Xournal++
release: for stable versions use the upstream
[Releases](https://github.com/xournalpp/xournalpp/releases) page. Builds of this
fork are published as its [nightly
release](https://github.com/Okumans/xournalpp/releases/tag/nightly) (see
[Builds of this fork](#builds-of-this-fork)).

### Fork-specific improvements

Compared with the upstream `master` branch, this fork currently includes:

- A port to GTK 4.10+ and Libadwaita 1.4+, with a native GTK 4 input pipeline,
  a tile-cached canvas for low stroke latency, and an interactive end-to-end
  test suite (`scripts/e2e/run-e2e.sh`).
- Page and layer management: insert pages from other PDFs, rotate pages,
  reorder pages and layers by dragging, and export the pages you select (see
  [Pages, layers and PDFs](#pages-layers-and-pdfs)). Saving embeds the PDF
  background in the `.xopp` file (see [File format](#file-format)).
- A keyboard-first interface: the tools live in the header bar, every command is
  one `Ctrl+K` away, and no shortcut needs a function key (see
  [Keyboard-first interface](#keyboard-first-interface)).
- A floating color palette drawn as crisp vector swatches: the chosen color is
  ringed in the accent color, and the custom-color button shows the current ink
  inside a hue ring.
- Theme presets in Preferences: Dark and Light are built in, and you can save
  your own. A preset sets the canvas and page colors, the page border, the
  color palette and the light/dark variant in one step, and can follow the
  system style (see [Theme presets](#theme-presets)).
- Canvas colors that follow the desktop accent: the selection box, lasso,
  text selection, search hits, link highlight and page border all come from
  one table of color roles, so they change with the system accent and the
  active preset.
- Redesigned selection controls: small rounded resize handles, a rotate handle
  on a stem above the selection. They stay the same size at any zoom, and their
  cursors come from the cursor theme.
- Crisp page rendering on HiDPI and fractional scales, without lines where the
  page's render tiles meet.
- Keyboard-first tool, page-navigation, undo/redo, and search shortcuts that
  are handled by the canvas without stealing one-letter shortcuts while typing
  in a text object.
- Text-editing shortcuts for changing font size, including `Ctrl+=` without
  requiring `Shift`.
- A Smart Select tool that can select or move objects, select regions, and
  select text from a PDF background depending on the gesture.
- A Shape tool that draws live shapes: rectangle, diamond, ellipse, line,
  arrow and double arrow. A shape stays an editable object after it is drawn,
  so it can be selected, moved, resized, restyled, copied and undone like any
  other element, and the eraser removes a whole shape at once. Shapes are saved
  as `<shape>` elements in `.xopp` file format version 7. Older
  Xournal++ versions can open such a file after an "Open anyways?" prompt, but
  they drop every shape, and saving the file there deletes the shapes for good.
  File → Export as… with the "Xournal++ legacy (shapes as strokes)" format
  writes a version 6 file with every shape flattened to a stroke, for sharing
  with older versions. A unified contextual style bar under the header bar
  edits active tools and selections (Pen, Highlighter including drawing modes,
  Eraser, Text, LaTeX, Shapes, and selected strokes/text/LaTeX): stroke/fill
  color, width, line style, corners, path mode, arrow heads, text styling,
  opacity, and stacking order. The pen and highlighter no longer have rectangle,
  ellipse, arrow or ruler drawing modes, and hover with a contrast-ring dot
  cursor. Double-clicking a shape with a select tool types a text label into
  it, and shapes can be clicked anywhere near their outline or on their label.
  Dragging an end of a selected line or arrow moves it; hovering with a linear
  shape tool highlights a bindable target, and dropping an end near a border or
  inside a supported target binds it with perimeter anchors to closed shapes,
  text boxes, LaTeX objects, or images so it follows them (hold `Ctrl` to avoid
  binding). Drag a midpoint handle on a selected line or arrow to bend it into
  a smooth curve, switch between Sharp and Curved in the style bar's Path group,
  and remove a bend point by double-clicking it or pressing `Delete` while
  hovering over it. LaTeX objects can also be recolored live from the style bar
  or floating color palette.
- Rich-text formatting for selected parts of a text object, including
  independent font size, bold, italic, underline, strikethrough, superscript,
  subscript, and color changes with text-edit undo history. New text and shape
  labels are written in Excalidraw's handwriting font, Excalifont, which ships
  with the program.
- Double-clicking a selected text object with Smart Select enters text editing
  and selects the word under the pointer; toolbar color changes apply to that
  selected text without requiring a tool switch.
- PDF text highlights use the remembered Highlighter color and can be recolored
  by highlighting the same text again. PDF underlines and strikethroughs use
  the remembered Text-tool color, with the Pen color as a fallback.
- Touchpad pinch zoom follows the movement of the fingers to pan and zoom
  together. It stops existing scroll momentum and suppresses separate touchpad
  scroll events during the pinch and for 200 ms afterward to prevent page jumps.
  Normal scrolling resumes afterward, and mouse-wheel scrolling remains available.
- Zoom previews use fast cached-image scaling. Expensive page renders wait until
  the touchpad pinch ends, then refresh at the final zoom for sharp text and PDFs.
  PDF caching applies display scaling once to avoid oversized HiDPI buffers.
- **Battery-saver & GPU canvas pipeline:** GTK4 GPU scene graph with per-page
  `GdkMemoryTexture` tile caching (zero CPU raster on steady scroll/zoom),
  fractional Wayland scale and GPU color-matrix recoloring
  (`Recolor::toGrapheneColorMatrix`), damage-clipped overlay tiles, coalesced
  motion/scroll/zoom/layout updates, a two-lane `Scheduler`, O(1) LRU `PdfCache`
  with zoom-out downscaling, buffered eyedropper sampling, and linear
  `TextEditor` tag-toggle extraction.
- **Extensible animated media & clipboard:** Zero-decode magic-byte/container
  media probing (GIF, WebP, APNG, PNG, JPEG, BMP, SVG, TIFF, ICO), memory-capped
  monotonic playback sessions, zero-decode lazy save/autosave, deterministic
  frame-0 `.xoj` export, UAF-safe native MIME + URI clipboard paste, and a
  visibility/power-gated `MediaAnimationController` with zero-`RenderJob` GPU
  `GdkTexture` overlays (falling back cleanly to bounded dirty-rect rendering
  when occluded by higher-z strokes).
- **Eyedropper / color picker:** Press `C` (or hold `Alt` with a drawing tool) to
  sample rendered page pixels with a live magnifier loupe.
- **Stability, async lifetimes & headless thumbnailer:** Cancellable off-thread
  printing (`PrintHandler`), `AliveToken`-guarded GTK4/GIO async dialogs & LaTeX
  controller, debounced atomic `settings.xml` writes, thread-safe Poppler and
  single-mutex audio queue, signal-safe crash diagnostics with alarm-bounded
  emergency save, and a lightweight headless `xournalpp-thumbnailer` free of
  GUI/Poppler/Lua/Audio linkage.
- Keyboard resizing for selected objects with `Ctrl+=` and `Ctrl+-`.
- A modest PDF page-loading improvement through background scheduling and cache
  work.

### Keyboard-first interface

<img src="readme/keyboard-ui.png" width=100% title="Keyboard-first main window"/>

- **One bar.** Undo and redo, the tool strip, then search, sidebar and the main
  menu (☰) share the header bar. With the Text tool, the size dots turn into
  the font (click to pick a family) with − and + for the size. The colors
  float in a small card over the canvas; the chosen color is ringed in the
  accent color. The status line shows the file name (with `•` when unsaved), the
  current tool, color and size, a hint for what you are doing, and the page,
  layer and zoom. Click the page counter to jump to a page.
- **Command palette (`Ctrl+K`).** Type any part of a command name; loose
  matches work (`prsntn` finds Presentation Mode). The first match is selected;
  `Ctrl+N`/`Ctrl+P` (or `↓`/`↑`, `Ctrl+J`/`Ctrl+K`) move the selection and
  `Enter` runs it. Recently used commands come first.
- **Shortcut sheet (`Ctrl+?`, or `?` on the canvas).** Every shortcut, searchable.
- **No function keys.** Window commands use `Ctrl`/`Ctrl+Shift`, and single keys
  pick tools when no text box is being edited.

<img src="readme/command-palette.png" width=49% title="Command palette"/> <img src="readme/shortcut-sheet.png" width=49% title="Shortcut sheet"/>

| Action | Shortcut |
| --- | --- |
| Command palette | `Ctrl+K` |
| Keyboard shortcuts | `Ctrl+?` (`?` outside text) |
| Main menu | `Ctrl+Shift+M` |
| Preferences | `Ctrl+,` |
| Show or hide the toolbars | `Ctrl+.` |
| Page sidebar | `Ctrl+\` |
| Fullscreen | `Ctrl+Shift+F` |
| Presentation mode | `Ctrl+Shift+Enter` |
| Text font | `Ctrl+T` |
| Rename layer (`F2` on a focused row of the Layers sidebar renames that row) | `Ctrl+Shift+N` |
| Go to page | `Ctrl+G` |
| Previous / next page | `Ctrl+Page Up` / `Ctrl+Page Down` |

Single keys, active whenever no text box is being edited:

| Tool | Key | | Tool | Key |
| --- | --- | --- | --- | --- |
| Smart Select | `V` | | LaTeX | `M` |
| Hand | `G` | | Image | `Shift+I` |
| Pen | `P` | | Eyedropper | `C` |
| Highlighter | `H` | | Laser pointer | `L` |
| Eraser | `E` | | Shape: rectangle | `R` |
| Text | `I` (or `T`) | | Shape: ellipse / circle | `O` |
| | | | Shape: arrow | `A` |

`R`, `O` and `A` select the Shape tool with that kind. Diamond, line and double
arrow have no default key; pick them from the Shape button in the toolbar or
the command palette.

Smart Select is the default tool of a fresh configuration (the *Default tool*
button profile in Preferences; saved settings are left alone). Navigation and
editing keys, also only outside text boxes:

| Action | Shortcut |
| --- | --- |
| Next page | `Shift+J` |
| Previous page | `Shift+K` |
| Go to page | `:` |
| Undo | `U` |
| Redo | `Ctrl+R` (also `Ctrl+Shift+Z`, `Ctrl+Y`) |
| Search | `/` |
| Clear selection, else return to the default tool | `Esc` |

`Esc` first closes a popover, ends text editing, cancels a shape being drawn or
clears the selection; with nothing left to dismiss it selects the default tool.

`1`–`0` pick the ten palette colors, `[` and `]` change the tool size (the
font size with the Text tool), `Alt` temporarily activates the eyedropper while
holding a drawing tool, and `F` toggles shape fill. `P` also leaves
the Shape tool and returns to the freehand pen. While editing text, `Ctrl+.` and `Ctrl+,` stay
superscript and subscript.

The default "Keyboard" toolbar layout, color icons, a white A4-landscape dotted
page, and a hidden sidebar are the starting setup. Other layouts are under
`View › Toolbars` (or `Ctrl+K`, "toolbars"). There is one window layout: no
menubar and no extra toolbar rows. A layout has two slots (`toolbarTop1`, the
header tool strip, and `toolbarLeft1`, the color card); a saved layout that no
longer exists falls back to Keyboard.

The colors float in a card at the left of the canvas; pages and zoom-to-fit keep
clear of it, so the left margin stays writable. In `Ctrl+K`, recent files show
their folder (search by folder name too), and task words such as "insert page",
"reopen" and "save pdf" find the matching commands.

| Action | Shortcut |
| --- | --- |
| Increase selected-object size | `Ctrl+=` |
| Decrease selected-object size | `Ctrl+-` |

When a text object is being edited, `Ctrl+=` and `Ctrl+-` change its font size
instead of scaling the selected object.

Text objects can contain multiple formatting spans. Select part of a text
object and use the toolbar to change its font size, bold, italic, underline,
strikethrough, superscript, subscript, or color without changing the rest of the
object. Superscript and subscript use smaller text above
or below the baseline and are mutually exclusive. With no text selected, these
style toggles affect newly typed text. Formatting is preserved when saving `.xopp`
files and copying text between Xournal++ text boxes.

While editing text, use `Ctrl+B` for bold, `Ctrl+I` for italic, `Ctrl+U` for
underline, `Ctrl+Shift+X` for strikethrough, `Ctrl+.` for superscript, `Ctrl+,`
for subscript, `Ctrl++` / `Ctrl+-` for a larger or smaller font and `Ctrl+A` to
select everything. `Ctrl+Backspace` / `Ctrl+Delete` delete a word, and with
`Shift` added they delete to the start or end of the paragraph. The shortcut
sheet lists these under *Text editing*. The formatting commands are also
available from the Tools menu and the command palette. These edits are undoable
through the normal text-edit history.

`Ctrl+Shift+K` links the selected words, or the word at the cursor, to a web
address or a page of the notebook. With the cursor inside a linked word it edits
that link. Pasting a web address over selected words links them as well.
`Ctrl`+click follows a link while editing; otherwise linked words work like
other links.

### Pages, layers and PDFs

- **Pages sidebar.** `Ctrl`/`Shift`+click or `Ctrl+A` selects several pages.
  Drag them to reorder, or use `Alt+Up`/`Alt+Down`. The context menu and the
  buttons below the list duplicate, rotate, export or delete the selection.
- **Sidebar width.** Drag the inner edge of the sidebar, or focus it and use
  `←`/`→`. A double click restores the default width.
- **Insert PDF Pages.** Pick pages of another PDF from thumbnails or a range
  such as `1-3, 5`, then insert them after or before the current page, or at the
  end.
- **Resize and rotate.** Turn pages by 90° either way or 180° in one click, or
  open "Resize and Rotate Page…" to choose the paper size, aspect ratio or scale
  as well, for one page or several. A preview shows the result, and undo works.
- **Layers sidebar.** Drag to reorder, duplicate, rename, and show or hide
  layers. The background stays at the bottom.
- **Export.** "Export as PDF" is one click. "Export as…" adds a thumbnail page
  picker kept in step with the range entry, and "Export Selected Pages…" starts
  it with the pages selected in the sidebar.

Inserting, resizing and rotating PDF pages need a build with QPDF (the default).

### Theme presets

<img src="readme/keyboard-ui-dark.png" width=49% title="The Dark preset"/> <img src="readme/theme-presets.png" width=49% title="Theme presets in Preferences"/>

*Preferences › View › Theme preset* sets the look of the canvas in one step:

| | Dark | Light |
| --- | --- | --- |
| Between pages | `#1b1b1e` (Adwaita's dark window color, a step darker) | `#dcdad5` (as before) |
| New pages | `#333333` | white |
| Page border | system accent color 20% darker, else `#99c1f1` | system accent color, else `#3584e4` |
| Selection, search hits, links, text selection | system accent color 20% darker, else `#729fcf` | system accent color, else `#729fcf` |
| Color palette | `xournalpp-dark.gpl`, inks that read on dark pages | `xournal.gpl` (the default) |
| Light/dark variant | dark | light |

- Every value stays editable on its own; changing one shows the preset as
  *Custom*.
- *Save current…* stores the current look as a preset of your own, and
  *Duplicate…* copies any preset. Your presets are files in
  `~/.config/xournalpp/themes/` and can be deleted; the built-in ones cannot.
- *Follow the system style* applies the preset chosen for the light style or
  for the dark style whenever the system switches, and once at start-up. Any
  preset, including your own, can be chosen for either style.
- The page border and the canvas interaction colors follow the system accent
  color when libadwaita 1.6 or newer reports one, and update when you change it.
  A preset decides how far each color is lightened or darkened from the accent;
  in a preset file that is `<role>AccentShade=-100..100` (negative darkens).
  The active search hit keeps a fixed color so it stays distinct from the
  accent.
- The page color applies to new pages and new documents; existing pages keep
  their background. Tool colors are not part of a preset, so after switching
  to Dark pick a light ink for text and pens (key `1` selects the first color
  of the dark palette).

<img src="readme/main.png" width=550px% title="Xournal++ on GNU/Linux"/>

## Translations

Would you like to see Xournal++ in your own language? Translators are welcome to contribute to Xournal++.

You can contribute translations on [Crowdin](https://crowdin.com/project/xournalpp/).

Interested in translating a new language? Discuss on [Matrix](https://matrix.to/#/#xournalpp_xournalpp:gitter.im) or create a [new issue](https://github.com/xournalpp/xournalpp/issues) to unlock the language on Crowdin.

**Thanks in advance!**

## Features

Xournal++ (/ˌzɚnl̟ˌplʌsˈplʌs/) is a hand note-taking software written in C++ with the target of flexibility, functionality and speed.
Stroke recognizer and other parts are based on Xournal Code, which you can find at [SourceForge](http://sourceforge.net/projects/xournal/).

Xournal++ features:

- Supports pressure-sensitive styluses and digital pen tables (e.g. Wacom, Huion, XP Pen, etc. tablets)
- Paper backgrounds for note-taking, scratch paper, or whiteboarding
- Annotate on top of PDFs
- Select text from the background PDF, copy, highlight or underline it or strike it through
- Follow links from the background PDF
- Export to a variety of formats including SVG, PNG and PDF, both from the GUI and command line
- Different drawing tools (e.g. pen, highlighter) and stroke styles (e.g. solid, dotted)
- Shape tool for editable shapes (rectangle, diamond, ellipse, line, arrow, double arrow), and spline drawing with the pen
- Use the set-square and compass tools for measurements or as a guide for drawing straight lines, circular arcs and radii
- Fill shape functionality
- Shape resizing and rotation
- Rotation and grid snapping for precise alignment of objects
- Input stabilization for smoother writing/drawing
- Text tool for adding text in different fonts, colors, and sizes
- Enhanced support for image insertion
- Eraser with multiple configurations
- LaTeX support (requires a working LaTeX installation) with customizable template and a resizable editor with syntax highlighting
- Sidebar containing page previews with advanced page sorting, PDF bookmarks and layers (can be individually hidden/edited)
- Allows mapping different tools/colors etc. to stylus/mouse buttons
- Customizable toolbar with multiple configurations, e.g. to optimize toolbar for portrait/landscape
- Custom color palette support using the .gpl format
- Page template definitions
- Bug reporting, auto-save, and auto backup tools
- Audio recording and playback alongside with handwritten notes
- Multi language support (over 20 languages supported)
- Plugins using Lua scripting


<table>
<tr>
<td>

## GNU/Linux

<img src="readme/main.png" width=100% title="Xournal++ on GNU/Linux"/>

</td><td>

## Windows 10

<img src="readme/main-win.png" width=100% title="Xournal++ on Windows 10"/>

</td></tr><tr><td>

## macOS Catalina

<img src="readme/main-mac.png" width=100% title="Xournal++ on macOS Catalina"/>

</td><td>

## Xournal++ Mobile on Chromium OS

<img src="https://gitlab.com/TheOneWithTheBraid/xournalpp_mobile/-/raw/master/fastlane/metadata/android/en_US/images/tenInchScreenshots/03.png" width=100% title="Xournal++ Mobile on Chromium OS"/>

</td></tr><tr><td>

## Toolbar / Page Background / Layer

Multiple page background, easy selectable on the toolbar
<img src="readme/background.png" width=100% title="Changing the page background in Xournal++"/>

</td><td>

## Layer sidebar and advanced layer selection

<img src="readme/layer.png" width=100% title="Layers in Xournal++"/>

</td></tr><tr><td>

## Multiple predefined and fully customizable toolbars

<img src="readme/toolbar.png" width=100% title="Custom toolbars in Xournal++"/>

</td></tr></table>

## User Guide

Check out the [website](https://xournalpp.github.io/guide/overview/) for a detailed user guide.

## Installing

### Builds of this fork

The fork's [nightly release](https://github.com/Okumans/xournalpp/releases/tag/nightly)
is rebuilt every night from its `master` branch, for x86_64 and ARM64:

- GNU/Linux: an AppImage (with `.zsync` for updates), a `.deb` built on
  Ubuntu 24.04, and a binary `.tar.gz`
- Windows: an installer and a portable `.zip`

There are no macOS builds of this fork yet. The rest of this section is about
the upstream releases.

The official releases of Xournal++ can be found on the
[Releases](https://github.com/xournalpp/xournalpp/releases) page. We provide
binaries for Debian, Ubuntu, macOS and Windows.
For other GNU/Linux distributions (or older/newer ones), we also provide an
AppImage that is binary compatible with any distribution released around or
after Ubuntu 22.04. For installing Xournal++ Mobile on handheld devices, please check out the [Mobile & web app section](#mobile--web-app)

**A note for Ubuntu/Debian users**: The official binaries that we provide are
only compatible with the _specific version of Debian or Ubuntu_ indicated by the
file name. For example, if you are on Ubuntu 20.04, the binary whose name
contains `Ubuntu-bionic` is _only_ compatible with Ubuntu 18.04. If your system
is not one of the specific Debian or Ubuntu versions that are supported by the
official binaries, we recommend you use either the PPA (Ubuntu only), the Flatpak, or the
AppImage.

There is also an _unstable_, [automated nightly
release](https://github.com/xournalpp/xournalpp/releases/tag/nightly) that
includes the very latest features and bug fixes.

With the help of the community, Xournal++ is also available on official repositories
of some popular GNU/Linux distros and platforms.

[![Packaging status](https://repology.org/badge/vertical-allrepos/xournalpp.svg?columns=5)](https://repology.org/project/xournalpp/versions)


### Debian

On Debian bookworm and Debian sid the `xournalpp` package (stable version) is contained in the official repositories. Simply install via

```sh
sudo apt install xournalpp
```

There are also the official [Stable releases](https://github.com/xournalpp/xournalpp/releases) and
_unstable_ [automated nightly releases](https://github.com/xournalpp/xournalpp/releases/tag/nightly).

### Ubuntu and derivatives

On distros based on Ubuntu 22.04 Jammy Jellyfish (and later) the `xournalpp` package (stable version) is contained in the official repositories.
Simply install via

```sh
sudo apt install xournalpp
```

#### Stable PPA
The latest stable version is available via the following [_unofficial_ PPA](https://github.com/xournalpp/xournalpp/issues/1013#issuecomment-692656810):

```sh
sudo add-apt-repository ppa:apandada1/xournalpp-stable
sudo apt update
sudo apt install xournalpp
```

#### Unstable PPA
An _unstable_, nightly release is available for Ubuntu-based distributions via the following PPA:

```sh
sudo add-apt-repository ppa:andreasbutti/xournalpp-master
sudo apt update
sudo apt install xournalpp
```

This PPA is provided by the Xournal++ team. While it has the latest features and
bug fixes, it has also not been tested thoroughly and may break periodically (we
try our best not to break things, though).

### Fedora

The [released version of
xournalpp](https://src.fedoraproject.org/rpms/xournalpp) is available in the
[main repository](https://bodhi.fedoraproject.org/updates/?packages=xournalpp)
via _Software_ application or the following command:

```sh
sudo dnf install xournalpp
```

or

```sh
pkcon install xournalpp
```

The bleeding edge packages synced to xournalpp git master on a daily basis are available from [COPR luya/xournalpp](https://copr.fedorainfracloud.org/coprs/luya/xournalpp/).
[![Copr build status](https://copr.fedorainfracloud.org/coprs/luya/xournalpp/package/xournalpp/status_image/last_build.png)](https://copr.fedorainfracloud.org/coprs/luya/xournalpp/package/xournalpp/)

### openSUSE

On openSUSE Tumbleweed, the released version of Xournal++ is available from the
main repository:

```sh
sudo zypper in xournalpp
```

For openSUSE Leap 15.0 and earlier, use the install link from
[X11:Utilities](https://software.opensuse.org//download.html?project=X11%3AUtilities&package=xournalpp).

For all versions of openSUSE, bleeding edge packages synced to xournalpp git
master on a weekly basis are available from
[home:badshah400:Staging](https://software.opensuse.org//download.html?project=home%3Abadshah400%3AStaging&package=xournalpp).

### Arch Linux

The latest stable release is available [in the [extra]
repository](https://www.archlinux.org/packages/extra/x86_64/xournalpp/).

To build the latest state of the master branch yourself, use [this AUR
package](https://aur.archlinux.org/packages/xournalpp-git/).

### Solus

The latest stable release is available in the main repository:

```sh
sudo eopkg it xournalpp
```


### Chrome OS

You can [enable the linux container](https://support.google.com/chromebook/answer/9145439?hl=en), and install the [Debian package](https://github.com/xournalpp/xournalpp?tab=readme-ov-file#debian) from the official Debian repositories.
```sh
sudo apt install xournalpp
```

### Flatpak

The Xournal++ team officially supports a [FlatHub
release](https://flathub.org/apps/details/com.github.xournalpp.xournalpp), which
can be installed with

```sh
flatpak install flathub com.github.xournalpp.xournalpp
```

Note that for Xournal++ to work properly, you must have at least one GTK theme
and one icon theme installed on Flatpak. To enable LaTeX support, you will also
need to install the TeX Live extension:

```sh
flatpak install flathub org.freedesktop.Sdk.Extension.texlive
```

The Flatpak manifest can be found at the [Xournal++ Flatpak packaging
repository](https://github.com/flathub/com.github.xournalpp.xournalpp), and all
Flatpak-related packaging issues should be reported there.

### Android

Android is supported by Xournal++ Mobile. It can be downloaded [from F-Droid](https://f-droid.org/en/packages/online.xournal.mobile/) or you can [build](#building-the-mobile-app) it.


### iOS

Unfortunately, the iOS app is not published yet in the Apple App Store. Read [this](#mobile--web-app) to learn, why. Anyway, in the [Building section](#building-the-mobile-app) you can learn how to build an early preview.

### Windows

Official Windows releases are provided on the [Releases
page](https://github.com/xournalpp/xournalpp/releases).

You can also download it from the Microsoft Store (supports automated updates):

<a href="https://apps.microsoft.com/detail/9nn1hhct0p1x?referrer=appbadge&mode=full" target="_blank"  rel="noopener noreferrer">
	<img src="https://get.microsoft.com/images/en-us%20dark.svg" width="200"/>
</a>

Our official GitHub release is also available via [winget](https://github.com/microsoft/winget-pkgs/tree/master/manifests/x/Xournal%2B%2B/Xournal%2B%2B). Open PowerShell and run:

```sh
winget install -e --id Xournal++.Xournal++
```

You can also install it via [Scoop](https://scoop.sh/):

```sh
scoop bucket add extras
scoop install extras/xournalpp
```
You can easily update Xournal++ with winget or scoop.


### macOS

Releases for macOS are provided on the [Releases
page](https://github.com/xournalpp/xournalpp/releases).
However, the app will refuse to run due to Apple policies (see https://github.com/xournalpp/xournalpp/issues/6185). Run the following commands one by one to make it work:
```
xattr -c /Applications/Xournal++.app
codesign --force --deep --sign - /Applications/Xournal++.app
```
And for those who type it out, don't forget to type the hyphen (`-`) between `--sign` and `/Applications/Xournal++.app`

## Building

We support building on three operating systems:

- [Linux](readme/LinuxBuild.md)
- [macOS](readme/MacBuild.md)
- [Windows](readme/WindowsBuild.md)
- [Windows on ARM (not officially supported)](readme/WindowsBuildArm.md)

### Dependencies

- **Build toolchain:** C++20 compiler (GCC 11+ or Clang 15+), CMake `>= 3.18`, Ninja (`cpptrace` uses C++20 modules), `pkg-config`, `gettext`, `help2man` (optional manpage generation).
- **Required runtime / development libraries:** `glib-2.0 >= 2.74.0`, `gtk4 >= 4.10.0` (`gtk4-unix-print >= 4.10.0` on Linux/BSD), `libadwaita-1 >= 1.4.0`, `poppler-glib >= 0.41.0` (`poppler-cpp >= 0.41.0` on macOS), `libxml-2.0 >= 2.0.0`, `libzip >= 1.0.1`, `librsvg-2.0 >= 2.46`, `zlib`, `cairo`, and `x11` (`Xi`/`Xext`, optional if X11 support is disabled).
  *(The standalone `xournalpp-thumbnailer` executable links only `glib-2.0`, `libzip`, `librsvg-2.0`, `cairo`, and `zlib` — no GUI, PDF, audio, or Lua libraries.)*
- **Optional feature dependencies & CMake flags:**
  - `gtksourceview-5 >= 5.0.0` (`-DENABLE_GTK_SOURCEVIEW=ON`, default `ON`) — syntax highlighting in the internal LaTeX editor
  - `portaudiocpp >= 12` + `libsndfile >= 1.0.25` (`-DENABLE_AUDIO=ON`, default `ON`) — audio note recording & playback
  - `libqpdf >= 10.6.0` (`-DENABLE_QPDF=ON`, default `ON`) — QPDF export preserving outlines & XObjects
  - `Lua` (`-DENABLE_PLUGINS=ON`, default `ON`) — Lua scripting plugins
  - Runtime LaTeX rendering (optional): `pdflatex` with `standalone.cls` (e.g. `texlive-latexextra` on Arch/CachyOS, `tex(standalone.cls)` on Fedora, `texlive-latex-extra` on Debian/Ubuntu)
  - `-DENABLE_LTO=ON` (default `OFF`) — opt-in Link-Time Optimization (IPO) for release builds
  - `-DENABLE_GTEST=ON` (default `OFF`) — GoogleTest unit & GTK4 integration suite (`test-units`, `test-gtk-integration`)
  - `-DENABLE_E2E=ON` (default `OFF`) — interactive Wayland E2E suite (`scripts/e2e/run-e2e.sh`); requires `cage`, `grim`, `ffmpeg`, `dbus-daemon`, `wayland-scanner`, `wayland-client`, `xkbcommon`, `poppler` CLI tools (`pdfinfo`/`pdftoppm`), and `uv` (or Python >= 3.11 with `numpy`, `rich`, `psutil`)


## File format

A `.xopp` file without a PDF background is a gzipped XML file. With a PDF background it is a ZIP container that holds the XML (`content.xml`), the PDF (`attachments/bg.pdf`), attached images and a thumbnail, so the notebook does not depend on the original PDF. Saving leaves PDF pages that no page uses out of the file (builds without QPDF keep them all). Files from earlier versions that link to a PDF, or keep it next to the notebook, still open, and the next save embeds it. `.xopp` is basically the same file format as `.xoj`, which is used by Xournal. Therefore, Xournal++ is able to read `.xoj` files, and can also export to `.xoj`. As soon as notes are exported to a `.xoj` file, all Xournal++ specific extensions like additional background types, are lost.

`.xopp` files can theoretically be read by Xournal, as long as you do not use any new features. Xournal does not open files that contain new attributes or unknown values, so Xournal++ will add the extension `.xopp` to all saved files to indicate the potential presence of Xournal++-only features.

All new files will be saved as `.xopp`. If an `.xoj` file that was created by Xournal is opened, the Save-As dialog will be displayed on save. If the `.xoj` file was created by Xournal++, the file will be overwritten on save and the file extension will not change.

Older Xournal++ versions may refuse or fail to open the ZIP form. To share a notebook with them, use File → Export as… → "Xournal++ legacy (shapes as strokes)", which writes a gzipped `.xopp` with the PDF in a separate file next to it (`name.xopp.bg.pdf`); keep the two together.

## Mobile & web app

From mid 2020 to May 2021, a Flutter-written mobile app for **Android** and **iOS** (unreleased) and the **web**
has been developed, which supports the file format and most of the basic features of Xournal++.
Unfortunately development has stalled and we have lost contact to the (single) developer. The web app is no longer available.
You can still check out the [separate repository on GitLab](https://gitlab.com/TheOneWithTheBraid/xournalpp_mobile) or install it from [F-Droid](https://f-droid.org/en/packages/online.xournal.mobile/).

### Building the mobile app

- [Android Build](https://gitlab.com/TheOneWithTheBraid/xournalpp_mobile#getting-started)
- [iOS Build](https://gitlab.com/TheOneWithTheBraid/xournalpp_mobile#getting-started)

## Contributing

See [CONTRIBUTING.md](./CONTRIBUTING.md). If your pull request does not need Xournal++ to be built to test it (e.g. for a README update), you can prepend [skip ci] to the title of the commit to disable CI running.

### Drawing and PDF interaction improvements

The existing tool shortcuts are unchanged; `R`, `O` and `A` now select the Shape tool.
Tool colors remain independent: choosing a PDF annotation color does not change
the Pen color or switch away from Smart Select.

| Interaction | Behavior |
| --- | --- |
| PDF floating toolbar color swatch | Choose a color and apply the selected text highlight without switching tools |
| Select an existing highlight with Smart Select | Use its contextual color swatch to recolor it directly; undo restores the previous color |
| PDF text-color swatch | Choose the remembered Text-tool color for underlines, strikethroughs and links |
| "Link" in the PDF floating toolbar | Underline the selected text and make it a link to a web address or a page |
| Shift while drawing a rectangle / ellipse | Constrain to a square / circle |
| Shift while drawing a line / arrow, or while dragging one of its ends | Constrain to 15-degree increments |
| Alt while drawing a shape | Draw symmetrically from the initial point; Shift + Alt combines both constraints |
| Ctrl while drawing a shape | Legacy alias for drawing from the center |
| Hold Space during a shape drag | Reposition the unfinished shape without changing its dimensions |
| Esc during a shape drag | Cancel without creating an object or undo entry |
| Shift-click with Pen / Highlighter | Connect the previous stroke endpoint to the clicked point at the selected width; continue Shift-clicking for more segments |
| Esc | Forget the remembered endpoint for Shift-click segments |
| Hold Space on the canvas | Temporarily pan without changing tool settings; release Space to restore normal input |
| `[` / `]` on the canvas | Decrease / increase the current drawing tool's width preset and show its width near the pointer |

Modifiers update the shape preview immediately, including when pressed or
released during a drag. Alt is reserved for centered construction in these
shape tools; the snapping settings still apply. The optional drawing-direction
modifier setting retains its existing behavior.

Smart Select outlines hovered objects and uses a text cursor over selectable
PDF text. The eraser has a transparent outline matching its mode: a square for
standard erasing, a circle at the actual whiteout stroke width, and a marked
square for whole-stroke deletion. Cursor rendering accounts for zoom and display
scale, and refreshes immediately when changing eraser mode or size.

PDF text hit-testing reuses the page's immutable glyph layout during pointer
motion instead of extracting it for every event. The hovered-page reference is
released on page exit, invisibility, or background changes. Run the focused
microbenchmark with:

```sh
build/test/benchmarks --gtest_filter=PdfTextHitBenchmark.*
```

It prints paired results for the original extraction-per-query algorithm and
the cached helper. These results measure hit-testing only, not overall scrolling
or application speed. Existing document-load and first-page GUI benchmarks remain
available through `scripts/run-load-benchmarks.sh` and
`scripts/run-gui-load-benchmark.sh`.
