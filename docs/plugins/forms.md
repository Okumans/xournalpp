# Forms: settings and questions of a plugin

A plugin describes fields, and the program shows them: on the page "Plugins" of the preferences (`xoj.settings.add`), in
the style bar while a tool is chosen (`options` of `xoj.tools.add`), or in a dialog (`xoj.dialog`). The names of all
functions are in `plugins/luapi_application.def.lua`. A plugin needs `api=2` in the section `[plugin]` of its
`plugin.ini`, and no permission.

## Fields

A field is a table. The order of the list is the order on the screen.

| Option | Value | If left out |
|---|---|---|
| `kind` | one of the kinds below | an error |
| `id` | letters, digits, `-`, `_` and `.`. In the preferences it is the name of the setting | an error |
| `label` | text | an error |
| `shortLabel` | a shorter `label` for the style bar | the `label` |
| `description` | one or two sentences | none |
| `default` | a value of the kind | see below |
| `check` | `function(value, values)`: the text it returns refuses the value, `nil` accepts it | everything is accepted |

| `kind` | Own options | Value in Lua | `default` if left out |
|---|---|---|---|
| `"switch"` | | `true` or `false` | `false` |
| `"text"` | `required`: not empty. `lines` (2 to 10), only in a [panel](panels.md) | text of at most 65000 letters; one line, of at most 65534 bytes, without `lines` | `""` |
| `"number"` | `min`, `max`, `step` (1) | number. An integer if `step` is one | an error |
| `"choice"` | `choices`: `{ "cm", "inch" }` or `{ { id = "cm", label = "Centimetres" }, ... }` | the id | the first one |
| `"color"` | | `0xRRGGBB` | an error |
| `"font"` | | `{ name = "Sans Bold", size = 12 }` | an error |
| `"file"` | `filter` (`{ "*.png" }`), `mode` (`"open"`, `"save"` or `"folder"`), `required` | the path, or `false`: none | `false` |

There is no option for a unit: write it into the description. An option which a kind does not have is an error, so that
a wrong name is seen at once.

## Settings

`xoj.settings.add` shows a group of fields. A plugin may add several groups, such as one for each tool. Add them while
the plugin is loaded, before the first `xoj.settings.get`.

`xoj.settings.get(id)` always gives a value which the field can have: what is stored, or the default. So a tool can ask
for it each time it needs it. The user sees the settings only while the plugin is switched on.

What the user changes is stored when the preferences are closed. A script which has to do something then listens to
`settingsChanged`; the `origin` of this event is `""` if the user changed something, and the id of the plugin if its own
script did.

This is the stamp of the plugin `DrawingTools`:

```lua
local xoj = require("xoj")

xoj.settings.add{
  title = "Stamp",
  fields = {
    { kind = "file", id = "stampPicture", label = "Picture", filter = { "*.png", "*.jpg", "*.jpeg" },
      default = "stamp.png" },
    { kind = "number", id = "stampWidth", label = "Width", description = "In points. The height follows the picture",
      min = 10, max = 400, default = 48 },
    { kind = "switch", id = "stampCentered", label = "Center on the pointer", shortLabel = "Centered",
      description = "Otherwise the pointer is the top left corner", default = true },
  },
}

local picture

local function fallBack()
  xoj.toast("The picture of the stamp cannot be read")
  picture = xoj.image("stamp.png")
end

-- Some faults of a file show at once, damaged pixels only when the picture is unpacked
local function loadPicture()
  local ok, result
  ok, result = pcall(xoj.image, xoj.settings.get("stampPicture"), {
    onReady = function(readable)
      if not readable and picture == result then fallBack() end  -- Unless another one was chosen meanwhile
    end,
  })
  if ok then picture = result else fallBack() end
end

loadPicture()
xoj.events.on("settingsChanged", loadPicture)

-- One table for the preview and for the new element
local function box(e)
  local width = xoj.settings.get("stampWidth")
  local height = width * picture.height / picture.width
  local shift = xoj.settings.get("stampCentered") and 0.5 or 0
  return { kind = "image", image = picture, x = e.x - shift * width, y = e.y - shift * height,
           width = width, height = height }
end

local function preview(e)
  return { box(e) }
end

xoj.tools.add{
  id = "stamp", label = "Stamp", icon = "stamp.png",
  options = { "stampWidth", "stampCentered" },
  press = preview,
  move = preview,
  release = function(e)
    xoj.document.edit("Place stamp", function() e.layer:insert(box(e)) end)
  end,
}
```

A group with a font, a color, a choice and a file, for a tool which writes notes:

```lua
local xoj = require("xoj")

xoj.settings.add{
  title = "Sticky note",
  description = "Used for new notes",
  fields = {
    { kind = "font", id = "noteFont", label = "Font", default = { name = "Sans", size = 12 } },
    { kind = "color", id = "notePaper", label = "Paper", default = 0xf9f06b },
    { kind = "choice", id = "noteSize", label = "Size", default = "medium",
      choices = { { id = "small", label = "Small" }, { id = "medium", label = "Medium" }, { id = "large", label = "Large" } } },
    { kind = "file", id = "notePicture", label = "Picture in the corner", filter = { "*.png" } },
  },
}

local WIDTHS = { small = 80, medium = 120, large = 180 }

xoj.tools.add{
  id = "note", label = "Sticky note", icon = "note.png",
  press = function() end,
  release = function(e)
    local get = xoj.settings.get
    local width = WIDTHS[get("noteSize")]
    local picture = get("notePicture") and xoj.image(get("notePicture"))
    xoj.document.edit("Add note", function()
      e.layer:insert{ kind = "shape", shape = "rectangle", x = e.x, y = e.y, width = width, height = width / 2,
                      fill = get("notePaper") }
      e.layer:insert{ kind = "text", text = "Note", x = e.x + 6, y = e.y + 6, font = get("noteFont") }
      if picture then
        e.layer:insert{ kind = "image", image = picture, x = e.x + width - 20, y = e.y + 4, width = 16, height = 16 }
      end
    end)
  end,
}
```

## Options of a tool

`options` of `xoj.tools.add` puts fields into the style bar, behind the color and the width of the tool. What does not
fit goes into the menu "⋯" at its end. A tool has at most 8, and each entry is one of these:

- the `id` of a field which `xoj.settings.add` has added before, as in the stamp above. The user finds it in the
  preferences and in the bar
- a field as a table. It is in the bar only

Both are settings of the plugin with one value: read them with `xoj.settings.get(id)`. Two tools may name the same
`id`. If a group is removed, its fields leave the bar, and come back when they are added again.

In the bar each change is stored at once: with the click, when a slider is let go, and with Enter or a click elsewhere
after typing. Escape gives up what was typed. `check` works as elsewhere. Its `values` are those of the same group, or
those of all tables in `options`.

```lua
local xoj = require("xoj")
local get = xoj.settings.get

local function frame(e)
  return {
    kind = "shape", shape = get("frameShape"),
    x = math.min(e.x, e.start.x), y = math.min(e.y, e.start.y),
    width = math.abs(e.x - e.start.x), height = math.abs(e.y - e.start.y),
    color = e.color, lineWidth = e.lineWidth, fill = get("frameFilled") and e.color or nil,
  }
end

local function preview(e)
  return { frame(e) }
end

xoj.tools.add{
  id = "frame", label = "Frame", icon = "view-grid-symbolic", color = 0x1a5fb4, widths = { 0.5, 1, 1.5, 2.5, 5 },
  options = {
    { kind = "choice", id = "frameShape", label = "Shape",
      choices = { { id = "rectangle", label = "Rectangle" }, { id = "ellipse", label = "Ellipse" } } },
    { kind = "switch", id = "frameFilled", label = "Filled" },
  },
  press = preview,
  move = preview,
  release = function(e)
    xoj.document.edit("Draw frame", function() e.layer:insert(frame(e)) end)
  end,
}
```

## Pictures of the user

`xoj.image` reads a file which the user chose in a field of the kind `"file"`, without the permission `files`:

- only this file, and only as a picture. Everything else in its folder stays closed, and so does `io.open`
- only for `mode = "open"`. The path of a field with `"save"` or `"folder"` is a text and no more
- chosen in the preferences or in the style bar: as long as the setting is this path, also after a restart.
  `xoj.settings.set` with the same path gives no right
- chosen in a dialog: until the plugin is unloaded. If it is needed longer, make it a setting

The file can be gone or broken when it is read: call `xoj.image` with `pcall`, as the stamp above does. Damaged pixels
are no error there, because the picture is unpacked later: give `onReady` to be told, as the stamp does too.

## Questions

`xoj.dialog` asks before something is done. The script goes on at once; `run` is called with the values after a click on
OK, `cancel` if the user closes the dialog. Both count as asked by the user, so `run` may change the document.

- It only comes up after an action of the user: from a command, from `release` of a tool, or from `run` of another
  dialog. Elsewhere it is an error; use `xoj.toast` there.
- It gives `nil, "busy"` if another dialog or the preferences are open.
- It is closed, as with Cancel, if another document takes the place of the one which is open.
- Without `fields` it is a question with two buttons.
- `values` goes before the defaults. What is in it and does not fit is passed over, so a table of an older version of the
  plugin does no harm.

This command inserts a table and begins with what was used last:

```lua
local xoj = require("xoj")

local function insertTable(v)
  xoj.settings.set("lastTable", v)
  local page = xoj.document.currentPage()
  local layer = page.layerInUse or page:layer(1)
  local x, y, width, height = 60, 60, page.width - 120, v.rows * v.rowHeight

  local function line(x1, y1, x2, y2)
    layer:insert{ kind = "shape", shape = "line", points = { { x = x1, y = y1 }, { x = x2, y = y2 } }, color = v.color }
  end

  xoj.document.edit("Insert table", function()
    for i = 0, v.rows do line(x, y + i * v.rowHeight, x + width, y + i * v.rowHeight) end
    for i = 0, v.columns do line(x + i * width / v.columns, y, x + i * width / v.columns, y + height) end
  end)
end

xoj.commands.add{
  id = "table", label = "Insert table…",
  run = function()
    xoj.dialog{
      title = "Insert table",
      fields = {
        { kind = "number", id = "rows", label = "Rows", min = 1, max = 50, default = 3 },
        { kind = "number", id = "columns", label = "Columns", min = 1, max = 20, default = 4 },
        { kind = "number", id = "rowHeight", label = "Row height", description = "In points", min = 5, max = 200,
          step = 0.5, default = 20 },
        { kind = "color", id = "color", label = "Lines", default = 0x000000 },
      },
      values = xoj.settings.get("lastTable"),
      ok = "Insert",
      run = insertTable,
    }
  end,
}
```

## Refusing a value

A number cannot leave its range, and `required` keeps a text or a file from being empty. For everything else there is
`check`. It gets the value and the values of all fields, and returns the sentence which the user reads below the field:

```lua
local xoj = require("xoj")

local function checkPages(text)
  if text:find("[^%d%s,-]") then
    return "Write pages such as 1-4, 7"
  end
end

xoj.commands.add{
  id = "copyPages", label = "Copy pages…",
  run = function()
    xoj.dialog{
      title = "Copy pages",
      fields = { { kind = "text", id = "pages", label = "Pages", required = true, check = checkPages } },
      ok = "Copy",
      run = function(v) xoj.toast("Pages: " .. v.pages) end,
    }
  end,
}
```

`check` is called often and has to be quick. It can read the document and the settings, but not change the document, store
a setting or open anything. A `check` which fails with an error accepts the value. In a dialog OK
goes to the first refused field. In the preferences, a value which is refused is not stored when they are closed, and the
user is told so. In the style bar the old value stays; the reason is shown below what was typed, or on a toast.
