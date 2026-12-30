# Panels: tabs of a plugin in the sidebar

A plugin adds a tab to the sidebar with `xoj.panels.add`. What it can show so far is a list: `panel:setRows` gives it
the rows. The names of all functions are in `plugins/luapi_application.def.lua`. A plugin needs `api=2` in the section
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

`run`, `toggle` and `panel.selected` give the table which the script made for the row. The box does not turn by itself:
it shows the `checked` of the row, so set the rows again after the change. An edit which is refused, and an undo, need
nothing special then. `panel:select` marks a row, given its id or its table: `panel:select(panel.selected)` works.

`run` and `toggle` are actions of the user, as a command is: they may edit the document and open a dialog.

`buttons` are commands of the plugin. The button goes when its command is removed, and does not come back when the
command is added again.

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

