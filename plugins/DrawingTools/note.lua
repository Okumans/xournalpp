local xoj = require("xoj")
local W, H, YELLOW = 90, 45, 0xf9f06b

local function paper(e)
  return { kind = "shape", shape = "rectangle", x = e.x, y = e.y - H / 2, width = W, height = H,
           fill = YELLOW, color = 0xe5a50a }
end

local function title(e)
  return { kind = "text", text = "Note", x = e.x + 6, y = e.y - 8, font = { name = "Sans", size = 12 } }
end

local function preview(e)
  return {
    { kind = "path", points = { e.start, e }, color = e.color, lineWidth = e.lineWidth },
    { kind = "shape", shape = "ellipse", x = e.start.x - 3, y = e.start.y - 3, width = 6, height = 6,
      color = e.color, fill = e.color },
    paper(e),
    title(e),
  }
end

xoj.tools.add{
  id = "note", label = "Arrow with note", icon = "xopp-draw-arrow", color = 0x000000, widths = { 0.5, 1, 1.5, 2.5, 5 },
  press = preview,
  move = preview,
  release = function(e)
    xoj.document.edit("Add note", function()
      -- from the note back to where the pen came down
      e.layer:insert{ kind = "shape", shape = "arrow", points = { e, e.start }, color = e.color,
                      lineWidth = e.lineWidth }
      e.layer:insert(paper(e))
      e.layer:insert(title(e))
    end)
  end,
}
