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
| `button` | `label`, `run` (needed); `icon`, `description`, `style`: `primary`, `danger`; `enabled`; `needsValid`, see below |
| `row` | blocks side by side, at most 8, no list; `gap`, `padding`, `align`, `background` |
| `column` | blocks below each other; `gap`, `padding`, `align`, `grow`, `background` |
| `space` | free room. One above and one below bring a block to the middle |
| `list` | `id` (needed), `label`, `rows`, `run`, `toggle`, `empty`: as the rows of `setRows` |
| `text`, `number`, `switch`, `choice`, `color`, `font`, `file` | a field, see "Fields" |
| `drawing` | `id`, `label`, `draw` (needed); `height` or `aspect`: an area which the plugin draws, see "Drawings" |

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

## Fields

A block of the kind `text`, `number`, `switch`, `choice`, `color`, `font` or `file` is a field: the user types or chooses
in it. It has the options of the same field of a dialog (see [forms.md](forms.md)). `id` and `label` are needed.

```lua
local xoj = require("xoj")
local panel = xoj.panels.add{ id = "words", label = "Word count", icon = "view-list-symbolic" }
local answer, bold = "Type a text and press Enter", false

local function show()
  panel:setContent{
    { kind = "text", id = "text", label = "Text", lines = 3, run = function(text)
        local words = select(2, text:gsub("%S+", ""))
        answer = words .. " words"
        show()
      end },
    { kind = "switch", id = "bold", label = "Bold answer", change = function(on) bold = on show() end },
    { kind = "label", id = "answer", bold = bold, text = answer },
  }
end

show()
```

**The value belongs to the user.** Setting the content again changes the words of a field, not what is in it: the text
which is being typed, the cursor and the keyboard stay. `default` counts when the field appears for the first time. Only
`panel:setValue(id, value)` puts another value into it; it calls nothing. `panel:value(id)` reads a field, also while
the sidebar shows another tab.

| Option | |
|---|---|
| `change` | `function(value, values)`, after the user changed the field. For a text, a moment after the last key, and before each `run` |
| `run` | `function(value, values)`, on Enter in a `text` or `number`: an action of the user |
| `lines` | `2` to `10`: a text of several lines. Enter calls `run` and Shift+Enter makes a new line; without `run`, Enter makes a new line |
| `check` | `function(value, values)`: the text it returns refuses the value and is shown below the field |
| `enabled` | `false` greys the field |

`values` holds the values of all fields, by their ids. `change` has 200 ms: keep longer work for `run`. It may edit the
document, but each call is a step of undo of its own, so a plugin should rather do that in `run`. A change while the
program is busy, as during a save, is told afterwards. An error in `change` is shown once; after three errors in a row
it is not called any more for this field, until the content is set again and the user changes the field again.

A button with `needsValid = true` first calls each `change` which waits, then asks all fields, and does not run while one
of them is refused. A field with `enabled = false` is not asked, but its value is in `values` all the same. The `run` of
a button gets `values` too.

A text holds at most 65000 letters, and a text of one line at most 65534 bytes, which is about 21000 letters of Thai or
Chinese. Of what is typed or pasted, as much as fits is taken; a script which gives more gets an error. Lines end with
`\n` in what is read: `\r` and other control characters are turned into line ends or spaces, so a value which was read
can always be set again.

A `check` only looks at the values: `panel:setContent`, `panel:setRows`, `panel:setValue`, `xoj.settings.set` and
`xoj.settings.remove` are errors in it. A `check` which itself fails with an error accepts the value.

While the user is in the middle of something which moving a field would end, such as a window for a color or a file or a
character which is composed, content which moves that field is shown once it is done.

`panel:focus(id)` gives the keyboard to a field or another block, only after an action of the user. While a field has the
keyboard, letters are typed into it and choose no tool.

**A setting of the plugin** is shown by its name in place of a block: `"stampWidth"` is the setting `stampWidth` of
`xoj.settings.add`. It is stored as soon as the user changes it, and follows a change made in the Preferences. It must
be one which the Preferences show. A value which its `check` refuses is shown but not stored, and is stored as soon as
another change makes it valid. If the setting is changed elsewhere, the field takes the new value and drops the refused
one; while the user is typing in the field, what they type stays until they leave. `panel:setValue` on a setting does
not ask its `check`.

## Drawings

The block `drawing` is an area which the plugin draws itself, with the items of a preview (see [drawing.md](drawing.md)),
in pixels of the panel from its upper left corner.

```lua
local xoj = require("xoj")
local panel = xoj.panels.add{ id = "bars", label = "Pages", icon = "view-list-symbolic" }
local values = { 3, 7, 4, 9, 6 }

local function draw(a)
  local items = {}
  local width = a.width / #values
  for i, value in ipairs(values) do
    local height = (a.height - 16) * value / 10
    items[#items + 1] = { kind = "shape", shape = "rectangle", x = (i - 1) * width + 2, y = a.height - 16 - height,
                          width = width - 4, height = height, fill = "blue" }
    items[#items + 1] = { kind = "text", x = (i - 0.5) * width, y = a.height, anchor = "bottom",
                          text = tostring(value), font = a.font, color = "dimmed" }
  end
  return items, "Bars: " .. table.concat(values, ", ")
end

panel:setContent{ { kind = "drawing", id = "chart", label = "Pages per day", aspect = 1.6, draw = draw } }
```

**Size.** As wide as the panel. `height` (20 to 2000) or `aspect` (width divided by height, 0.1 to 10) says how high;
without either it takes the room which is left.

**`draw(a)`** returns the items and, as a second value, words which say what is to be seen: a screen reader says them
after `label`. `a` has `width`, `height`, `font` (`{name, size}`, that of the panel), `dark`, `highContrast` and
`reducedMotion`. A `text` without a font, and `xoj.textSize` without one, use that font.

**When it is called.** Before the area is shown, after `panel:redraw(id)` or `setContent`, and when its size, the theme,
the accent color or the text size change. Never for an area which is not in sight, and at most once per frame. So keep
the values in your script, change them, and call `panel:redraw("chart")`.

**Colors** may be `0xRRGGBB` or a name: `"text"`, `"dimmed"`, `"line"`, `"panel"`, and the hues of the labels. The names
follow the theme.

**What `draw` may do.** It only reads and draws: everything which changes the panel, the document or the app, or asks the
user, is an error. It has 50 ms. One area has at most 4000 items, 160 of them with a gradient, and 20,000 points and
steps. A drawing which takes more than 2 seconds to paint is given up. The drawings of one plugin share 64 MiB of memory.
An error, and a drawing which is given up, are shown in the area; `draw` is called again after the next `redraw` or
`setContent`.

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

