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

local function loadPicture()
  local ok, result = pcall(xoj.image, xoj.settings.get("stampPicture"))
  if not ok then xoj.toast("The picture of the stamp cannot be read") end
  picture = ok and result or xoj.image("stamp.png")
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
