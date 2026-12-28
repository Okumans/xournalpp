local xoj = require("xoj")

local function measure(e)
  local dx, dy = e.x - e.start.x, e.y - e.start.y
  local cm = math.sqrt(dx * dx + dy * dy) * 2.54 / 72
  return {
    { kind = "path", points = { e.start, e }, color = e.color, lineWidth = 1.5 },
    { kind = "text", x = e.x + 8, y = e.y + 8, text = string.format("%.1f cm", cm), color = e.color },
  }
end

-- No release: the ruler leaves nothing on the page
xoj.tools.add{ id = "ruler", label = "Ruler", icon = "xopp-setsquare", color = 0x1a5fb4, press = measure, move = measure }
