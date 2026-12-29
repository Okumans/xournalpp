# Forms: settings and questions of a plugin

A plugin describes fields, and the program shows them: on the page "Plugins" of the preferences (`xoj.settings.add`) or
in a dialog (`xoj.dialog`). The names of all functions are in `plugins/luapi_application.def.lua`. A plugin needs
`api=2` in the section `[plugin]` of its `plugin.ini`, and no permission.

## Fields

A field is a table. The order of the list is the order on the screen.

| Option | Value | If left out |
|---|---|---|
| `kind` | one of the kinds below | an error |
| `id` | letters, digits, `-`, `_` and `.`. In the preferences it is the name of the setting | an error |
| `label` | text | an error |
| `description` | one or two sentences | none |
| `default` | a value of the kind | see below |
| `check` | `function(value, values)`: the text it returns refuses the value, `nil` accepts it | everything is accepted |

| `kind` | Own options | Value in Lua | `default` if left out |
|---|---|---|---|
| `"switch"` | | `true` or `false` | `false` |
| `"text"` | `required`: not empty | text, one line | `""` |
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
local picture = xoj.image("stamp.png")

xoj.settings.add{
  title = "Stamp",
  fields = {
    { kind = "number", id = "stampWidth", label = "Width", description = "In points. The height follows the picture",
      min = 10, max = 400, default = 48 },
    { kind = "switch", id = "stampCentered", label = "Center on the pointer",
      description = "Otherwise the pointer is the top left corner", default = true },
  },
}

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
  press = preview,
  move = preview,
  release = function(e)
    xoj.document.edit("Place stamp", function() e.layer:insert(box(e)) end)
  end,
}
```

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

`check` is called often and has to be quick. It can read the document and the settings, but not change the document or open anything. In a dialog OK
goes to the first refused field. In the preferences, a value which is refused is not stored when they are closed, and the
user is told so.
