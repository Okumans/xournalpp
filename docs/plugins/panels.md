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

Each panel has a command "Show …", for the palette and for an `accelerator`. It takes the keyboard into the panel.
`panel:show()` does the same if the panel was not on screen; one which is already there leaves the keyboard where it
is.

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
| `button` | `label`, `run` (needed); `icon`, `description`, `style`: `primary`, `danger`; `enabled`, `key`; `needsValid`, see below |
| `row` | blocks side by side, at most 8, no list; `gap`, `padding`, `align`, `background` |
| `column` | blocks below each other; `gap`, `padding`, `align`, `grow`, `background` |
| `space` | free room. One above and one below bring a block to the middle |
| `picture` | `image` from `xoj.image`, `label` (both needed; the label is what a screen reader says) |
| `progress` | `label` (needed), `value` from 0 to 1; without it the bar moves: working. It stands still if animations are switched off or the window is out of sight |
| `list` | `id` (needed), `label`, `rows`, `run`, `toggle`, `empty`: as the rows of `setRows` |
| `messages` | `id` (needed), `label`, `items`, `empty`: the view of a chat, see "Messages" below. Not in a row |
| `text`, `number`, `switch`, `choice`, `color`, `font`, `file` | a field, see "Fields" |
| `drawing` | `id`, `label`, `draw` (needed); `height` or `aspect`, `cursor`, `press`, `move`, `release`, `cancel`, `hover`, `zoom`, `key`, `keyUp`, `tick`: an area which the plugin draws, see "Drawings" |

An option or a name which does not exist is an error which names the place, such as
`block 3, 2 ("send"): a button has no option "txt"`, and nothing changes.

**Sizes** of a label are `xs`, `sm`, `md` (usual), `lg`, `xl`, `2xl` and `3xl`, in percent of the font of the system.
A long text of `xl` and more takes the next smaller size, also if a word does not fit. Size is only size: add
`bold = true` for bold.

### Pictures, progress and keys

A **picture** is never larger than it is, never wider than the panel and at most 400 pixels high. The pictures of one
panel have at most 50 megapixels together: what is beyond that shows its label instead. The same picture, that is the
same value of `xoj.image`, counts once. A plugin reads the pictures of its own folder without a permission.

`xoj.image` reads the file and returns at once; the picture is unpacked beside the window, which takes half a second
and more for a large photo. Its room in the panel is there from the start, and the picture appears in it when it is
ready. A picture is read when `xoj.image` is called: if the file changes, call it again. Keep the value, do not read
the file for every `setContent`.

| An error of `xoj.image` at once | Shows only when the picture is unpacked |
|---|---|
| no such file, or it may not be read | damaged pixel data |
| more than 16 MiB or 16 megapixels, or a side of more than 32767 pixels | |
| not a PNG or JPEG file | |
| a PNG which ends too soon or lacks a part; a JPEG which ends before its pixels begin | |
| the plugin would hold more than 100 megapixels | |

Only a PNG is checked to its end. A JPEG which is cut off within its pixels is shown as far as it goes, as other
programs show it.

To be told when the picture is unpacked, give a function as `onReady`, as in
`xoj.image(file, { onReady = function(ok, message) ... end })`. It is called once, from the main loop and never from inside `xoj.image`: with `true`, or with `false` and what is
wrong. It is not called if `xoj.image` itself failed, or after the plugin was switched off or loaded again.

The pictures which a plugin holds have at most 100 megapixels together: a picture counts as long as the script or a
panel still has it. Keep only those which are needed.

A picture which turns out to be damaged shows a small sign and its label in the panel. In a preview of a tool and in
`layer:insert` it is an error ("the picture cannot be read"), and nothing goes onto the page: both wait for the picture,
so one which was read just before holds the window there until it is unpacked.

The **`key`** of a button is a letter, a digit or `"space"`, once in a panel. It presses the button while the keyboard
is in the panel and not in a field of text or an open list of choices, before the app chooses a tool or a color with it.
With Ctrl or Alt it is not the key of the button, and with Shift only if what is typed is a digit, as on a French
keyboard. A held key presses one button only. A button which is not enabled keeps its key, a button with `needsValid`
asks the fields first as with a click, and Space stays with what presses itself with it, such as another button or a row
of a list. The tooltip of the button names the key. The key is found by its place on a keyboard without Latin letters. A
sign or a letter of a Latin keyboard is found by its place only if that is a digit of the number row: the French `&` may
be 1, and `,` is never `m`.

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
changes what differs. It takes the room which is left and scrolls.

The view goes to the end, and stays there while new text arrives, in these cases only:

- when the content is first shown;
- when none of the messages shown before is left, as with another conversation or "New chat";
- when everything fits into the panel;
- when a new last message with `from = "user"` appears.

Else it stays where the user reads. A user who scrolls to the end is at the end again. With the keyboard on the chat,
the arrow keys, Page Up, Page Down, Home and End scroll.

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
| `from` | `"user"`: the user's own words, shown in a bubble. `"assistant"`: the same as leaving it out | written by another |
| `name` | who wrote it. A screen reader reads it; it is not shown | "You" for the user's own, else none |
| `busy` | `true`: more comes. A small sign "Working…" is shown below | `false` |
| `error` | `true`: shown in red, and a screen reader says "Error" | `false` |
| `markdown` | `true`: bold, italic, code, code blocks, lists and headings are shown formatted | as written |

While an answer arrives, set the content again with the longer `text` and `busy = true`: only this message is laid out
anew, and what the user has marked in another one stays marked. A screen reader says a new message of others once, when
it is no longer `busy`.

In Markdown there are no links: the address is shown behind the words. Pictures are not loaded, and nothing in the text
is run. The lines of a table are shown in a box as they are written, and what else is not of the part above is shown as
it is. A line which begins with three backticks or tildes opens a code block if at most one word follows, such as the
language.

A code block and a table have a button which copies them. A right click or the menu key on a message copies what is
marked in it, else the whole text as given. Text is marked within one paragraph or box at a time.

The newest 500 messages are shown, a message shows 50,000 letters at most and all of them together a million: what is
older is left out, with a line which says so.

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
program is busy, as during a save, is told afterwards. An export does not make it busy: the user and the plugins go on,
and the file is as the document was before. An error in `change` is shown once; after three errors in a row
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

## Flashcards

This is the plugin `Flashcards`. A text of the document such as `Capital of Peru :: Lima` is a card. How often it was
known is kept in `data` of the text, and so in the file; each rating is a step of undo. This rating is only an example,
not a plan for learning. With the keyboard in the panel, Space shows the
answer and then, the keyboard being on "Good", rates it so; 1, 2 and 3 rate too.

```lua
local xoj = require("xoj")
local panel = xoj.panels.add{ id = "cards", label = "Flashcards", icon = "view-paged-symbolic" }
local cards, at, open = {}, 1, false
local show

-- How often the card of this text was known. It comes from the file, which may hold anything
local function knownOf(text)
  local ok, data = pcall(function() return text.data end)
  local known = ok and type(data) == "table" and tonumber(data.known) or 0
  if not (known >= 0 and known < 1000000) then return 0 end
  return math.floor(known)
end

-- A text such as "Capital of Peru :: Lima" is a card. How often it was known is kept with the text, in the file
local function collect()
  cards, at, open = {}, 1, false
  for _, e in ipairs(xoj.document.elements{ kind = "text" }) do
    local front, back = e.text:match("^%s*(.-)%s*::%s*(.-)%s*$")
    if front and front ~= "" and back ~= "" then
      cards[#cards + 1] = { front = front, back = back, target = e, known = knownOf(e),
                            place = #cards }
    end
  end
  -- Those which were known less often first, else in the order of the document
  table.sort(cards, function(a, b)
    if a.known ~= b.known then return a.known < b.known end
    return a.place < b.place
  end)
  show()
end

-- `gain` is added to what the text has now, which an undo may have changed. Nothing: the card was not known
local function rate(gain)
  local card = cards[at]
  -- A text which was deleted meanwhile has nothing to keep the number with
  if card.target:exists() then
    local ok, message = pcall(xoj.document.edit, "Rate card", function()
      card.target.data = { known = gain and knownOf(card.target) + gain or 0 }
    end)
    if not ok then xoj.toast("The rating could not be kept: " .. tostring(message)) end
  end
  at, open = at + 1, false
  show()
end

function show()
  local card = cards[at]
  if not card then
    panel:setContent{
      { kind = "label", size = "xl", bold = true, text = #cards > 0 and "Done for today" or "No cards yet" },
      { kind = "label", style = "dimmed", text = "Write a text such as\nCapital of Peru :: Lima" },
      { kind = "button", id = "again", label = "Start again", style = "primary", run = collect },
    }
    return
  end
  local content = {
    { kind = "progress", id = "progress", label = "Card " .. at .. " of " .. #cards, value = (at - 1) / #cards },
    { kind = "label", id = "front", size = open and "md" or "xl", bold = not open, style = open and "dimmed" or nil,
      text = card.front },
  }
  if open then
    content[3] = { kind = "label", id = "back", size = "xl", bold = true, text = card.back }
    content[4] = { kind = "row",
      { kind = "button", id = "bad", label = "Again", key = "1", run = function() rate() end },
      { kind = "button", id = "good", label = "Good", key = "2", run = function() rate(1) end },
      { kind = "button", id = "easy", label = "Easy", key = "3", run = function() rate(3) end } }
  else
    content[3] = { kind = "button", id = "open", label = "Show answer", style = "primary", key = "space",
                   run = function() open = true show() panel:focus("good") end }
  end
  panel:setContent(content)
end

xoj.events.on("documentReplaced", collect)
collect()
```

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

**Size and cursor.** As wide as the panel. `height` (20 to 2000) or `aspect` (width divided by height, 0.1 to 10) says
how high; without either it takes the room which is left. `cursor` is `"arrow"` (without it), `"crosshair"`,
`"pointer"`, `"text"`, `"move"` or `"none"`.

**`draw(a)`** returns the items and, as a second value, words which say what is to be seen: a screen reader says them
after `label`. `a` has `width`, `height`, `font` (`{name, size}`, that of the panel), `dark`, `highContrast` and
`reducedMotion`. A `text` without a font, and `xoj.textSize` without one, use that font.

**Pointer, pen, touch and zoom.** An area may take `press(e, g)`, `move(e, g)`, `release(e, g)`, `cancel(g)`,
`hover(e)` and `zoom(e)`. `move`, `release` and `cancel` need `press`.

```lua
local xoj = require("xoj")
local panel = xoj.panels.add{ id = "slider", label = "Slider", icon = "view-list-symbolic" }
local value = 0.5
local function pick(e) value = math.max(0, math.min(1, (e.x - 10) / math.max(1, e.width - 20))) panel:redraw("s") end
local function draw(a)
  local x = 10 + value * math.max(1, a.width - 20)
  return {
    { kind = "path", points = { 10, a.height / 2, a.width - 10, a.height / 2 }, color = "line", lineWidth = 4 },
    { kind = "path", points = { 10, a.height / 2, x, a.height / 2 }, color = "accent", lineWidth = 4 },
    { kind = "shape", shape = "ellipse", x = x - 8, y = a.height / 2 - 8, width = 16, height = 16, fill = "accent" },
  }, ("Value: %d%%"):format(math.floor(value * 100 + 0.5))
end
panel:setContent{ { kind = "drawing", id = "s", label = "Level", height = 36, cursor = "pointer",
                    draw = draw, press = pick, move = pick } }
```

- `press`, `move`, `release`: a drag with the primary button, a pen tip, an eraser or one finger (without `press`, one
  finger scrolls the panel). `press` is ignored while a job of the plugin runs or while the page is in use. `e` has `x`,
  `y` (which may go outside the area while dragging), `width`, `height`, `start = { x, y }`, `force` (0 to 1, or 1 where
  the device has none), `clicks` (2 on the second press of a double click), `device` (`"mouse"`, `"pen"`, `"eraser"`,
  `"touch"`), `shift`, `control` and `alt`. `g` is a fresh table per drag and stays on the area when `setContent` keeps
  its `id`.
- `cancel(g)`: called instead of `release` on Escape, a right click, a second finger, when the block is removed, when
  the window loses the keyboard or the pointer, or when the app is blocked.
- `hover(e)`: called when the pointer moves over the area with no button pressed (not for a finger, and not while a
  button is still down after Escape or a right click). `e` has `x`, `y`, `width`, `height`, `device`, `shift`, `control`
  and `alt`. After a new drawing or `release`, `hover` runs once more at the pointer's place unless `hover` itself asked
  for that drawing.
- `zoom(e)`: Ctrl with the wheel, or a pinch on a touchpad or touchscreen. `e` has `x`, `y` (the pointer or the middle
  of the pinch), `width`, `height`, `factor` (since the last call), `dx` and `dy` (how the fingers moved together). The
  plain wheel and two-finger scroll always scroll the panel; Ctrl with the wheel over an area without `zoom` goes to the
  panel as well.
- **Layer over the drawing.** What `press`, `move` and `hover` return is painted over the drawing in the main thread
  without calling `draw` again: a list of items (with color names), `nil` to keep what is there, or `false` or `{}` to
  remove it. It is removed automatically on `press`, `release`, `cancel` and when the pointer leaves. Because it is
  painted in the main thread, it must be cheap: no gradients, filled paths of at most 100 steps, pictures totaling at
  most 1 megapixel, at most 3000 items and steps in total, at most 50 ms to paint, and room within the plugin's 64 MiB
  texture limit. More than 1000 items are an error. An overlay which is too complex, takes more than 50 ms, or has no
  room in the 64 MiB is left out and noted once in the log.
- `move`, `hover` and `zoom` run at most once per frame; no point is lost at `press` or `release`. `release` and `key`
  may edit the document, open dialogs, move focus (`panel:focus`) and change the panel; `press`, `move`, `hover`,
  `zoom`, `cancel`, `keyUp` and `tick` may call the panel (`redraw`, `setContent`, `setValue`) but not change the
  document, remove the panel or call `panel:focus`. Each has 50 ms. Errors are shown after the pointer is up and
  remembered per handler (shown once until that handler succeeds). A `press` or `move` which fails gets no further
  `move`, no `release` and no `cancel`.

**Keys and focus.** An area with `key(e)` can take the keyboard by clicking it, by `Tab`, or by `panel:focus(id)`, and
shows a focus ring.
- Never taken by the area: `Tab` and `Shift+Tab` (move focus), `Escape` (cancels an active drag first, else returns the
  keyboard to the page), and any key with `Ctrl`, `Alt` or `Super`. Everything else goes to the focused area before
  button shortcuts and single-key commands of the app.
- `e` has `key` (character or key name as in `canvasKey`, such as `"a"`, `"7"`, `"plus"`, `"Left"`, `"space"`,
  `"Return"`, `"F5"`; lowercase letters with `e.shift`; Latin letters by physical key on non-Latin layouts), `shift`,
  `repeated`, `width` and `height`.
- `keyUp(e)` has the same fields (with `repeated = false`) and runs once for every key whose `key` ran, also when the
  area or window loses the keyboard, the block is removed or the app is blocked. A key already held before the area got
  the keyboard does not arrive as `repeated`. A key pressed while a job of the plugin runs or while the page is in use
  is ignored. Keys share one ordered queue with pointer events.

**Clock (`tick`).** `tick(seconds, a)` runs before each frame while the area is in sight, with `seconds` since the last
frame (at most `0.1`, so a game does not jump after a break) and `a = { width, height }`. Call `panel:redraw(id)` when
something changed, and leave `tick` out in `setContent` to stop it. `tick` stops automatically while the area is out of
sight, the window is hidden, a pen writes on the page, or the app is blocked. All areas in a window share a third of the
time, for `draw`, `tick`, `move`, `hover` and `zoom`: after work taking more than 6 ms, areas pause for twice that
duration and take turns in order. `press`, `release`, `cancel`, `key` and `keyUp` neither wait for that nor count. A
`tick` which fails stays off until the next `setContent`; a failing `draw` stops `tick` as well. Each call has 50 ms.

See [drawing.md](drawing.md#examples-of-a-drawing-area) for complete examples (a graph plotter, a color wheel and a
game).

**When it is called.** Before the area is shown, after `panel:redraw(id)` or `setContent`, and when its size, the theme,
the accent color or the text size change. Never for an area which is far out of sight or in a minimized window, and at
most once per frame. An area just above or below what is in sight is drawn too, so that it is there when scrolled to.
While a job of the plugin runs, `draw` does not run, also not between its slices: it is called when the job ends. So
keep the values in your script, change them, and call `panel:redraw("chart")`.

**Colors** may be `0xRRGGBB` or a name: `"text"`, `"dimmed"`, `"line"`, `"panel"`, and the hues of the labels. The names
follow the theme.

**What `draw` may do.** It only reads and draws: every function of the app which changes the panel, the document or the
app, or asks the user, is an error. The rule is about the functions of the app: Lua's `io` and `os` are not for `draw`
either. It has 50 ms. One area has at most 4000 items, 160 of them with a gradient, and 20,000 points and steps. A
drawing which takes more than 2 seconds to paint is given up. The drawings of one plugin share 64 MiB of memory: one
which has no room is painted when there is some again. An error, and a drawing which is given up, are shown in the area;
`draw` is called again after the next `redraw` or `setContent`.

**Pictures** are loaded with `xoj.image` at the top of the script, not in `draw`: `onReady` cannot be given there, and
loading them is not counted against the memory of the drawings. A finalizer (`__gc`) may run while `draw` does, and what
it calls of the app is refused then.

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

