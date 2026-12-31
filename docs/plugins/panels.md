# Panels: tabs of a plugin in the sidebar

A plugin adds a tab to the sidebar with `xoj.panels.add`. What it shows is either a list, given with `panel:setRows`, or
blocks of several kinds, given with `panel:setContent` (see "Blocks" below). The names of all functions are in `plugins/luapi_application.def.lua`. A plugin needs `api=2` in the section
`[plugin]` of its `plugin.ini`, and no permission.

## The whole list, each time

There is no function which changes one row. Write one function which makes the list, and call it after everything which
may change it. The program compares the ids of the rows and changes only what differs: what is on the screen stays
where it is, and so do the marked row and the keyboard.

- Call it once when the plugin is loaded: it may be switched on while a document is open.
- `pagesEdited` tells which pages changed. Read only those, and keep the rows of the others.
- `pageListChanged` is the time to write the numbers of the pages again.
- An event has 200 ms, so a list of 10,000 rows, which is the most a list shows, should not be made from the whole
  document each time.

## A row

| Field | Value | If left out |
|---|---|---|
| `id` | text or whole number, such as `element.id`, once in a list. `17` and `"17"` are the same | an error |
| `label` | text | an error |
| `description` | a second, smaller line | none |
| `suffix` | a short text at the end, such as the number of a page | none |
| `icon` | the name of an icon, or a `.svg` or `.png` file in the folder of the plugin | none |
| `checked` | `true` or `false`: the row has a box. `toggle` is needed then | no box |
| `target` | a page, a layer or an element: a click goes there | none |
| `data` | anything, for the script itself | none |

Texts are shown as they are: there is no markup. Line breaks become spaces, and what is longer than 1000 letters is cut.

## What the user does

| | |
|---|---|
| click on a row, or Enter | goes to `target`, then calls `run(row)`. If the target is gone, the user is told and `run` is not called |
| click on the box, or Space | calls `toggle(row, on)`. On a row without a box, Space is a click on the row |
| arrow keys | mark another row, `panel.selected`. Nothing is called |
| Tab | leaves the rows and goes on to the buttons below them |
| Escape | the keyboard goes back to the page |

`run`, `toggle` and `empty` of `xoj.panels.add` are about the list of `panel:setRows`; a list in `panel:setContent`
has its own.

`run`, `toggle` and `panel.selected` give the table which the script made for the row. The box does not turn by itself:
it shows the `checked` of the row, so set the rows again after the change. An edit which is refused, and an undo, need
nothing special then. `panel:select` marks a row, given its id or its table: `panel:select(panel.selected)` works.

`run` and `toggle` are actions of the user, as a command is: they may edit the document and open a dialog.

`buttons` are commands of the plugin. The button goes when its command is removed, and does not come back when the
command is added again.

## Blocks

`panel:setContent{ ... }` gives everything the panel shows, from top to bottom. It takes the place of a list made
with `setRows`, which is short for a content of one list. As with rows, give the whole content each time: blocks with
the same `id` and `kind` as before keep their widget, so that the marked row, the keyboard and the place of scrolling
stay. Without an `id`, kind and place count. Give an `id` to every button which comes and goes.

This is a flashcard:

```lua
local xoj = require("xoj")
local panel = xoj.panels.add{ id = "cards", label = "Flashcards", icon = "view-paged-symbolic" }
local cards = { { "Photosynthesis", "Plants make sugar from light" }, { "Capital of Peru", "Lima" } }
local at, open = 1, false

local function show()
  local card = cards[at]
  if not card then
    panel:setContent{ { kind = "label", size = "xl", bold = true, text = "Done for today" } }
    return
  end
  local content = {
    { kind = "label", style = "dimmed", text = "Card " .. at .. " of " .. #cards },
    { kind = "label", id = "front", size = "2xl", bold = true, text = card[1] },
  }
  if open then
    content[#content + 1] = { kind = "label", id = "back", size = "lg", text = card[2] }
    content[#content + 1] = { kind = "row",
      { kind = "button", id = "again", label = "Again", run = function() open = false show() end },
      { kind = "button", id = "good", label = "Good", run = function() at, open = at + 1, false show() end } }
  else
    content[#content + 1] = { kind = "button", id = "show", label = "Show answer", style = "primary",
                              run = function() open = true show() end }
  end
  panel:setContent(content)
end

show()
```

### Kinds

| `kind` | Options |
|---|---|
| `label` | `text` (needed); `size`, `bold`, `style`: `heading`, `dimmed`, `success`, `warning`, `error`; `font`, `color`, `background`, `padding` |
| `button` | `label`, `run` (needed); `icon`, `description`, `style`: `primary`, `danger`; `enabled` |
| `row` | blocks side by side, at most 8, no list; `gap`, `padding`, `align`, `background` |
| `column` | blocks below each other; `gap`, `padding`, `align`, `grow`, `background` |
| `space` | free room. One above and one below bring a block to the middle |
| `list` | `id` (needed), `label`, `rows`, `run`, `toggle`, `empty`: as the rows of `setRows` |
| `messages` | `id` (needed), `label`, `items`, `empty`: the view of a chat, see "Messages" below. Not in a row |

An option or a name which does not exist is an error which names the place, such as
`block 3, 2 ("send"): a button has no option "txt"`, and nothing changes.

**Sizes** of a label are `xs`, `sm`, `md` (usual), `lg`, `xl`, `2xl` and `3xl`, in percent of the font of the system.
A long text of `xl` and more takes the next smaller size, also if a word does not fit. Size is only size: add
`bold = true` for bold.

### Font and color

**Fonts** of a label: `sans` (the font of the system, if nothing is said), `serif`, `mono` for formulas and columns of
numbers, and `hand`, the font of the text tool. A font does not have every script: Thai in `hand` and in `mono` (as
Arabic and Japanese in `hand`) is shown in the usual font, so it can be read, but looks as everywhere and does
not stand in columns of equal width.

**Colors** are `gray`, `red`, `orange`, `yellow`, `green`, `teal`, `blue`, `purple`, `pink` and `accent`, the color of
the system. `color` is for the text of a label, `background` for a label, a row or a column. The app picks the shade,
so that it can be read in light, dark and high contrast. In light a yellow or orange text has to be brown, so hues are
for backgrounds first.

A `background` brings room of `md` (a label: two thirds of it above and below) and round corners; `padding = "sm"` makes
a tag out of a label. A label can also have a background of your own, `"#rrggbb"`: the app takes black or white for the
text.

Use `style` if the text says how something went: error, warning, success. Use `color` and `background` for things which
are only different: subjects, tags, pens. If both would do, take `style`. Two options which both set the color of the
text are an error: `color` with a `style` other than `heading`, and a background of your own with either. Say the
meaning in words too: not everyone can tell the colors apart.

```lua
local xoj = require("xoj")
local panel = xoj.panels.add{ id = "week", label = "This week", icon = "view-list-symbolic" }
panel:setContent{
  { kind = "column", background = "green", gap = "xs",
    { kind = "label", bold = true, text = "Biology" },
    { kind = "label", text = "Chapters 3 to 5" },
    { kind = "label", style = "error", text = "Exam on Friday" } },
  { kind = "row", align = "start",
    { kind = "label", background = "orange", padding = "sm", size = "sm", text = "To repeat" },
    { kind = "label", background = "#1a5fb4", padding = "sm", size = "sm", text = "Blue pen" } },
}
```

### Distances and width

**Distances** are chosen by name: `none`, `xs`, `sm`, `md`, `lg`, `xl`, `2xl`. `gap` is the room between blocks (usual:
`md`, in a row `sm`), `padding` the room around them. `align` is `start`, `center`, `end` or `fill` (usual); start and
end turn with the reading direction. Headings and buttons stand a little further from what is above them by
themselves.

A row never makes the sidebar wider: what does not fit goes into the next line, and buttons alone stand in even lines.
With `grow = true` a column takes the room which is left and scrolls by itself. The `run` of a button is an action of the
user, as a command is. A row of buttons alone takes the whole width, also in a column with `align`; the `align` of the row places the buttons.

With more than one list in a panel, `panel.selected` and `panel:select` are errors: which list is meant must not change
when one is added above it.

A button without an `id` whose label changes counts as a new one: give an `id` to a button which is to stay. Without it
a label which changes all the time, such as "Stop (12 s)", gives a button which can never be pressed.
A button takes no click in the first moment after it appeared, so that a double click does not press what appears under
the pointer. A held key runs one button or one row only, whatever comes under the keyboard while it is down.

### Messages

The block `messages` shows a chat. The script gives all messages each time, from the first to the last, and the panel
changes what differs. It takes the room which is left and scrolls: who is at the end stays at the end while new text
arrives, who has scrolled up stays there.

```lua
local xoj = require("xoj")
local panel = xoj.panels.add{ id = "chat", label = "Chat", icon = "chat-message-new-symbolic" }
local items = {
  { id = 1, from = "user", text = "Why are leaves green?" },
  { id = 2, name = "Assistant", markdown = true, busy = true, text = "Chlorophyll takes in **red** and" },
}

panel:setContent{
  { kind = "messages", id = "log", label = "Chat", items = items, empty = "Ask something about your notes" },
}
```

| Field of a message | Value | If left out |
|---|---|---|
| `id` | text or whole number, once in the list. The same id is the same message | an error |
| `text` | text | an error |
| `from` | `"user"`: the user's own words, shown in a bubble | written by another |
| `name` | who wrote it. A screen reader reads it; it is not shown | none |
| `busy` | `true`: more comes. A small sign "Working…" is shown below | `false` |
| `error` | `true`: shown in red | `false` |
| `markdown` | `true`: bold, italic, code, code blocks, lists and headings are shown formatted | as written |

While an answer arrives, set the content again with the longer `text` and `busy = true`: only this message is laid out
anew, and what the user has marked in another one stays marked. A screen reader says a new message of others once, when
it is no longer `busy`.

In Markdown there are no links: the address is shown behind the words. Pictures are not loaded, and nothing in the text
is run. The lines of a table are shown in a box as they are written, and what else is not of the part above is shown as
it is. A right click or the menu key on a
message copies it (what is marked, else the text as given).

The newest 500 messages are shown, a message has 50,000 letters at most and all of them together a million: what is
older is left out, with a line which says so.

## Headings

This is the plugin `Headings`. It needs no `run`, as `target` does everything.

```lua
local xoj = require("xoj")
local HEADING_SIZE = 18
local found = {}  -- the rows of each page, by the id of the page

local panel = xoj.panels.add{
  id = "headings", label = "Headings", icon = "view-list-symbolic",
  empty = "Texts in size 18 or larger are listed here",
}

local function read(page)
  local rows = {}
  for _, e in ipairs(page:elements{ kind = "text" }) do
    if e.font.size >= HEADING_SIZE then
      rows[#rows + 1] = { id = e.id, label = e.text, target = e, data = e.y }
    end
  end
  table.sort(rows, function(a, b) return a.data < b.data end)
  found[page.id] = rows
end

local function show()
  local all = {}
  for _, page in ipairs(xoj.document.pages()) do
    for _, row in ipairs(found[page.id] or {}) do
      row.suffix = page.number
      all[#all + 1] = row
    end
  end
  panel:setRows(all)
end

xoj.events.on("documentReplaced", function() found = {} end)
xoj.events.on("pageListChanged", show)
xoj.events.on("pagesEdited", function(change)
  for _, p in ipairs(change.pages) do read(xoj.document.page(p.page)) end
  show()
end)

-- Switched on while a document is open
for _, page in ipairs(xoj.document.pages()) do read(page) end
show()
```

## Tasks

What is a task is kept in `data` of the element, and so in the file. The buttons below the list are commands.

```lua
local xoj = require("xoj")

local add = xoj.commands.add{
  id = "add", label = "Make tasks of the selected texts", icon = "list-add-symbolic",
  run = function()
    xoj.document.edit("Add tasks", function()
      for _, e in ipairs(xoj.document.selection()) do
        if e.kind == "text" and not e.data then e.data = { done = false } end
      end
    end)
  end,
}

local clear = xoj.commands.add{
  id = "clear", label = "Remove finished tasks from the list", icon = "edit-clear-all-symbolic",
  run = function()
    xoj.document.edit("Remove finished tasks", function()
      for _, e in ipairs(xoj.document.elements{ hasData = true }) do
        if e.data.done then e.data = nil end
      end
    end)
  end,
}

local panel = xoj.panels.add{
  id = "tasks", label = "Tasks", icon = "object-select-symbolic",
  empty = "Select a text and press + to make a task of it",
  buttons = { add, clear },
  toggle = function(row, done)
    xoj.document.edit(done and "Finish task" or "Reopen task", function() row.target.data = { done = done } end)
  end,
}

local function show()
  local rows = {}
  for _, e in ipairs(xoj.document.elements{ hasData = true }) do
    rows[#rows + 1] = { id = e.id, label = e.text, description = "Page " .. e.page.number, checked = e.data.done,
                        target = e }
  end
  panel:setRows(rows)
end

xoj.events.on("pagesEdited", show)
xoj.events.on("pageListChanged", show)
show()
```

