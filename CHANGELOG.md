# Changelog

## 1.3.8+dev (Unreleased)

Changes of the Okumans/xournalpp fork:

* Port to GTK 4.10+ and Libadwaita 1.4+ with a keyboard-first interface: tools
  in the header bar, a command palette (`Ctrl+K`), a searchable shortcut sheet
  and a status line (#151)
* CI and nightly releases for GNU/Linux (AppImage, `.deb`, `.tar.gz`) and
  Windows (installer, portable), x86_64 and ARM64 (#157)
* Redesigned floating color palette: vector swatches, an accent ring on the
  chosen color and a hue-ring custom-color button (#159)
* The ToolShortcuts plugin's keys are built in (`I` text, `Shift+I` image,
  `Shift+J`/`Shift+K` pages, `:` go to page, `U` undo, `/` search, `Ctrl+R`
  redo); `Esc` with nothing to dismiss returns to the default tool, and Smart
  Select is the default tool of a fresh configuration (#160)
* "Rename Layer" moved from `Ctrl+R` to `Ctrl+Shift+N`, so `Ctrl+R` is only
  redo and no longer opens the dialog when there is nothing to redo
* The shortcut sheet lists the text editor's keys (bold, italic, underline,
  font size, word deletion, ...) in a "Text editing" group
* Theme presets in Preferences: built-in Dark and Light, user presets, and an
  optional switch that follows the system style (#158)
* The presets are shown as pictures of the app in their colors, and a preview
  follows every color edited by hand in Preferences > View
* Canvas interaction colors (selection, lasso, text selection, search hits,
  link highlight, page border) come from one role table and follow the system
  accent; the Dark preset darkens it 20% and uses `#333333` pages (#163)
* Redesigned edit-selection controls: rounded resize handles, a rotate handle
  on a stem, constant size at any zoom (#164); they use the cursor theme's
  resize, grab and pointer cursors (#165)
* Fix faint grid lines between page render tiles (#162), and tile lines plus
  blurry pages on HiDPI and fractional-scale displays (#166)
* Added a Shape tool that creates live shapes: rectangle, diamond, ellipse,
  line, arrow and double arrow. A shape stays an editable object after it is
  drawn and works with selection, styling, clipboard, undo and the eraser
* Added a Shape button to the toolbar with a dropdown to choose the shape kind.
  The toolbar items `SHAPE`, `SHAPE_RECTANGLE`, `SHAPE_DIAMOND`,
  `SHAPE_ELLIPSE`, `SHAPE_LINE`, `SHAPE_ARROW` and `SHAPE_DOUBLE_ARROW` are new
* Breaking: shapes are saved as `<shape>` elements and the file format version
  is now 7. Older Xournal++ versions can open such a file after an "Open
  anyways?" prompt, but they drop every shape, and saving the file there deletes
  the shapes for good. To share a file with older versions, use File > Export
  as... > "Xournal++ legacy (shapes as strokes)"
* Added "Xournal++ legacy (shapes as strokes)" to Export as..., which writes a
  format version 6 `.xopp` file with every shape flattened to a stroke
* Added a style row under the header bar for selected shapes and the Shape
  tool: stroke, fill, width, line style, corners, arrow heads, opacity and
  order. In a narrow window the groups that do not fit move into a "⋯" menu.
  The page keeps its place on screen when the row appears or disappears
* The legacy export keeps a shape's opacity only for its fill: the fill's alpha
  takes it, and the outline is drawn opaque
* Shapes can carry a text label. With a select tool, double-click a shape (on
  its outline, or in the empty inside of a hollow one) and type; a click on the
  label's text selects the shape. `Esc`, a click outside or a tool change ends
  the edit, and an empty text removes the label. The label is centred by
  default, a box that is too small grows to fit it, and one undo step restores
  both the text and the box. The line of an arrow or line is cut around its
  label. A label is saved in the `<shape>` element (a `<label>` child), and
  search finds words in labels. The legacy export and `.xoj` export write a
  label as a plain text box at its position: upright for a rotated shape
  (format version 6 has no text rotation), and without the cut in the line of
  an arrow or line
* The style row has a Text group for labelled shapes: the label size (a menu of
  the common font sizes) and the colour for every shape, and the alignment for
  closed shapes. The label colour is independent of the stroke colour, and one
  undo step covers all selected shapes. While a label is being typed the group
  is hidden
* The stroke width buttons of the header are now one button that opens the five
  sizes in a popover, and the Width group of the style row shows the same five
  circles. The fill menu has "None" as its first swatch
* Shapes are easier to click: their outline takes clicks within 6 screen pixels
  of the stroke, at any zoom. The empty inside of a hollow shape stays
  click-through, so it still selects what is behind it
* The eraser deletes a whole shape instead of cutting it into strokes
* Fixed: typing in a centred text box could leave stale edges of its frame on
  the page (the repainted area missed the box's full width)
* Breaking: the pen and highlighter no longer have the rectangle, ellipse,
  arrow, double arrow and ruler drawing modes. Use the Shape tool instead.
  Coordinate system, spline and the shape recognizer stay on the pen
* The shortcuts for rectangle, ellipse and arrow (`R`, `O`, `A`) and the actions
  `TOOL_DRAW_RECTANGLE`, `TOOL_DRAW_ELLIPSE`, `TOOL_DRAW_ARROW`,
  `TOOL_DRAW_DOUBLE_ARROW` and `TOOL_DRAW_LINE` now select the Shape tool with
  that kind. The older toolbar items `DRAW_RECTANGLE`, `DRAW_ELLIPSE`,
  `DRAW_ARROW`, `DRAW_DOUBLE_ARROW` and `RULER` are mapped to the matching Shape
  items. A custom `toolbar.ini` layout from before the Shape tool gets a `SHAPE`
  item in front of `DRAW`; add `toolbarVersion=2` to a layout to keep it as it
  is. Settings that had the pen or highlighter in one of the removed modes are
  reset to the default pen mode
* Removed the red delete (x) button around a selection. Delete a selection
  with the `Delete` key, the Edit menu or the command palette (`Ctrl+K`)
* Selected lines, arrows and double arrows show endpoint dots instead of the
  selection box frame. Dragging a dot moves that end with undo (`Shift` snaps
  the angle in 15° steps), and pressing inside the bounding box off the line
  falls through to the page
* Lines and arrows bind to closed shapes on the same layer both while drawing
  and while dragging an endpoint. Hovering with a linear shape tool highlights
  the bindable target outline, dropping inside or near a shape binds the end
  with an accent highlight, and holding `Ctrl` suppresses binding. Bound ends
  follow their target live during moves, resizes, rotations, label growth and
  undo/redo. Moving a linear shape alone unbinds its outside ends; deleting a
  target leaves the end in place and keeps the binding dormant (restored on
  undo, dropped on save or copy)
* Resizing a labelled shape stops where the label still fits, and labels
  re-wrap live during the resize drag (vector preview up to 256 elements)
* Shapes with opacity 0 are no longer clickable or bindable (lasso and box
  select still pick them)
* Fixed double-clicking to edit a shape label on a scaled or rotated
  selection that has not been finalised yet
* Lines and arrows support curved Catmull-Rom paths (default `Curved`) with
  native Bézier rendering and an optional `path="sharp"|"curved"` attribute in
  file format version 7
* Selected lines and arrows show midpoint insertion handles (hidden on segments
  shorter than 28 screen pixels). Dragging a midpoint adds a bend point, and
  dragging a bend point reshapes the path while re-aiming any bound ends live
* Remove a bend point on a selected line or arrow by double-clicking it or
  pressing `Delete` while hovering over it (undoable)
* Linear shapes with three or more points can bind both ends to the same target
  shape to form a loop; collapsing a self-bound three-point shape back to two
  points automatically unbinds `End` (restored together on undo)
* The style row adds a Path group (`Sharp` / `Curved`) before `Heads` for
  linear shapes in both Tool and Selection mode. In Tool mode, plain `Line`
  shows `Path` without `Heads`
* Legacy `.xopp` export now cuts linear shape strokes around their label (arrow
  heads remain unclipped)
* Generalized the contextual style bar into a borderless, animated overlay tab
  under the header bar covering Pen, Highlighter (including drawing modes),
  Eraser, Text, LaTeX, Shapes, and selected strokes/text/LaTeX. Multi-button
  groups use recessed segmented pill trays with wider inter-group spacing,
  redesigned color/fill/opacity popovers (symmetrical swatch grids, balanced
  `No Fill` / `Custom…` actions, a native `Fill stroke` switch row, and stacked
  circular-thumb opacity sliders), and redundant pen/eraser dropdown arrows were
  removed from the top bar
* Added polymorphic hover highlights (`HoverHighlight`), perimeter anchors with
  border-band snapping (`16 px` snap / `24 px` hysteresis), and extended arrow
  and line binding to Text boxes, LaTeX objects (`TexImage`), and Images (with
  optional XML `id`, `start-anchor` and `end-anchor` attributes)
* Added live LaTeX (`TexImage`) recoloring via the contextual style bar and
  floating color palette, with single-step undo and persisted
  `<teximage color="...">`
* Added a contrast-ring dot cursor on mouse hover for the Pen and Highlighter
  tools
* Fixed resized selected shapes stretching a stale raster preview after mouse
  release (now baked from transformed vector clones) and clamped horizontal
  label-box shrinking before unbreakable words overflow the border
* Breaking: saving a notebook with a PDF background now embeds the PDF. The
  `.xopp` file is a ZIP container (`content.xml`, `attachments/bg.pdf`, attached
  images and a thumbnail), and there is no "attach or link" question when a PDF
  is opened. Notebooks without a PDF are still gzipped XML. Older Xournal++
  versions may refuse or fail to open the ZIP form; to share a file with them,
  use File > Export as... > "Xournal++ legacy (shapes as strokes)", which writes
  a gzipped format version 6 `.xopp` with the PDF next to it. Old linked,
  attached and gzipped files still open, and the next save embeds their PDF
* Saving leaves PDF pages that no page of the notebook shows out of the written
  file. The open document keeps them, so undoing a page deletion still works
* Added Insert PDF Pages: pick pages of another PDF from thumbnails (click,
  `Shift` for a range, All, None, Invert) or a range such as `1-3, 5`, and
  insert them after or before the current page, or at the end
* Added page rotation by 90° either way or 180° for PDF, image and plain pages.
  The whole page turns, background and annotations together, and it is undoable
* Added "Resize and Rotate Page..." in place of "Paper Format": it also works for
  PDF and image pages, for one page, the selected pages, all pages or a range.
  Choose a paper size, width and height, an aspect ratio or a scale; the content
  is scaled to fit or keeps its size, and the annotations go along or stay where
  they are. A preview shows the result, and it is undone in one step
* Inserting, rotating and resizing PDF pages need a build with QPDF
  (`ENABLE_QPDF`, on by default). Without it, saving keeps every page of the PDF
* Export as... has a thumbnail page picker, kept in step with the range entry.
  The Pages sidebar and the File menu add "Export Selected Pages..."
* The print dialog has a tab "Pages" with the same thumbnails to pick what to
  print, kept in step with the dialog's own page range. The Pages sidebar and
  the File menu add "Print Selected Pages..."
* The print dialog starts with landscape paper if all pages to print are
  landscape, and with portrait paper otherwise
* Printing a page range no longer frees memory twice, and an open range such as
  "3-" prints up to the last page instead of nothing
* The Pages sidebar selects several pages (`Ctrl`/`Shift`+click, `Ctrl+A`),
  drags them to reorder with a drop line and auto-scroll, moves them with
  `Alt+Up`/`Alt+Down`, and duplicates, rotates, exports or deletes them together
* The Layers sidebar drags layers to reorder them and can duplicate a layer and
  show or hide all layers. The background stays at the bottom, and its context
  menu acts on the background instead of the active layer
* The sidebar can be resized again: drag its inner edge, or focus the edge and
  use the arrow keys, `Home` and `End`; a double click restores the default
  width. The width is kept across restarts, also when a small window has to show
  less of it. Chapter names that are cut in the Contents tab have a tooltip
* The sidebar tabs look like the buttons below the list, and page previews and
  layers lie in the middle of the sidebar
* Excalidraw's handwriting font Excalifont (SIL OFL 1.1) is shipped with the
  program and is the default font of new text, shape labels and links; a saved
  font setting and existing documents are unchanged. It has Latin, Greek and
  Cyrillic letters: other scripts fall back to an installed font
* Text can be highlighted: mark words in the text editor or in the label of a
  shape and press `Ctrl+Shift+H`, or use the new button next to the text color.
  One click puts on or removes the color used last; its arrow has six presets,
  "None" and a custom color. It also works on selected texts. Older versions of
  this fork open such files without the highlight and drop it when they save
* Any selected strokes, shapes, images, formulas and text boxes can be a link to
  a web address or to a page of the notebook: "Link…" in the style bar and the
  Edit menu (`Ctrl+Shift+K`). Such a link is followed like a link of a PDF: a
  click with the Hand tool, `Ctrl`+click with any other. A link to a page
  follows the page when pages are moved, and "Link" elements can lead to pages
  too. Exported PDFs keep all these links, also over a PDF background
  * Words of a text or of the label of a shape can be a link of their own: press
    `Ctrl+Shift+K` while editing, with the words selected or the cursor in one,
    or paste a web address over selected words. While editing, `Ctrl`+click
    follows it. Older versions open such files without these links and drop them
    when they save
  * Selected text of a PDF has a "Link" button in its floating bar. It underlines
    the text, and the underlined words are the link
  * Strikethrough in the text editor moved from `Ctrl+Shift+K` to `Ctrl+Shift+X`
* An apostrophe in the address of a link no longer breaks the export to PDF
* After a crash, a power cut or a kill, the next start offers the autosaved work
  ("Restore", "Later", "Discard"). Nothing is deleted unless you choose
  "Discard". Autosaves contain text that is still being typed and what a
  selection or a drag holds
* Save asks first if another program changed the file since it was opened: save
  under a new name, overwrite it, or cancel. "Overwrite" keeps the other version
  as "<name> (replaced).xopp"
* A picture or a template that was opened is never written over: the notebook
  made from it asks for a name of its own when it is first saved
* An export replaces an older file only once it is written completely, and a
  full disk is reported for SVG files too
* Print and export show the document as it was when they were started, with the
  text being typed; the text editor stays open
* You can go on working while an export runs: draw, undo, change pages and layers,
  save. The exported file is as the notebook was when you asked for it. Only
  closing the notebook, opening another one and a second export wait for it
* "Save As" onto the file which an export is still writing is refused, and an
  export does not replace a file which the notebook has begun to use meanwhile
* The preview picture in a legacy `.xopp` or `.xoj` export shows the notebook as
  it was exported, without changes made since
* Undo and redo restore the exact order, width, fill and place of what they
  change, and also cover moving, resizing and merging layers in all cases
* "Remove PDF Background" leaves lined, graph and picture pages alone; links of
  appended PDF pages lead to the right place; underline and strikethrough follow
  the text of turned PDF pages
* Up to 20 pictures can be dropped at once, each placed a little further down.
  They keep their original data, so photos stay small and animations keep moving
* A hand resting on the screen no longer disturbs the pen
* Selected elements are drawn sharply on scaled displays, and the memory for
  rendered pages has a limit in bytes instead of a number of pages
* Attributes and page styles which this version does not know, as a later version
  or a plugin writes them, stay in the file when it is edited and saved here
* The eraser is much faster on pages with very many strokes
* Closing an Open or Save dialog while it still reads the names of the folders,
  as on a slow network drive, no longer crashes
* A selection with a copy of a LaTeX formula no longer crashes while the page with
  the formula is drawn
* A plugin whose script runs for more than 10 seconds is stopped with a message
  (`timeLimit` in the `[plugin]` section of its `plugin.ini` changes the limit).
  The commands of plugins are greyed out while a job runs, and end an erasure
  before they change the page
* Plugins can ask for a version of the plugin interface with `api=2` in
  `plugin.ini` and read `xoj.apiVersion`; a plugin which needs a newer one is
  not loaded, and the plugin manager says why
* A plugin which calls one of nine functions of other Xournal++ versions
  (`app.msgbox`, `app.uiAction`, ...) is told what to use instead
* The buttons of plugins are at the end of the toolbar by themselves. A place in
  `toolbar.ini` still wins, and the plugin manager can hide the buttons of a plugin
* The keys of plugins are in the command palette and in the shortcut sheet, and the
  plugin manager says when something else uses the same key
* Plugins can add commands with `xoj.commands.add`: a command can be a switch, be
  greyed out, get another label, be removed, and have an icon from the plugin's folder
* Errors of a plugin while Xournal++ starts are shown in front of the window
* Plugins are switched on and off in the plugin manager at once, without a
  restart, and a plugin which is on can be reloaded. A plugin which fails to load
  says so there. The manager no longer forgets a change when it is used a second
  time before a restart
* A plugin can reload itself or switch itself off (`xoj.plugin.reload()`,
  `xoj.plugin.disable()`) and clean up in a function `onUnload()`
* A plugin is known by its folder's name, or by `id=` in the `[plugin]` section of
  its `plugin.ini`. A plugin in your folder now replaces a shipped one with the
  same name instead of running beside it
* While a text box or a shape label is edited, its page thumbnails and layer
  previews show it as it was, instead of leaving a gap
* Undo and redo of resized or turned elements give exactly the state before and
  after: a shape at an angle to its selection used to come back up to 6 pt too
  tall. Undoing the deletion of a selection that was just moved, resized or
  turned no longer puts the elements where they were before that
* A line width chosen while resized elements are still selected is the one they
  get. Elements dropped beside all pages return at once to where they were
* The picture of copied elements for other programs shows them resized and turned
* Search boxes follow every edit, also of typed text and hidden layers, and the
  page numbers of the PDF bookmarks in the sidebar follow inserted, deleted and
  moved pages
* Plugins can react to changes with `xoj.events.on`: a document was replaced,
  pages were added, moved or edited, or the selection, current page, tool or
  saved state changed. A function which keeps failing, or keeps answering its
  own changes, is switched off
* Selected elements stay visible in the page thumbnails and layer previews, and
  the search finds the text in them
* "Send backward" right after "Bring to front" moves several selected elements down
  together, instead of one of them to the very back. A selection moved to another
  layer is there at once, also in a file saved while it is still selected. An arrow
  bound to a selected shape follows its line width at once
* The selection stays when saving, printing and exporting
* A selected text, link or formula stays selected when undo or redo takes back or
  repeats a change of its content
* Commands which change nothing add no undo step, such as "Bring to front" for what
  is in front already, a color or a width which the selected elements have already,
  or "Delete layer" for the only layer when it is empty
* Plugins can keep their own settings with `xoj.settings` (`get`, `set`,
  `remove`, `names`): texts, numbers, true and false, and tables of these, up to
  32 levels, 64 KB for a value and 1 MB for a plugin. They are kept in
  `settings.xml`, also while the plugin is off or not installed, and
  `xoj.events.on("settingsChanged", ...)` tells the plugin about changes
* Plugins can do things by themselves and run other programs, for example commit
  the document to git when it is saved, and tell you about it with a short message
  above the page. What a plugin started ends when the plugin is switched off or
  loaded again, and when Xournal++ is closed
* For plugin authors: `xoj.timer(ms, fn)` calls a function again and again (at
  least 50 ms apart; `timer:remove()` ends it), `xoj.process.run{argv=..., ...}`
  runs a program without a shell and calls `onDone` with its exit code and output
  (at most 8 at once, 4 MiB of each output; `process:cancel()` kills it), and
  `xoj.toast(text)` shows a short message of plain text. Like events, their
  callbacks have 200 ms, wait while a job or a gesture runs, and their changes
  carry the plugin's id as `origin`
* For plugin authors: `xoj.json` reads and writes JSON, for what a plugin says to
  a program and hears from it
* For plugin authors: the output of a program can be read while it runs:
  `onLine`, `onOutput` and `onErrorLine` of `xoj.process.run`, and
  `process:stop()`, which ends the program and still calls `onDone`. With
  `keepInput` a plugin goes on writing to it with `process:write`, and `env`
  sets its variables. An option of
  `xoj.process.run` which does not exist is now an error
* For plugin authors: `programs=` in plugin.ini names the programs a plugin may
  start. The question when it is switched on names them, and it can start no
  others. `environment=` names the variables it may set for them. The plugin
  manager shows what runs, with "Stop"
* The programs which plugins run end with Xournal++ also when its terminal is
  closed, and after a bus error the open document is saved for recovery
* For plugin authors: `xoj.document` reads and changes the whole document, for
  plugins with `api=2` (it may still change). Pages, layers and elements are
  handles which stay right after undo and redo and say so when the thing is gone:
  `for _, e in ipairs(xoj.document.elements{ kind = "text" }) do print(e.text) end`.
  All that a function changes in `xoj.document.edit("Replace text", function() ... end)`
  is one undo step, and nothing has happened if it fails. `e:replaceText(old, new)`
  keeps the colors, styles and links of the words. Outside of a command of the
  user, edits need the permission `edit`
* For plugin authors: the field `data` of an element, a layer, a page and of
  `xoj.document` keeps a value of the plugin in the document's file, such as
  `e.data = { tag = "exam" }`. It is set in `xoj.document.edit`, goes with copies,
  undo and redo, and is for the same plugin only.
  `xoj.document.elements{ hasData = true }` finds what has some. A value can have
  64 KiB, and those of a plugin 1 MiB in one document
* Only a document with data of plugins gets the file format number 8; all others
  stay at 7. Older versions ask before they open it. An export as `.xoj` leaves the
  data out
* After undo or redo takes pages away, "Delete Page", the commands to move pages
  and those for the next and the last page are off where there is nothing for them
  to do
* The selection stays when the background, the color or the size of pages changes,
  and giving a page the background or the size it has adds no undo step
* "Append New PDF Pages" is one undo step and shows the first of the new pages;
  the undo step of a new page size is called "Page size changed"
* Plugins list what they need in `plugin.ini` (`files`, `processes`, `edit`, or
  `everything`), and the plugin manager shows those permissions in each row.
  Switching on a user plugin asks for confirmation before running it; shipped
  plugins and plugins already on at the first start of this version run without
  asking. If a plugin's file later asks for more permissions, Xournal++ does not
  start it, tells you why in the plugin manager and a short toast, and asks
  again when you switch it on. This guards against surprises and mistakes, not
  against a determined attacker
* For plugin authors: set `permissions=` under `[plugin]` in `plugin.ini` to a
  comma-separated list of `files`, `processes`, `edit`, or `everything` (omit
  the key for `everything` so existing plugins keep working; leave it empty for
  none). Only listed capabilities are exposed to Lua and the plugin API: without
  `files`, `loadfile`/`dofile`/`require`/`package.searchpath` stay inside the
  plugin's own folder and `xoj.plugin.readFile(path)` reads own-folder data
  files; without `processes`, `os.execute`, `io.popen` and `xoj.process.run` are
  unavailable; without `edit`, changing the document is only allowed while
  answering a user click, key or command (or a dialog opened by one), not from
  timers, events or finished processes; without `everything`, `debug`,
  `string.dump`, `os.exit`, `os.setlocale`, binary chunks and C modules are
  unavailable, and an audio recording starts only when the user asked for it.
  Scripts can query what they hold with `xoj.plugin.permissions()`. All 11
  shipped plugins now declare their permissions
* Long documents open faster and need less memory: the sidebar makes page previews
  only for the pages in and near its visible part. With the Tab key the page list
  is entered at the current page
* For plugin authors: `drawing` blocks in panels accept pointer, pen, touch, hover,
  zoom, keyboard and frame clock input (`press`, `move`, `release`, `cancel`,
  `hover`, `zoom`, `key`, `keyUp`, `tick`) and a `cursor`. Events include `width`
  and `height` of the area, drags survive `setContent`, `press`/`move`/`hover`
  may return items painted over the drawing, the plain wheel always scrolls the
  panel, `keyUp` is guaranteed on focus/window/block loss, and `tick` shares a
  per-window 1/3 time budget and stops out of sight. Added graph plotter, color
  wheel and snake examples in `docs/plugins/drawing.md`
* For plugin authors: elements of `xoj.document` have the fields `link` (where a
  click leads: an address, a page, or `false`), `image` (the picture of an image,
  with `bytes`, `format`, `width` and `height`; setting it replaces the picture)
  and `wrap` (how long a line of a text is at most). `xoj.image{ bytes = data }`
  makes a picture out of the content of a PNG or JPEG file. See
  `docs/plugins/document.md`

## 1.3.8

* Fix QPDF export when background PDF has a CropBox (#7701)
* Fix crash when setting locale up fails (#7702)
* Fix memory leaks (#7756)
* Fix locale-dependent parsing of metadata files (#7756)
* Update dependencies in OSX bundles (#7724)
* Updated translations - Rename language zh to zh_CN

## 1.3.7

* Fixed Lua API changeToolColor not recognizing some tool names (#7631)
* Fixed failing assertion when right clicking (#7669)
* Updated translations

## 1.3.6

* Fixed several issues with button configuration (#7526)
* Added mutex locks for lua write functions (#7551)
* Updated Debian dependency for libxml2 (#7418,#7578)
* Added Ubuntu 26.04 (resolute) build target (#7450)
* Fixed enable/disable copy/cut actions when selecting text in TextEdition (#7575)
* Fixed data-race related segfault in RenderJob::renderToBuffer() (#7581)
* Fixed "System default" audio device resolving to null device instead of default (#7591)
* Fixed compilation warnings (#7600)
* Fixed several issues with the "Add Pdf Page" dialog (#7592,#7602)
* Updated translations

## 1.3.5

* Fixed crash when exiting after playing sound (#7352)
* Fixed some button-to-tools configuration issues (#7365)
* Fixed crash involving page background selection (#7347)
* Added multidevice support for X11 palm rejection (#7336)
* Reduced PDF cache retention for off-screen pages (#7384)
* Fixed moving display when selecting "Fit to Screen" (#7427)
* Fixed disabled "Merge layer" menu entry (#7415)
* Fixed a concurrency crash when using layers (#7415)
* Improved setting up environment on MacOS (#7358)
* Fixed typos in some displayed strings (#7498)
* Fixed "Missing background" display when missing PDF page (#7485)
* Bumped dependency versions on MacOS and Windows (#7343, #7441)
* Added Georgian translations
* Updated translations

## 1.3.4

* Fixed a crash when invoking the floating toolbox with the Laser pointer on (#7217)
* Fixed sometimes missing page numbers in sidebar (#7254)
* Improved scrolling/zooming performances (#7230)
* Windows: Fixed URI activations (#7221)
* Make default Plugins compatible with Lua 5.5 (#7306)
* Updated translations

## 1.3.3

* Fix undo/redo crash with automatic page insertion (#7071)
* Fix missing GtkSourceView dependency in Ubuntu packages (#7107)
* Fix AppImage/Snap relative paths (#7148)
* Silent errors when parsing some files are no longer silent (#7109)
* Fix more UTF-8 conversion issues (#7113)
* Report failure to open recent files (#7132)
* Fix rendering of single-dot strokes (#7173)
* Fix horizontal alignment of pages (#7139)
* Fix toolbar item "Draw line" being wrongly enabled (#7189)
* Improve zoom/scroll responsivity (#7199)
* Updated translations

## 1.3.2

* Fix Windows UTF-8 conversion issues (#6888)
* Fix sidebar layout when resizing and changing tab (#7060)
* Fix missing lines/dots in graph/dotted backgrounds (#6968)
* Fix change in new page behaviour with PDF background (#7055)
* Fix crash on Windows when background PDF is missing (#7019)
* Fix crash on Clipboard IO error (#7009)
* Make Plugin openFile API comply with forceOpen parameter (#6961)
* Fix CLI behaviour on error (#6956)
* Restore GtkSourceView support (#6969)
* Fix recoloring when light color is lighter (#6948)
* Fix image orientation on Drag-n-Drop pasting (#6943)
* Fix crashes when using touchscreen in Setting->Input panel (#6916)
* Updated translations

## 1.3.1

* Restored the rendering of graph backgrounds used before the 1.3.0 release (#6894)
* Fixed image loading on Windows (#6893)
* Fixed various issues when using automatic display DPI detection, like clipboard pasting not working (#6887)
* Fixed a bug where changing the color through the Lua API changed the alpha channel (#6889)
* Fixed a crash when triggering automatic page addition by dragging a selection (#6868)
* Fixed a crash when saving an empty text node (#6886)

## 1.3.0

This is a new minor version of Xournal++, including many new features and plethora of bug fixes from the community:

* PDF exports now preserves the background PDF's inner structure (hyperlink, comments, ...) (#6364, #6545, #6831)
* The color palette can now be selected in the preferences (#3767)
* Grid snapping now follows the displayed grid for all background types (#6790)
* New graph background with periodically thicker lines (#6751)
* New laser pointer tool, writing ephemeral strokes (#6391, #6592)
* Allow to use an external editor for LaTex entries (#6476, #6529)
* Add the possibility of recoloring the screen output (e.g. for night mode or accessibility) (#6090, #6195, #6203)
* Add the possibility of choose the PDF marker opacity (#5139)
* Configurable behaviour in fullscreen or presentation modes (#5130)
* Allow to optionally scroll beyond the page's edges (#4855)
* Changes to the toolbar interface:
  * The toolbars can now contain several instances of the same button (#5426)
  * New toolbar item for enabling/disabling touch drawing (#6479)
  * New toolbar item for showing/hiding the sidebar (#6239, #6708)
* 4 new plugins are shipped with the app (#4528, #4884, #5836, #5837)
* Major changes in the plugin interface:
  * New API to interact with in-app actions (#6588)
  * New API for font configuration (#6710)
  * New API for managing the floating toolbox (#6682, #6788)
  * New Toolbar entry for plugin text output (#6601)
  * New API to fetch config, state or data folders of plugins (#6155)
  * New API to change zoom levels (#5845)
  * Replaced the API for file opening and saving (#5723)
  * New Lua definition file to improve development environment (#5572)
  * New API to interact with content (#4832, #4884, #5029, #5061, #5836, #5837, #6023, #6034, #6501)
  * (MacOS and Windows) Our releases now ship LuaGObject for plugins to create their own interface (#6572)
* The application is now wrapped in a launcher that will show error messages in case of a crash (#6563, #6777)
* Add a device testing area in Settings->Input, for easier testing, configuration and bug reports (#6491)
* Better unicode handling on Windows (#5640, #6757)
* Faster rendering of strokes (#6385, #6685)
* Automatic detection of screen DPI value (#6556)
* Rewrite of selection logic, improving performances, and fixing many bugs and crashes related to it (#5317, #6361, #6664)
* Improve display performances (#6642)
* All parts of the interface are now open for translation (#5226)
* Add possibility of adding a layer below the current layer (#6427)
* New command line options: Open PNG files (#6402), Open PDF in attached mode (#5228)
* (MacOS, Windows) Ship GTK-demo in our releases to help with bug reporting (#6192)
* (Linux) Add caption to appdata (#6193)
* More options in file naming (#6171)
* (Unix) Metadata migration to $XDG_STATE_HOME (#5855, #6070)
* Progress towards porting to GTK4 (#4763, #4796, #5078, #5079, #5481, #5500, #5585, #5591, #5602, #5630, #5631, #5644, #5646, #6440)
* Consistently save new asset names as relative paths (#6540)
* Many smaller improvements and bug fixes. Many code-base improvements.
* Updated translations

For downstream package maintainers: changes in cmake flags and compile-time dependencies
* New flag `ENABLE_QPDF` (default=on) adds a compile-time dependency to qpdf (for better PDF exports).
* New flag `ENABLE_AUDIO` (default=on). Disabling it removes the (preexisting) dependency to portaudio and sndfile.
* New flag `MAN_COMPRESS` (default=on). Disabling it leaves the man pages uncompressed.
* New flag `ENABLE_CPPTRACE` (default=on) will fetch and include cpp-trace (to generate crash reports).

## 1.2.10

* Fixed Continuous Integration
* Updated translations

## 1.2.9

Bugfixes from various community contributors:

* Fix display bug when running release version after having run the development version (#6681)
* Fix Clipboard pasting issues (#6679)
* Fix attached attribute on document load (#6678)
* Prevent export from mistakingly overriding the background PDF (#6675)

## 1.2.8

New Windows ARM and Ubuntu ARM releases are now available (#6482)
This release also includes bugfixes from various community contributors:

* Fixed delete selection button not working in some situations (#6432)
* Made the selection algorithm more intuitive (#6433)
* Fixed various visual artifacts (#6461, #6462, #6596)
* Fixed some behavior of Mouse+Keyboard combo devices (#6473)
* Fixed filename extension stripping (#6546)
* Fixed CLI using relative paths (#6539)
* Fixed crashes due to race conditions (#6567)
* Fixed crash involving kinetic scrolling (#6485)
* Fixed crash that sometimes happened when quitting without saving (#6577, #6581)
* Made using GtkSourceView and Plugins proper CMake options (#6585)
* Fixed crash when changing keyboard layouts on Windows (#6482)
* Fixed default filename processing on Windows (#6634)
* Bumped dependency versions on MacOS (#6498)
* Updated translations

## 1.2.7

The support for Ubuntu 20 LTS is dropped.
This release also includes bugfixes from various community contributors:

* Improved error logs (#6319)
* Fixed some undefined behaviours that may have caused crashes (#6326)
* Fixed some memory leaks (#6356)
* Ensured timers are cancelled on exit (#6351)
* Fixed handling of linebreaks in latex tool (#6374)
* Linux: forward crash signals to system handler after emergency save (#6392)
* Fixed wrong glyph spacing in texts using small fonts (#6393)
* Windows: Fixed opening of UNC paths (#6409)
* Fixed rasterization of Tex elements on PDF/SVG export or printing (#6395)
* Updated translations

## 1.2.6

Bugfixes from various community contributors.

* Fixed a weird behaviour when drawing the outline of the compass multiple times (#6265, #6256)
* Exposed selected text to the windowing system for accessibility purposes (#6221, #6215)
* MacOS: Fixed loading of jpeg images from the PDF background (#6184, #6167)
* MacOS: Fixed CJK and Cyrillic font rendering (#6285, #3474)

## 1.2.5

Bugfixes from various community contributors.

* Fixed a regression causing "Out of memory" error when exporting some PDF files on Windows (#6124)
* Fixed a regression causing a crash when exporting on Linux (#6084)
* Allow undo/redo for changes of page size (#6096)
* Add Ctrl+= as a shortcut for zomming in (#6076)
* Fixed a crash when importing some SVG images (#6087)
* Make the geometry tools appear in the middle of the view (#6012)
* Fixed labels in plugin manager (#5992)
* Fixed missing translations in Windows releases (#5973)
* Fixed many issues with Windows installer (#5988)
* Updated translations

## 1.2.4

Bugfixes from various community contributors.

* Fixed various dark/light theme inconsistencies (#5583)
* Improved edge panning for large selections (#5578)
* Made the "do you want to replace" dialog to stay on top (#5550, #3253)
* Made the OK button default in the PDF Export settings dialog (#5558, #5557) 
* Allow missing terminating newlines and empty lines in .gpl files (#5728, #5724) 
* Fixed thumbnailer previews not always showing up (#5551, #5534)
* Fixed potential issues with sliders and LaTeX preview (#5864)
* Fixed an issue with the list of recent files (#5894)
* Fixed crashes related to undo/redo with page transitioning elements (#5936, #5931 #5910, #1232)
* Fixed a potential crash when entering the presentation mode (#5922,  #2943)
* Fixed a crash in the crash handler (#5622, #5618)
* Fixed a drawing related crash (#5662, #5659)
* Fixed some memory leaks (#5597)
* Windows: Fixed conversion problems with paths (#5640, #5638, #5606)
* MacOS: Fixed titlebar color (#5651)
* MacOS: Added support for opening xopp-files from Finder (#5950)
* Appimage: Added universal input method data (#5603)
* Added Ubuntu 24.04 and MacOS ARM builds (#5898, #5783)
* Fixed inconsistencies in tool names (#5961)
* Updated translations

## 1.2.3

Bugfixes from various community contributors.

* Fixed spline live segment display (#5240, #5237)
* Allowed pulling spline tangents outside of page (#5298, #5277)
* Fixed redundant negative pressure values (#5241, #5238)
* Fixed asymmetrical fill of arrow shapes (#5258)
* Fixed zoom jumping and zoom steps (#5108, #4678)
* Fixed touchpad+trackpad combo (#5288, #5287)
* Fixed long text being truncated in LaTeX tool (#5264, #3293)
* Fixed background color in the LaTeX editor (#5307)
* Fixed window maximize state saving (#5302, #5245)
* Fixed project homepage url not being written into xopp-file (#5322)
* Improved backtrace that now prints source files and line numbers (#5312)
* Made .deb packages being built using the RelWithDebInfo build type (#5344)
* Fixed a bugs with empty repaint regions during PDF text selection, text search
  and while using the vertical tool (#5348, #5343, #5393)
* Fixed stroke replacement preventing a crash while the app is hanging (#5366, #5362)
* Fixed wrongly sized loading pages (#5399, #5102)
* Improved error checks for saving operations avoiding corrupt autosave files (#5361, #4934)
* Fixed OK button sensitivity in the PDF page selecction dialog (#5441)
* Added undo handler for missing PDF replacement (#5443, #5435)
* Fixed a filesystem error on MacOS when a document is autosaved the first time (#5485)
* Fixed the PDF filter in the Export as PDF dialog (#5490)
* Fixed toolbar management segfault and out of date menu (#5510)
* Fixed a bug with corrupt PDF exports when exporting only part of a document with an 
  outline (#5512)
* Enabled font hint metrics in PDF export to improve text alignment (#5454, #5405)
* Added IME support to AppImage (#5520, #5493)

## 1.2.2

Bugfixes from various community contributors.

* Fix undefined behaviour due to signal callbacks wrong type (#5057)
* Fix reference handling of sidebar widgets, fixing crashes and warning (#5083,
  #5074, #4026)
* Default build type is now "RelWithDebInfo" (#5118)
* Fix error message when trying to open an autosave file (#5140)
* Fix empty toolbars being shown (#5160, #5051)
* Add a device id check for input sequences, so devices don't interfere with one
  another anymore (#5170, #5116, #5087)
* Fix a bunch of memory leaks (#5164, #5216)
* Properly read PDF files as binary, fixing some reading issues (#5174, #4740)
* Remove unsafe symbols from document name generation (#5144, #5123)
* Fix crash when a modification happens outside of the cached pages (#5144, 
  #5178, #5162, #5046, #5126)
* Fix audio output settings being off by 1 (#5205)
* Clarify CrashLog message: deleting the crashlog will stop the message from popping up (#5214)
* Fix a crash when pressing both mouse buttons at once (#5210, #5149)

## 1.2.1

Bugfixes from various community contributors.

* Added a default toolbar, so that the app does not start without toolbar on
  new installations (#4997, #5011, #5015).
* Added exception handling to color palettes loading to prevent a possible
  crash (#4994, #5016).
* Added an age filter on crash logs reported at startup. Now only crash logs
  no older than one week will be considered relevant (#5022).
* Fixed opening crash logs and opening the directory containing the crash logs.
  This affected the Windows build and (only for directories) the flatpak and
  snap packages on Linux (#4976).
* Changed the link address when sending a bugreport about a recent crash log
  such that the appropriate template from the xournalpp/xournalpp repository
  is used (#5032, #4910, #5084).
* Added a missing double arrow preference to the button configuration dialog,
  therewith also fixing selections below "Draw Arrow" (#4989).
* Fixed occurring negative pressure values that previously resulted in a crash
  due to a failing assertion (#5025, #5028).
* Added options to the command line and preferences to disable the audio system
  used for audio recording (#3905, #3531, #5020, #5068).
* The official release builds are now built in "RelWithDeb" mode as intended
  before. In particular they will not crash on failing asserts any more (#5042).
* Linux: The official release builds are now compiled with the gtksourceview
  styling for the LaTeX tool (#4996).
* Updated the package description with the new features from v1.2.0 (#5056).

## 1.2.0

This is a new major version of Xournal++ with many new features, improvements,
and bug fixes thanks to contributions from the community.

* **Breaking Changes**:
  * Linux: support for Ubuntu 18.04 has been dropped. Dependency versions are
    now pinned to those used in Ubuntu 20.04.
  * Linux: added an optional dependency on gtksourceview4
* Added PDF text selection tools (#1745, #3326, #4362)
  * Two new tools have been introduced, "Select Linear PDF Text" and "Select PDF
    Text In Rectangle", used for selecting text on background PDFs. The tools
    support "linear" and "area" selection modes. Double/triple clicking enables
    line and paragraph selection, respectively.
  * The toolbox has buttons that allow a user to: 1) copy the selected text,
    2) generate a highlight stroke over the selected text; 3) generate a stroke
    to strike-through the text; 4) generate a stroke to underline the text;
    and 5) toggle between linear and rectangle selection.
  * Clicking on a link with one of the text selection tools will open a popup
    that can be used to navigate to the corresponding PDF page (if it exists) or
    display a clickable URL (#1027, #4412, #4673).
  * Pressing `Ctrl+C` will copy the selected text to the clipboard (#4436,
    #4784).
* Added Setsquare Tool and Compass Tool
  * The Setsquare Tool toggles a virtual setsquare, which can be used for
    measurements and as a guide for drawing straight lines (#3082, #3882,
    #4211, #4532, #4422).
  * The Compass Tool toggles a virtual compass, which can be used for drawing
    circles, arcs, and radial line segments (#4443, #4422).
  * Mouse, stylus, and touchscreen input can be used to interact with the
    Setsquare and Compass Tools.
  * See the website for more information.
* Colors
  * Added new custom color palette support (#2379). A custom color palette can
    be created in `.gpl` format in the Xournal++ config folder. See the website
    guide for information on how to create a `.gpl` file.
  * Changed the color picker so that it opens with the currently selected color
    by default (#4569, #4575).
  * Fixed the color picker dialog appearing on a different screen in
    multi-screen setups (#4519, #4543).
* Image Tool
  * Added support for loading any image format supported by GDK Pixbuf (#3782).
    For backwards compatibility, images are still saved in PNG format.
  * Fixed some bugs with copying and pasting images (#4466).
  * Fixed image orientation data not being handled properly (#4577, #4583).
* Text Tool
  * Added functionality to automatically select the currently editing text if
    switching to a selection tool (#1169, #4315).
  * Fixed some bugs when handling IM input, improving compatibility for some
    IMEs such as `gcin` (#3841, #4937).
  * Fixed text input remaining active after changing pages (#4027).
  * Fixed bold toggle also removing italics (#4417).
  * Fixed pasted text not using the color of the text tool (#4466).
  * Fixed an issue where `Ctrl+Alt+Left` (or right) would cause the layer to
    change instead of selecting the previous (or next) word (#977, #4797).
* Hand Tool
  * Changed selections to hide the controls when the Hand Tool is selected (
    #4419).
  * Added capability to interact with links on the background PDF (#1027,
    #4412, #4673)
* Stroke and eraser tools
  * Added a system cursor option (#3540).
  * Added stroke cap styles to the file format (#3326).
  * Added a "double ended arrow" stroke style (#2362, #3946).
  * Added a Preferences setting for setting the minimum size of the shape
    recognizer (#4283).
  * Added a toolbar item for changing fill opacity (#4263).
  * Added each line style as a new, individual toolbar item that can be added
    in toolbar customization (#4565).
  * Added a Preferences setting to set the visibility of a stylus-activated
    eraser (#4665).
  * Improved minor graphical aspects of the fill opacity dialog (#3515).
  * Improved performance by rendering strokes with integer coordinates (#4080).
  * Improved the arrow stroke style by scaling the arrow head by line length
    for small arrows (#4055).
  * Rewrote the stroke rendering code to fix bugs and improve performance
    (#3480, #3580, #4304).
  * Rewrote the Eraser tool to be faster and more reliable (#3532, #997, #949,
    #3537).
  * Rewrote the ellipse stroke type to reduce the number of points while
    (roughly) maintaining the same look (#4137, #4320).
  * Fixed a bug where stroke stabilization could produce NaN pressure values,
    causing them to become invisible when exported to PDF (#4381, #4401).
  * Fixed issues involving documents that contain strokes with negative or NaN
    pressure values (#4354, #4401). When such documents are now loaded, points
    with NaN pressure values will automatically be removed.
  * Fixed a bug in the stroke stabilizer where the stroke pressure value may
    sometimes not be set on the last point (#4676).
* Toolbars
  * Added new "Export as PDF" toolbar item (#3508). It and the "Print" toolbar
    item have also been added to the default layouts.
  * Added "Spacer" and "Separator" toolbar items for creating extra space in
    toolbars (#4644, #4674).
  * Fixed a crash that occurs if the application is closed while toolbar
    customization is open (#4559).
  * Updated the default `toolbar.ini` (#4670).
* Layers
  * Added a context menu for the layer sidebar preview (#3204).
  * Added a feature for merging layers down. This can be accessed via the
    `Journal`menu or the new layer preview context menu (#2784, #3204).
  * Added `Edit > Move Layer Up/Down` menu items for moving layers up/down
    (#4352).
  * Added a CLI flag to choose which layer(s) to export (#4143).
  * Added two new tools, "Select Multi-Layer Rectangle" and "Select Multi-Layer
    Region", which are like the existing rectangle/region select tools but can
    be used to select objects on a different layer than the active one (#4413).
* Plugins
  * Added new plugin APIs, including export options, getting page info, adding
    strokes, adding images etc. (#3677, #3566, #3688, #4359, #4397, #4858).
  * Added a new plugin "Export" used to export the current document to PDF, SVG,
    or PNG format with `<Shift><Alt>p/s/n`, respectively (#3566).
  * Added a new plugin "HighlightPosition" used to toggle the cursor highlight
    (#3023).
  * Added support for additional plugin loading paths (#1155, #2422). Notably,
    plugins will also be searched for in the `plugins` folder contained in the
    user's config directory (see the "File Locations" section of the
    website/guide for where to find this folder).
  * Added an `ACTION_TOGGLE_PAIRS_PARITY` used for programmatically changing
    between single and paired page mode. This is currently only accessible
    through the plugin API (#4424).
  * Added a new feature to `app.registerUI` to register custom toolbar items
    (#2431, #2936, #4669, #4671).
  * QuickScreenshot plugin: added `maim` and `xclip` program support (#3718).
  * Improved error handling so that the plugin API returns actual Lua errors
    (#4652).
  * Fixed several issues with plugin-disabled builds (#4726, #4728, #4746).
* Audio recordings
  * All elements without audio now become faded when the Play Object tool is
    used (#2874).
  * Windows: fixed issues with saving/loading audio files with unicode
    characters in their names (#3783).
* Vertical Spacing Tool
  * Added capability to move elements above the line by holding Ctrl (#3334).
  * Improved performance (#3334, #4306).
* TeX Tool
  * Reimplemented the LaTeX editor using the gtksourceview library (#2809),
    enabling multiline input, syntax highlighting, undo/redo, word wrap, and a
    resizable code editor.
  * Added a tab for viewing the output of the TeX command (#2809).
  * Added Preferences settings for changing the syntax highlighting theme, word
    wrap settings, font, default formula, and other settings (#2809, #4264).
  * Changed the TeX background color to become dark when a light font color is
    selected (#2809).
  * Fixed a bug where editing existing TeX will cause its position to change
    (#4415, #4430).
  * Fixed a memory leak (#4088)
* PDF support
  * Added "Xournal++" as the "Creator" in exported PDF metadata (#3523).
  * Added button to propose replacement background PDF if it is missing and a
    file with a similar name is found in the same folder as the `.xopp` file
    (#4165)
  * Added a "default PDF export name" setting that is used when exporting PDFs
    to support wildcards/placeholders for name, date, and time (#2897, #4599,
    #4854).
  * Minor performance improvements (#4004, #4704).
  * Fixed a crash that occurs when exporting to PDF from the command line, but
    the background PDF does not exist (#4584, #4681).
* Floating toolbox
  * Added capability to open the floating toolbox with a secondary button
    (#3270).
* View modes (#4514)
  * The individual default, fullscreen, and presentation modes have been
    reorganized into a "View Modes" setting in Preferences.
  * The "Hide menu bar" and "Hide sidebar" settings now work correctly
    with these view modes (#2773).
  * Changed the `F5` shortcut so that it can also be used to leave presentation
    mode. Removed the `ESC` shortcut to leave presentation mode, which
    conflicts with cancelling a selection (#4480).
* Optimizations
  * Refactored the rendering system, leading to performance improvements, bug
    fixes, and code that is easier to extend with new features (#1795, #4051,
    #3480, #3503, #3969, #3985, #3990, #4304, #4137, #4417, #4158, #4159,
    #4687, #4442, #4271).
  * Improved rendering performance by eliminating unnecessary redrawing
    (#4502, #4493, #4659, #4611, #4637, #4672).
  * macOS: significantly improved performance due to GTK version upgrade to
    3.24.38.
* Packaging
  * Added build flags to force or disable X11 linking (#4146).
  * AppImage: added support for AppImageUpdate (#1915, #4265, #4781, #4793).
  * Windows: the installer will now record the installed version in the
    Windows registry (#4548).
    macOS: added a script to build a .dmg for Xournal++ (#4371).
* Miscellaneous
  * Improved file size of documents with large amounts of stroke data by up to
    15% (#4065).
  * Improved the page range validation UX in the export menu (#3390).
  * Added a `Journal > Duplicate Page` menu item (#3831, #4313).
  * Added code to detect and fix documents with pages that have the corrupt page
    type "Copy" (#4139).
  * Added built-in support for the existing Lucide Light and Lucide Dark icon
    themes (#4039, #4063).
  * Added an action for toggling the cursor highlight (#3023).
  * Added a Preferences setting for choosing whether to show the file path in
    the titlebar (#3921, #3934).
  * Added an `Edit > Select All` menu option for selecting all elements on the
    current layer (#1917, #4024).
  * Added margin width and line spacing parameters to be used for
    `pagetemplates.ini`, allowing the vertical margin lines to be moved and the
    line spacing to change (#1713, #3542, #3969).
  * Added a keyboard shortcut `Ctrl+Shift+Z` for redo (#1323, #4292).
  * Added a menu item to the bottom of the recent files list for clearing the
    recent files list (#4410, #4440).
  * Added keybindings for switching to the first 10 colors in the palette to
    keys 0-9 (#2007, #4416).
  * Added vim keybindings `Shift+j` and `Shift+k` for page scrolling (#4573).
  * Refactored key event handling such that key-press and key-release events
    are first propogated to the focus window and up the focus chain container,
    thus allowing for plugins using keyboard shortcuts that would otherwise
    conflict with the text tool (#4797, #4811).
  * Added a new setting for automatically appending a new page to the document
    when scrolling to the last page (#1343, #4311).
  * Added page numbers to the sidebar page previews, which can be configured
    in the Preferences (#4624, #4693).
  * Changed version numbers in About window to be selectable text (#4152).
  * Changed the About dialog to hide the Git commit info if it is not found
    (#4537).
  * Changed the autosave directory from the user config folder to the user cache
    folder (#3587).
  * Changed the "Apply to current page" button so that it is disabled in the
    page type dropdown menu when "Copy current page" is selected (#4142, #4255).
    This helps to ensure that the corrupt "Copy" page background type cannot
    actually be produced in a document (see #4127).
  * Fixed the cursor highlight clipping when the sum of the radius and border
    width exceed 60 pixels (#3023).
  * Fixed the cursor highlight not showing with "None" cursor type (#3023).
  * Fixed the cursor not immediately changing when activating the vertical space
    tool (#4851, #4864).
  * Fixed a scrolling bug when undoing page insertion (#2757, #4875).
  * Linux: fixed Hand Recognition not working on X11 (#4043).
  * Fixed a bug where floating point values would not be parsed correctly in
    `pagetemplates.ini` (#3655, #3676).
  * Fixed several memory leaks and other issues (#3748, #4554, #4679, #4680).
  * Fixed a bug where grid backgrounds with borders would not be rendered
    correctly (#3969).
  * Fixed the line style toolbar item not being updated correctly when selecting
    existing stroke elements (#3793, #4089).
  * Fixed a crash that occurs when using Annotate PDF to open a non-PDF file
    (#3368, #4526).
  * Fixed potential race conditions (#4533).
  * Fixed a potential crash that can occur when adding a color selection
    toolbar item to a side toolbar (#4505, #4535).
  * Fixed an issue where failing to create a backup during saving would silently
    abort saving instead of informing the user (#4675, #4715).
  * Fixed a bug where undo/redo would not deselect the current selection (#4609,
    #4725).
  * Added undo/redo for selections moved via keyboard (#4835, #4842).
  * Fixed a bug with changing linestyle via toolbar or plugins not working
    properly (#4831, #4827, #4823).
  * Fixed a "File Bug Report" dialog that has never been shown but should now be
    shown when an error log is detected on startup (#4808).
  * Improved the CrashLog by adding the Xournal++ and Gtk versions as well as
    every log message issued via g_message, g_critical, g_debug and so on (#4848).
  * Fixed a mismatch between the app id the window sets and the name of the desktop
    file, leading to the Wayland icon being shown instead of the Xournal++ icon.
    The program name and StarupWMClass were therefore changed from xournalpp to
    com.github.xournalpp.xournalpp (#4870, #4887).
  * Replaced deprecated icons, which are missing on newer versions of GNOME as
    well as Windows and macOS builds (#3945, #4544).
  * macOS: fixed clipboard image paste not working (#3455, #4489).
  * macOS: fixed audio recording by compiling libsndfile with external libraries
    (#4656, #4371).
  * Removed old MIME types from XDG desktop metadata files (#4130).
  * Fixed header includes for compiling with GCC 13 (#4912).
  * Define MAX_PATH if undefined to address Hurd build failure (#4962).
  * Other minor code cleanup and improvements.
  * Initial preparatory work to migrate to GTK4 (#4441, #4448).
  * Updated translations.

## 1.1.3

* Fixed a crash that occurs when trying to add/edit/test LaTeX if LaTeX is not found (#4334, #4345)
* Fixed a crash that could occur when quitting when using a touchscreen device (#4343, #4373)
* Fixed a bug that closed text fields immediately after creating them with a secondary mouse or stylus button (#3983, #4309)
* Added a setting in the preferences to disable Gtk inertial scrolling, avoiding weird scrolling on some devices (#4013, #4420)
* Linux: added an Ubuntu 22.04 release build (#4411)

## 1.1.2

Bugfixes from various community contributors.

* Fixed application window being dragged unintentionally when dragging from
  toolbox or menu bars (#3901, #3907).
* Fixed CLI export failures caused by not using the C locale (#3939, #3944).
* Fixed a bug where the Default Tool does not update the tool icon (#3918,
  #3947).
* Fixed a bug where currently editing text boxes would not unfocus when moving
  to a different page (#3765, #4027).
* Fixed stylus/mouse inputs being detected twice for some tools (#4162).
* Fixed a crash that occurs when a plugin calls `app.getDocumentStructure()`
  (#4192, #4196).
* Fixed a memory leak that occurs when using the Stroke Recognizer (#4258).
* Fixed a crash that occurs on some Linux distros when opening a save dialog
  after using the text tool (#4279, #4280).
* Fixed a potential crash in toolbar customization (#4293).
* Fixed a crash that can occur when "Apply Background to All Pages" is undoed
  and then another action is performed (#4139, #4297).
* Fixed PDF Attach Mode settings not loading correctly (#3189, #4228).
* Improved performance of Text Tool rendering by eliminating unnecessary redraws
  (#3810, #4000, #4074, #4135, #4136).
* Improved LaTeX Tool error message when running inside Flatpak by providing
  steps on how to install the TeXLive extension (#3996, #4259).
* Windows: fixed a crash in the installer (#4041, #4062).
* macOS: changed the way the Xournal++ is launched to avoid some potential
  issues (#4087, #4090, #4287).
* Linux: fixed linker errors associated with backtrace library (#3817, #3819).

## 1.1.1

Bugfixes from various community contributors.

* Added `Minimal Top` and `Minimal Side` default toolbar layouts.
* Added code to use GTK dark theme variant on startup if "Use Dark Theme" is
  enabled in Preferences (#2771).
* Improved Ctrl+Scroll zooming (#3358).
* Improved behavior of stroke recognizer when a stroke is recognized as a line
  (#3279, #3285).
* Changed "Content" tab in sidebar to be hidden instead of disabled if no PDF
  outline is available (#3359).
* Changed panning behavior when an object is selected (#2893, #3776)
  * The panning speed scales linearly up to some maximum multiplier,
    configurable in Preferences under `View > Selection Edge Panning`.
  * This fixes the absurdly fast edge pan speed bug (#2889).
* Changed the application `.svg` icon with minified versions (#3345), fixing a
  bug in the icon transparency in KDE Plasma (#3280).
* Fixed pinch-to-zoom calculation error when using `Drawing Area > Scrolling
  outside the page` vertical/horizontal space options (#3298, #3372).
* Fixed a crash that occurs when using the `gcin` IME with the text tool
  (#3315, #3500, #3511).
* Fixed freezing when annotating PDF files (#3585, #3593, #3761).
* Fixed a crash that occurs when "autoload most recent" is enabled but no recent
  files are available (#3734, #3738).
* Fixed inconsistent rendering of filled highligher strokes (#2904, #3355).
* Fixed a bug where single dot strokes would not use pressure sensitivity
  (#1534, #3344).
* Fixed a bug where the first point in a highlight stroke would incorrectly have
  a pressure value when it should not (#3651, #3652).
* Fixed a bug where snapping would prevent text being created close to each
  other (#3352, #3353).
* Fixed a bug where "PDF background missing" would appear behind a transparent
  image background (#3185, #3350).
* Fixed a bug where toolbar button locations would be off-by-one after
  restarting the program (#2970, #2980).
* Fixed undo/redo of layer renaming also affecting the currently selected layer
  (#3257, #3297).
* Fixed a bug where PDF outlines would be exported incorrectly with some locales
  (#3388, #3551).
* Fixed a bug where the PDF background selection dialog that appears when adding
  a new page would not show the last row of PDF page thumbnails (#3744).
* Fixed a bug where a non-lowercase PDF file extension like `.PDF` would cause
  PDF loading to fail (#3548, #3590).
* Fixed a bug where `.xopp` files with dots before the `.xopp` file extension
  would be saved with the wrong file name (#3330, #3333).
* Fixed an issue where backups created during save (e.g., `~*.xopp` files) are
  not deleted (#1498, #3399, #3445).
* Fixed various memory leaks and related bugs (#3392, #3420).
* Fixed the MigrateFontSizes plugin not loading correctly when both GTK 3 and
  GTK 4 are installed (#3428).
* Fixed issues with version number information on some platforms (#2820, #3492).
* Linux: Fixed a bug where tools would be activated on hover when
  TabletPCButtonEnabled is set (#3724, #3658, #3701).
* MacOS: updated the application so that it runs on MacOS Monterey (#3759).
* Windows: Fixed a bug that caused some input methods for non-English text
  (e.g., Chinese, Korean, etc.) to not work (#1997, #3402).
* Windows: Fixed several bugs causing fonts to load incorrectly, including when
  the application is opened outside of the installation `bin` folder or when
  other languages are used (#3207, #3371, #3474, #3534, #3477, #3426).
* Windows: Fixed an issue where a console window would briefly flash when
  starting the application (#2704).
* Updated translations.
* Other non-user-visible internal refactoring, minor bug fixes, and potential
  performance improvements.

## 1.1.0

This is a new major version of Xournal++ with many new features, improvements,
and bug fixes thanks to over one year's worth of contributions from the
community.

* **Breaking changes**:
  * Xournal++ now follows the [XDG Base Directory
      Specification](https://specifications.freedesktop.org/basedir-spec/basedir-spec-latest.html)
      (#1101, #1384). The configuration files will now be stored in an
      appropriate platform-specific user data folder. Old configuration files
      will be copied automatically if the new user data folder does not exist.
  * For users that have non-default DPI settings, text elements in old
      documents may be displayed with incorrect sizes/positions. A new plugin is
      included to fix the positioning of these text elements. See the relevant
      bug in the "Text tool" section below.
  * The old input system has been removed, which may affect some users.
  * Windows: The installer has been updated, fixing many issues such as:
      incorrectly set up registry keys, missing uninstaller entry, missing
      entries in Open With context menu in Explorer, missing icons, etc. (#2606,
      #2585, #2387, #2141, #2036, #1903, #2666, #3215). When upgrading from
      1.0.18, you **must not run the uninstaller**; instead, run the updated
      installer, which will clean up files from the old install and fix the
      registry key entries. **If you are downgrading from 1.1.0 to 1.0.18 or
      older, you must run the uninstaller first.**
  * Linux: Support for Ubuntu 16.04 (and older distros) has been dropped.
      Please use a distro from 2018 or later, such as Ubuntu 18.04 or Debian
      Buster. The dependency versions have been updated accordingly.
  * Linux: The thumbnailer program has been renamed from `xournal-thumbnailer`
      to `xournalpp-thumbnailer` in order to fix tab completion (#1752).
  * Linux: Xournal++ now has a hard dependency on `librsvg`. This should not affect
      end-users, only maintainers and packagers.
  * The code has been updated to use C++17 (#1485) and must now be compiled
      using a supported compiler version, such as GCC 7 or Clang 5 (or newer).
  * MacOS: Dropped support for macOS High Sierra; minimal version is now
      Catalina (#2989)
* Document viewing
  * Changed page selection system to now select the current page during
      scrolling (#1613, #1184).
  * Improved page load performance and memory consumption with new page
      preload mechanism (#2603).
  * Fixed a bug where scrolling would not work with zoom fit enabled until the
    zoom level changes (#2541).
  * Fixed some bugs that prevented documents from being displayed on ARM and
      32-bit devices (#2576).
  * Fixed vim-style `hjlk` keybindings being inconsistent with the arrow keys
      (#2712).
  * Added a shortcut for the default tool (#2872) and changed shortcuts for
      page deletion and layer navigation (#2766)
  * Fixed various issues related to zooming and scrolling (#2435, #2743,
      #2023, #1830, #2821)
  * Fixed zoom slider tick marks being set to the wrong values when DPI
      calibration setting is different from the default (#2923)
  * Fixed a freeze caused by scrolling between pages of different size (#2770,
      #3099).
* Document export
  * Added a "progressive mode" option to PDF file export dialog. This will
      render layers from bottom to top, exporting a new page every time a layer
      is rendered (#2589, #2609).
  * Simplified background rendering to improve compatibility of exported SVGs
      (#2598).
  * Made line spacing equal in export and on view when pango version >= 1.48.5 is
      available (#2182)
  * Updated the Cairo version on Windows to fix a bug that created corrupt PDF
      files on export (#2871)
  * Fixed a crash that occurs when closing the application before export
      finishes (#3159).
* Sidebar preview panel
  * Added new "Layerstack Preview" tab that shows all layers up to the current
      layer (#2795).
  * Changed sidebar colors to be dark when using a dark theme (#2726).
  * Changed layer previews to only show background in background layer (#2674)
  * Moved close button from the bottom to the top to improve usability
      (#2727).
  * Fixed button tooltips not reflecting the page/layer tabs (#2776).
  * Fixed a bug where the buttons would be enabled/disabled inconsistently
      (#2776).
* Audio playback
  * Added seeking functionality during playback (#1520)
  * Fixed crashes caused by race conditions in the audio system
  * Fixed bug where gaps in the audio stream could appear while recording
  * Added an error message popup which displays when a recording fails to load
      or play (#1573)
* Input System
  * Removed the old input system and touch workaround, both of which have been
      deprecated (#2308).
  * Added a `Mouse+Keyboard` device class for handling e.g. wireless USB
      mouse/keyboard receivers (#1769, #1785).
  * Added Preference settings for minimum pressure level and pressure
      multiplier (#2622).
  * Added an experimental stroke smoothing / input stabilization feature
      (#2512, #2856, #2863).
  * Added a touchpad pinch gesture for zooming (#2651).
  * Added a Preferences setting to ignore the first few pen input events when
      starting a new stroke (#1854).
  * Reimplemented zoom gestures for better compatibility (#1528)
  * Improved tool handling (#2339)
  * Fixed a bug where the touchscreen could not be used to pan and zoom when
      touch drawing is enabled (#2435).
  * Fixed a bug where two-finger zoom would be triggered even when zoom
      gestures are disabled (#2510).
  * Fixed touch drawing not working with the pen tool (#2123).
* LaTeX tool
  * Reworked LaTeX tool implementation (#1952).
  * Added a new tab in the Preferences window for LaTeX configuration.
  * Added a `global template file` setting for custom LaTeX template files
      to be used when rendering LaTeX formulas (#1188).
  * Added a button in the Preferences window for testing LaTeX setup.
  * Fixed a bug where closing the dialog before the initial render would crash
      the application (#2728, #2798).
  * Fixed a bug where line breaks would not be saved correctly (#2849).
  * Windows: Fixed a bug where long user names would break the LaTeX tool
      (#3046).
* Spline tool
  * Added cubic splines as a drawing tool (#1688, #1798, #1861).
  * Click to add anchor points (knots) and drag to create non-trivial
      tangents. Backspace key, arrow keys, s and Shift+s allow to delete/modifiy
      the last set knot/its tangent. Escape key and double click exit the spline
      drawing mode.
* Snapping
  * Added snapping for vertical space (#2011)
  * Added snapping for moving and resizing selections (#1972, #2011)
  * Added snapping for recognized shapes (optional setting; #2011)
  * Added a Preferences settings to preserve line width while resizing a
      selection (#2011)
  * Added a Preferences setting to change the snap grid size (#1920).
  * Fixed a bug in the grid snapping tolerance (#2779).
* Selections
  * Added ability to mirror selected elements when scaling in a negative
      direction (#2723).
  * Added `Edit > Arrange` menu items and the corresponding actions for
      rearranging selected elements (#2794).
  * Changed element selection to not automatically rearrange items (#1680).
      Instead, rearranging must be performed with the newly added menu entries.
  * Fixed some bugs where selections would not be copied correctly (#2277,
      #2090, #2733) and would cause strokes to become invalid/missing when
      saving (#2857, #2464).
  * Fixed a bug in the Select Object algorithm (#2478)
* Pen and eraser tools
  * Added Preferences settings to configure the radius, color, and border of
      the cursor highlight when `Highlight cursor position` is enabled (#1891,
      #1898).
  * Added a new "no cursor" cursor type and changed "Big pen" checkbox in
      Preferences into a combo box (#2111).
  * Renamed "fill transparency" to "fill opacity" to avoid confusion (#2590).
  * Added thick/thin settings to default tool preferences (#2611).
  * Added ability to change line styles of existing strokes (#2641).
  * Changed name of "Draw Circle" to "Draw Ellipse" (#2708).
  * Changed name of "Ruler" to "Draw Line" (#2959).
  * Improved circle drawing controls (#2707).
  * Improved the accuracy of the eraser tool (#1818).
  * Changed pen/highlighter cursor to be in the shape of a circle with the
      approximate stroke size (#1945, #1513).
  * Fixed a cursor update bug (#1954).
  * Fixed strange behavior of color switches when temporarily using the eraser
      (#2004, #1546, #1712).
* Text tool
  * Added support for text edit blinking to be enabled/disabled through
      standard GTK configuration settings (#2170).
  * Fixed several serious bugs and user experience issues with IME pre-edit
      strings (#2789, #2788, #2826, #2851).
  * Fixed a bug where the font button would not be updated when editing a text
      field (#2620).
  * Fixed a bug where text elements would not be displayed at the correct
      positions when an image is used as the page background (#2725).
  * Fixed a bug where text would be displayed with an incorrect size when DPI
      is set to a non-default value. A plugin for migrating documents with wrong
      font sizes has been added (#2724).
  * Fixed a bug where selected text would be highlighted incorrectly (#3131).
* Toolbars
  * Added a print button to the default toolbar (#1921).
  * Added a menu toggle item for showing/hiding the toolbar, bound to F9
      (#2112).
  * Added a vertical mode for the pagespinner tool (#2624).
  * Added color indicators to toolbars when customizing the toolbars (#2726).
  * Improved appearance of the floating toolbar (#2726).
  * Fixed a crash that occurs when the application is closed with the toolbar
      customization dialog open (#1189).
  * Fixed multiple bugs involving the toolbar customizer (#2860).
* Plugins
  * Extended plugin API with many new features and functions, including page
      and layer operations (#2406, #2950).
  * Added a Lua plugin for taking a screenshot and saving it to a file
      (#2086, #2787).
  * Added a Lua plugin for cycling though a color list (#1835, #2251).
  * Added Lua plugin support for MacOS (#2986)
  * Allow using the system Lua package path (#2968)
* Paper backgrounds
  * Added an isometric paper background type (#1994).
  * Changed background types to use lighter line colors when a dark background
      is set. The colors can be set in `pagetemplates.ini` (#2055, #2352).
  * Fixed the confusing behavior of the `Apply to current/all pages` buttons
      used to change the page backgrounds (#2730).
  * Fixed cloned background images not loading correctly (#3170).
* Packaging changes
  * AppImage: Fixed AppImages not running on more recent Linux distros
      (#2600).
  * Linux: Fixed an issue with dock icons not appearing correctly in some
      desktop environments (#2881, #1791).
  * Debian packages: added man pages (#2701)
  * The `lua-lgi` package has been added to the list of `Recommended`
      dependencies. It is useful for creating GUI in Lua plugins.
  * Streamlined and updated package metadata (#3094).
* Misc
  * Updated author information and About dialog appearance (#3209)
  * New action icons (#3154) and new application icon (#2557).
  * Changed the error dialog for missing PDF backgrounds to display the full
      path of the missing PDF (#3140).
  * Changed default key binding of middle mouse button from nothing to hand
      tool (#3121).
  * Changed the `Help > Help` menu item to point to the new website
      [www.xournalpp.github.io](www.xournalpp.github.io), which replaces the
      User Manual wiki.
  * Added a setting in the Preferences window for selecting the language
      (#2188). Simplified language translation file names (#3166, #3201).
  * Added a feature to allow the user to modify the locale directory via the
      TEXTDOMAINDIR environment variable (#2600, #2845).
  * Added support for more export options in command line and GUI (#2449)
  * Added a command line option to create a xopp file (#1919).
  * Added the `Journal > Rename Layer` menu entry to rename layers (#2321).
  * Added the `Journal > Append New PDF Pages` menu entry to append PDF pages
      that are not in the current annotation file (#2146)
  * Improved look of the Preferences window (#2592).
  * Improved Print Dialog verbosity and error handling (#3002)
  * Fixed a bug where the `Autoloading Journals` option would only autoload
      annotation files with `.pdf.xopp` or `.pdf.xoj` extensions. (#2911,
      #3217).
  * Fixed bugs in element cloning, which previously could have caused elements
      to become invalid (#2733, #2720, #2464).
  * Fixed a bug where the thumbnailer would not correctly render previews in
      file managers that sandbox their thumbnailers (#2738).
  * Fixed a bug where some error message dialogs would not display the message
      correctly (#3214).
  * Fixed keyboard shortcuts not working when the menubar is hidden (#2324)
  * Fixed the undo operation for moving objects across page borders (#3068)
  * Updated the translation files.
  * Non-visible refactoring and code cleanup (#1279, #2150, #1944, #2199,
      #2213, #2252, etc.)
  * MacOS: Fixed the startup crash on BigSur and removed the integration
      of Xournal++ into the Mac Menu Bar (#2836, #2976)
  * Windows: Fixed a crash that occurs when closing the application (#2218).

## 1.0.20

More bugfixes.

* Fixed a regression with pdf files that could not be overwritten (#2355)
* Fixed page layout update after inserting or deleting a page, changing the page
  layout or zooming (#1777, #2346, #2411)
* Fixed incorrect rendering of pages after changing the page format (#2457)
* Fixed blocked scrolling after saving a file (#2062)
* Fixed presentation mode after startup

## 1.0.19

More bugfixes and improvements due to help from the various community
contributors!

* Changed select object algorithm to be more intuitive (#1881).
* Added ability for taps with Select Rectangle and Select Region to act like
  Select Object (#1980)
* Improved document loading speed (#2002)
* Added a `--version` command to print the Xournal++ version
* Added a `libgtk` version display to the About dialog
* Added a 16kHz sample rate to audio settings and fixed the 91kHz sample rate
  (#2092)
* Added file version check for future compatibility (#1991)
* Changed wording of new page template dialog to be less confusing (#1524)
* Fixed behavior of "Attach file to the journal" option when choosing "Annotate
  PDF" (#1725, #2106). This now allows the background PDF and the annotation files to
  be renamed and moved as long as they 1) share the same file prefix; and 2)
  share the same relative path.
* Fixed an issue where clicking the X on the replace file dialog would overwrite
  the file (#1983)
* (libcairo >= 1.16 only): Fixed PDF export crashing when the table of contents
  is empty (#2236).
* Fixed a bug where the PDF background would not update when loading a new
  document (#1964)
* Fixed plugin window causing a crash on Ubuntu 16.04
* Fixed a bug where the icon would not appear correctly on some desktop
  environments (#1892)
* Fixed inconsistent ordering of button keybindings (#1961)
* Fixed the Enter key not confirming PDF export settings (#1977)
* Fixed exported PDF title (#2039)
* Fixed a bug where different page backgrounds can cause PDFs to be exported
  with the wrong backgrounds (#2119)
* Fixed a bug where the page number count would not be updated after deleting a
  page (#2134)
* Fixed selection object tool not working correctly (#2081) / crashing (#2133)
  when there are multiple layers

## 1.0.18

* Fixed a crash occurring when recent file entries are invalid (#1730, thanks to
  @iczero)
* Fixed translations not being built correctly, causing packaging issues (#1596)
* Fixed background PDF outlines not being saved in exported PDF (only available
  when compiled with Cairo 1.16 or newer)
* Fixed a deadlock occurring when a second PDF with an outline is opened (#1582).
* Fixed the settings file being written to when it is parsed (#1074, thanks to
  @Guldoman)
* Fixed dark mode icons not loading properly (#1767, thanks to @badshah400)
* Added missing dark mode icons (#1765, thanks to @badshah400)
* Fixed crash in `Export As ...` on some page range options (#1790)
* Fixed crash caused by custom colors in toolbar being "too close" (#1659)
* Windows: Fixed the LaTeX tool always failing to find kpsewhich (#1738). Note
  that to make this work properly, a console window will now flash briefly
  before Xournal++ starts.

## 1.0.17

* Fixed arrow tip scaling: now scales with thickness instead of length (#967,
  thanks to @redweasel)
* Changed coordinate draw direction (thanks to @redweasel)
* Fixed audio playback failures not showing error messages to the user (#1573)
* Fixed text tool bold shortcut not working when capslock is enabled (#1583,
  thanks to @matepak)
* Fixed sidebar preview context menu "Move Page Up" and "Move Page Down" buttons
  not being disabled on the first and last page, respectively (#1637)
* Fixed Enter keypress on the "Goto Page" (Ctrl-G) dialog not changing the page
  (#975, thanks to @MrMallIronmaker)
* Fixed missing Xournal++ icon errors on most of the dialog windows (#1667)
* (Windows) Fixed missing libssl/libcrypto errors in the official installation
  (#1660).

## 1.0.16

* Fixed currently editing textboxes not exporting to PDF.
* Fixed line tool breaking when snap-to-grid is disabled.

## 1.0.15

**Attention**: Please see the 1.0.14 patch notes before installing this version.

* Fixed an issue where copying and pasting strokes would crash the program.

## 1.0.14

**Attention:** users who installed with `make install` will need to follow
special instructions to update. See the "Breaking change" below.

We now officially support packaging Xournal++ using CMake. This allows users to
generate DEB and tar packages. See `readme/linux.md` for more details.

* **Breaking change**: the desktop and icon files were renamed from `xournalpp`
  to `com.github.xournalpp.xournalpp` to be more in line with the AppStream
  specification. This change should only affect users that install with `make
  install`; these users must run `make uninstall` with a cloned version of
  _Xournal++ 1.0.12_ first. We recommend migrating to another installation
  format, such as Flatpak, AppImage, or tarball. Refer to [this
  issue](https://github.com/xournalpp/xournalpp/issues/1442#issuecomment-524566511)
  for more details on how to uninstall if `make uninstall` is unavailable. Refer
  to `readme/LinuxBuild.md` for build instructions.
* Text field
  * (New input system) double/triple text selection in text fields
  * Fixed issue with cursor not showing on mouse movement after typing into
      text field
  * Fixed text not rendering correctly when used with highlighter and
      non-white backgrounds
* Latex tool
  * Now warns users if latex dependencies are missing
  * Newly created objects are now placed in the center of the screen or page
* Image tool
  * Images are now selected by default on insertion
  * Fixed memory leak
  * Fixed an issue where pasted images were zoomed in and ignoring DPI settings
* Quality-of-life changes
  * Improved copy-paste behavior
  * Improved audio recording quality and stability
  * Enable Enter/Shift+Enter to advance search bar
  * Enabled left and right arrow keys to change pages in presentation mode
  * Xournal++ icon is now rendered in thumbnails of Xournal++ files
  * Renamed "Thin" thickness to "Fine"; Added "Very Fine" and "Very Thick"
      thicknesses
  * Added a right-click context menu to the page preview sidebar
* (Experimental) Floating toolbox
  * Can be enabled in preferences by mapping mouse/stylus buttons to Floating Toolbox
  * To use it, create a new custom toolbar in `View > Toolbars > Manage`.
      Switch to the new toolbar, then choose `View > Toolbars > Customize`. Drag
      the desired tools into the floating toolbox (currently, tools may only
      be placed on exactly one of toolbar or the floating toolbox, but not both)
  * This feature is still a work-in-progress and may contain bugs
* Input
  * Improved input detection
  * Added option to (forcefully) assign input classes to devices
  * Fixed Select Object sometimes failing to select overlapping objects
  * (New input system) Fixed pressure sensitivity only changing after program restart
* Preferences window
  * Redesigned layout of the preferences windows
  * Renamed and enhanced tap select/quick select options
* Major bug fixes
  * Fixed some performance issues causing pages to flash
  * Fixed an issue where discarding changes to current file and then selecting
      "Cancel" in the file open dialog caused subsequent saves to fail
  * Fixed an issue where pressing "Cancel" in the export dialog could cause
      the application to crash
  * Fixed a bug introduced in 1.0.12 where "Open File" could crash the
      application on some systems
* Refactoring and other non-user visible changes
* Other misc features and bugfixes
  * Added appdata file
  * Added ability to customize UI styles using CSS
  * Added option to disable scrollbar fade
  * Allow `*.pdf.xopp` filenames. Any file whose name follows the format
      `$filename.pdf.xopp` will be exported as `$filename.pdf`.
  * Added ability for installation to be relocatable
  * Updated translations
  * Updated dependency information for DEB packages
  * Improved file size by reducing stroke coordinate precision
  * Fixed an issue where last eraser thickness settings were not being remembered
  * Fixed pen strokes not appearing after searching
  * Fixed user-defined toolbar shrinking in size after customizing
  * Fixed scrollbar issues caused by window resizes
  * (Windows) Fixed the User Guide webpage not opening (the `Help > Help` menu
      option)
