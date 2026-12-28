local xoj = require("xoj")
local picture = xoj.image("stamp.png")
local WIDTH = 48
local HEIGHT = WIDTH * picture.height / picture.width

-- One table for the preview and for the new element
local function box(e)
  return { kind = "image", image = picture, x = e.x - WIDTH / 2, y = e.y - HEIGHT / 2, width = WIDTH, height = HEIGHT }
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
