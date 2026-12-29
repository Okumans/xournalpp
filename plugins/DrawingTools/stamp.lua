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
