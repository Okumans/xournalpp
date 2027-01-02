# Drawing: the items of a preview

While the pen is down, `press` and `move` of a tool (`xoj.tools.add`) return a **preview**: a list of items, which is
painted over the page. It is no part of the document. nil keeps the preview, false or an empty list removes it. The last
item of a list is on top.

Numbers are points of the page from its upper left corner, y downwards. A color is `0xRRGGBB`.

## The items

| `kind` | Fields |
|---|---|
| `"path"` | `points` or `steps`; `close` (with `points`); `color` of the line, `lineWidth`; `fill`: a color or a gradient; `opacity`, `fillOpacity` (0 to 1) |
| `"group"` | `x, y`, `scale`, `angle`, `clip`, and the items as a list |
| `"shape"` | as for `layer:insert`; only `"rectangle"` and `"ellipse"`, without dashes |
| `"text"` | `text`, `x, y`, `font` (`{name, size}`), `color`, `anchor`, `width` |
| `"image"` | `image` (from `xoj.image` or of an element), `x, y, width, height`, as for `layer:insert` |

An item which is no path and no group is an element as `layer:insert` takes it, so that one table serves for the preview
and for the new element. Paths, groups, gradients, `anchor` and `width` of a text are for previews only: an element in a
file has none of them.

### Paths

`points` is a list of numbers, `{ x1, y1, x2, y2, ... }`, or of points, `{ {x = , y = }, ... }`. Numbers take half the
time and much less memory. A path without points is nothing, no error: so a curve may have gaps.

`steps` is a list of
- `{ "move", x, y }`, the start of a part, and `{ "line", x, y }`,
- `{ "curve", x1, y1, x2, y2, x, y }`, a Bezier curve with two control points,
- `{ "arc", cx, cy, r, from, to }`: degrees, clockwise, 0 is on the right. A line leads to its start. From 0 to 360 is a
  circle, and so is every `to - from` of 360 or more. Else the arc ends in the direction of `to`: from 90 to 0 goes on
  over 360, three quarters of a circle. Equal directions, also such which differ only by the rounding of a
  calculation, give no arc. It may be the first step,
- `{ "close" }`.

### Gradients

`fill` of a path may be `{ from = {x = , y = }, to = {x = , y = }, stops = stops }` (along a line) or
`{ center = {x = , y = }, radius = r, stops = stops }` (from the middle outwards). `stops` is a list of 2 to 16
`{ color = , opacity = , at = }`. `at` is from 0 to 1 and does not decrease; without it the stops are spread evenly.

### Texts

`anchor` says which point of the text is at `x, y`: `"top-left"` (without it), `"top"`, `"top-right"`, `"left"`,
`"center"`, `"right"`, `"bottom-left"`, `"bottom"` or `"bottom-right"`. It aligns the lines as well. `width` is where
lines break. A text without `font` or `color` is black, in the font of a new text element. The font size, times the
`scale` of the groups around the text, is at most 1000.

`xoj.textSize(text, font, width)` gives the width and height which a text takes, in points; `font` and `width` may be
left out, the font being that of a text without one. With `anchor = "top-left"` that is the box from `x, y`. Words
which are written from right to left are aligned to the right: with a `width` they are at the right end of it, not at
`x`.

### Groups

The items of a group are moved to `x, y`, turned by `angle` (degrees, clockwise, around `x, y`) and made `scale` times as
large, lines and texts too. `clip = {x = , y = , width = , height = }` cuts off what is outside of it, in the numbers of
the group. Groups go up to 8 deep. A group scaled to 0 shows nothing.

## Limits

One preview has at most 1000 items (those of groups included), 40 items with a gradient, 4000 points and steps (an
arc is several), 10,000 bytes of text and groups 8 deep. A font name has at most 200 bytes. They are what can be painted again at every motion of the pointer. A number has to be finite, and what is painted within +-100,000 points. What is wrong
is an error which names the item, as in `item 2 (group): item 1 (path): ...`.

A line which is at least a pixel wide is painted fastest when it is long: the app can leave out points which fall
into one column of pixels, and paint an opaque line without a filling in pieces.

## Examples

A tool which shows the graph of a curve from the press to the pointer:

```lua
local xoj = require("xoj")

local function graph(e)
  local points = {}
  for x = e.start.x, e.x, (e.x >= e.start.x) and 1 or -1 do
    points[#points + 1], points[#points + 2] = x, e.start.y - 30 * math.sin((x - e.start.x) / 20)
  end
  return { { kind = "path", points = points, color = 0x1a5fb4, lineWidth = 2 },
           { kind = "path", points = { e.start.x, e.start.y, e.x, e.start.y }, color = 0x77767b, lineWidth = 0.5 } }
end

xoj.tools.add{ id = "example", label = "Sine", press = graph, move = graph,
               release = function() end }
```

A dial: a group which is turned, a gradient, an arc, and a label which is as wide as its words:

```lua
local xoj = require("xoj")

local font = { name = "Sans", size = 9 }

local function dial(e)
  local angle = math.deg(math.atan(e.y - e.start.y, e.x - e.start.x))
  local words = ("%.0f degrees"):format(angle % 360)
  local width, height = xoj.textSize(words, font)
  return {
    { kind = "group", x = e.start.x, y = e.start.y,
      { kind = "path", steps = { { "arc", 0, 0, 40, 0, 360 }, { "close" } }, color = 0x1a5fb4, lineWidth = 1,
        fill = { center = { x = 0, y = 0 }, radius = 40,
                 stops = { { color = 0xffffff }, { color = 0x99c1f1, opacity = 0.6 } } } },
      { kind = "path", steps = { { "move", 0, 0 }, { "arc", 0, 0, 25, 0, angle % 360 }, { "close" } },
        fill = 0x1a5fb4, fillOpacity = 0.3 },
      { kind = "group", angle = angle,
        { kind = "path", points = { 0, 0, 40, 0 }, color = 0xc01c28, lineWidth = 2 } } },
    { kind = "path", points = { e.x - 3, e.y - height - 3, e.x + width + 3, e.y - height - 3,
                                e.x + width + 3, e.y + 3, e.x - 3, e.y + 3 }, close = true, fill = 0xffffff },
    { kind = "text", x = e.x, y = e.y, anchor = "bottom-left", text = words, font = font, color = 0x000000 },
  }
end

xoj.tools.add{ id = "example", label = "Angle", press = dial, move = dial,
               release = function() end }
```

## Examples of a drawing area

In a panel block of kind `"drawing"` (see [panels.md](panels.md#drawings)), the same items are drawn in pixels of the
panel with color names (`"text"`, `"dimmed"`, `"line"`, `"panel"` and the hues), up to 4000 items, 160 items with a
gradient and 20,000 points and steps.

### Graph plotter

Plots formulas, pans by dragging or arrow keys, zooms by Ctrl+wheel, pinch or `+`/`-`, resets on double click or `0`,
and shows a cross-hair with values on hover:

```lua
local xoj = require("xoj")
local panel = xoj.panels.add{ id = "graphs", label = "Graphs", icon = "view-list-symbolic" }

-- Turns a text such as "sin(x)/2" into a function, or nil and what is wrong
local NAMES = { pi = math.pi, e = math.exp(1), ln = math.log, log = function(v) return math.log(v, 10) end }
for _, n in ipairs{ "sin", "cos", "tan", "asin", "acos", "atan", "exp", "sqrt", "abs", "floor" } do
  NAMES[n] = math[n]
end
local function compile(words)
  local strange = words:match("[^%w%s%.%+%-%*/%^%(%)]")
  if strange then return nil, "I do not know " .. strange end
  for word in words:gmatch("%a+") do
    if word ~= "x" and not NAMES[word] then return nil, "I do not know " .. word end
  end
  words = words:gsub("(%d)%s*([%a%(])", "%1*%2"):gsub("%)%s*([%w%(])", ")*%1")
  local env = { x = 1.0 }
  for name, value in pairs(NAMES) do env[name] = value end
  local run = load("return " .. words, "=formula", "t", env)
  if not run then return nil, "it is not complete" end
  local ok, y = pcall(run)
  if not ok or type(y) ~= "number" then return nil, "it cannot be calculated" end
  return function(x) env.x = x; return run() end
end

local COLORS = { "blue", "orange", "green", "purple", "red", "teal" }
local START = { x = 0, y = 0, unit = 20 }
local curves, view = {}, { x = 0, y = 0, unit = 20 }

local function step(least)
  local power = 10.0 ^ math.floor(math.log(least / view.unit, 10))
  for _, m in ipairs{ 1, 2, 5 } do
    if m * power * view.unit >= least then return m * power end
  end
  return 10 * power
end

local function draw(a)
  local small = { name = a.font.name, size = a.font.size * 0.8 }
  local function px(x) return a.width / 2 + (x - view.x) * view.unit end
  local function py(y) return a.height / 2 - (y - view.y) * view.unit end
  local left, right = view.x - a.width / 2 / view.unit, view.x + a.width / 2 / view.unit
  local bottom, top = view.y - a.height / 2 / view.unit, view.y + a.height / 2 / view.unit
  local items = {}
  local function add(item) items[#items + 1] = item end

  local w, h = xoj.textSize("-00.00", small)
  local by = step(w + 12)
  local axisX = math.max(w + 4, math.min(a.width, px(0)))
  local axisY = math.max(0, math.min(a.height - h - 2, py(0)))
  for i = math.ceil(left / by), math.floor(right / by) do
    add{ kind = "path", points = { px(i * by), 0, px(i * by), a.height }, color = i == 0 and "dimmed" or "line", lineWidth = 1 }
    if i ~= 0 then add{ kind = "text", x = px(i * by), y = axisY + 2, anchor = "top", text = ("%g"):format(i * by), font = small, color = "dimmed" } end
  end
  for i = math.ceil(bottom / by), math.floor(top / by) do
    add{ kind = "path", points = { 0, py(i * by), a.width, py(i * by) }, color = i == 0 and "dimmed" or "line", lineWidth = 1 }
    if i ~= 0 then add{ kind = "text", x = axisX - 4, y = py(i * by), anchor = "right", text = ("%g"):format(i * by), font = small, color = "dimmed" } end
  end

  local names = {}
  for n, curve in ipairs(curves) do
    local points = {}
    for x = 0, a.width do
      local y = py(curve.f(left + x / view.unit))
      if y > -a.height and y < 2 * a.height then
        points[#points + 1], points[#points + 2] = x, y
      elseif #points > 0 then
        add{ kind = "path", points = points, color = curve.color, lineWidth = 2 }
        points = {}
      end
    end
    add{ kind = "path", points = points, color = curve.color, lineWidth = 2 }
    names[n] = curve.text
  end
  return items, ("%s, for x from %.3g to %.3g"):format(#names > 0 and table.concat(names, ", ") or "No curves", left, right)
end

local function zoom(factor, x, y, width, height)
  local vx, vy = view.x + (x - width / 2) / view.unit, view.y - (y - height / 2) / view.unit
  local unit = math.max(0.1, math.min(1000, view.unit * factor))
  view = { x = vx - (x - width / 2) / unit, y = vy + (y - height / 2) / unit, unit = unit }
  panel:redraw("graph")
end

local function move(dx, dy)
  view = { x = view.x - dx / view.unit, y = view.y + dy / view.unit, unit = view.unit }
  panel:redraw("graph")
end

local function reset() view = START panel:redraw("graph") end

local function read(e)
  local x = view.x + (e.x - e.width / 2) / view.unit
  local items = { { kind = "path", points = { e.x, 0, e.x, e.height }, color = "dimmed", lineWidth = 1 } }
  for _, curve in ipairs(curves) do
    local y = curve.f(x)
    local py = e.height / 2 - (y - view.y) * view.unit
    if py >= 0 and py <= e.height then
      items[#items + 1] = { kind = "shape", shape = "ellipse", x = e.x - 4, y = py - 4, width = 8, height = 8, fill = curve.color, color = "panel" }
      local right = e.x > e.width / 2
      items[#items + 1] = { kind = "text", x = e.x + (right and -8 or 8), y = py - 4, anchor = right and "bottom-right" or "bottom-left",
                            text = ("%.3g, %.3g"):format(x, y), color = curve.color }
    end
  end
  return items
end

local MOVES = { Left = { 20, 0 }, Right = { -20, 0 }, Up = { 0, 20 }, Down = { 0, -20 } }

local function add(text)
  curves[#curves + 1] = { text = text, f = compile(text), color = COLORS[#curves % #COLORS + 1] }
end

local function show()
  local tags = { kind = "row", align = "start" }
  for i, curve in ipairs(curves) do
    tags[i] = { kind = "label", text = curve.text, background = curve.color, padding = "sm", size = "sm", font = "mono" }
  end
  panel:setContent{
    { kind = "drawing", id = "graph", label = "Graph", cursor = "move", draw = draw,
      press = function(e, g)
        if e.clicks == 2 then return reset() end
        g.x, g.y = e.x, e.y
      end,
      move = function(e, g)
        if not g.x then return end
        move(e.x - g.x, e.y - g.y)
        g.x, g.y = e.x, e.y
      end,
      hover = read,
      zoom = function(e) move(e.dx, e.dy) zoom(e.factor, e.x, e.y, e.width, e.height) end,
      key = function(e)
        local to = MOVES[e.key]
        if to then move(to[1], to[2])
        elseif e.key == "plus" or e.key == "equal" then zoom(1.25, e.width / 2, e.height / 2, e.width, e.height)
        elseif e.key == "minus" then zoom(0.8, e.width / 2, e.height / 2, e.width, e.height)
        elseif e.key == "0" then reset() end
      end },
    tags,
    { kind = "text", id = "formula", label = "Add a formula, such as sin(x) / x", run = function(text) add(text) panel:setValue("formula", "") show() end,
      check = function(text) local f, problem = compile(text) return not f and text ~= "" and problem or nil end },
  }
end

add("3sin(x)")
add("x^2/8 - 4")
show()
```

### Color wheel

Picks hue, saturation and brightness by pointer or arrow/`+`/`-` keys (with `Shift` for fine steps), keeping the drag
across `setContent`:

```lua
local xoj = require("xoj")
local panel = xoj.panels.add{ id = "wheel", label = "Color wheel", icon = "preferences-color-symbolic" }
local hue, sat, value = 210, 0.75, 0.9

local function rgb(h, s, v)
  local function part(n)
    local k = (n + h / 60) % 6
    return math.floor((v - v * s * math.max(0, math.min(k, 4 - k, 1))) * 255 + 0.5)
  end
  return part(5) << 16 | part(3) << 8 | part(1)
end

local function place(a)
  local r = a.width / 2 - 6
  return r + 6, r + 6, r, 2 * r + 24
end

local function handle(x, y, color)
  return { kind = "shape", shape = "ellipse", x = x - 8, y = y - 8, width = 16, height = 16, color = 0xffffff, lineWidth = 3, fill = color },
         { kind = "shape", shape = "ellipse", x = x - 10, y = y - 10, width = 20, height = 20, color = 0x000000, lineWidth = 1 }
end

local function draw(a)
  local cx, cy, r, bar = place(a)
  local items = {}
  for d = 0, 358, 2 do
    items[#items + 1] = { kind = "path", fill = rgb(d, 1, value),
                          steps = { { "move", cx, cy }, { "arc", cx, cy, r, d - 1, d + 2 }, { "close" } } }
  end
  local gray = rgb(0, 0, value)
  items[#items + 1] = { kind = "path", steps = { { "arc", cx, cy, r, 0, 360 }, { "close" } },
                        fill = { center = { x = cx, y = cy }, radius = r, stops = { { color = gray }, { color = gray, opacity = 0 } } } }
  items[#items + 1] = { kind = "path", points = { 6, bar, a.width - 6, bar, a.width - 6, bar + 20, 6, bar + 20 }, close = true,
                        fill = { from = { x = 6, y = 0 }, to = { x = a.width - 6, y = 0 }, stops = { { color = 0 }, { color = rgb(hue, sat, 1) } } } }
  local t = math.rad(hue)
  for _, h in ipairs{ { cx + math.cos(t) * sat * r, cy + math.sin(t) * sat * r, rgb(hue, sat, value) },
                      { 6 + value * (a.width - 12), bar + 10, rgb(hue, sat, value) } } do
    items[#items + 1], items[#items + 2] = handle(h[1], h[2], h[3])
  end
  return items, ("Hue %.0f degrees, saturation %.0f %%, brightness %.0f %%"):format(hue, sat * 100, value * 100)
end

local show
local function pick(e, g)
  local cx, cy, r, bar = place(e)
  if g.bar == nil then g.bar = e.y > bar - 8 end
  if g.bar then
    value = math.max(0, math.min(1, (e.x - 6) / (e.width - 12)))
  else
    local dx, dy = e.x - cx, e.y - cy
    hue, sat = math.deg(math.atan(dy, dx)) % 360, math.min(1, math.sqrt(dx * dx + dy * dy) / r)
  end
  show()
end

local function key(e)
  local by = e.shift and 1 or 5
  if e.key == "Left" then hue = (hue - by) % 360
  elseif e.key == "Right" then hue = (hue + by) % 360
  elseif e.key == "Up" then sat = math.min(1, sat + by / 100)
  elseif e.key == "Down" then sat = math.max(0, sat - by / 100)
  elseif e.key == "plus" then value = math.min(1, value + by / 100)
  elseif e.key == "minus" then value = math.max(0, value - by / 100) end
  show()
end

function show()
  local color = rgb(hue, sat, value)
  panel:setContent{
    { kind = "drawing", id = "wheel", label = "Color wheel", aspect = 0.84, draw = draw, press = pick, move = pick, key = key },
    { kind = "row",
      { kind = "label", text = ("#%06x"):format(color), background = ("#%06x"):format(color), font = "mono" },
      { kind = "button", id = "use", label = "Use it for the tool", style = "primary",
        run = function() app.changeToolColor{ color = color } end } },
  }
end
show()
```

### Snake

Uses `tick`, `key`, `panel:focus` and swipe gestures (`press`/`release`), and stops the clock when the game ends by
leaving `tick` out:

```lua
local xoj = require("xoj")
local panel = xoj.panels.add{ id = "snake", label = "Snake", icon = "input-gaming-symbolic" }
local CELLS, STEP = 15, 0.14
local KEYS = { Left = { -1, 0 }, Right = { 1, 0 }, Up = { 0, -1 }, Down = { 0, 1 } }
local snake, way, turns, food, waited, state, best = {}, nil, {}, nil, 0, "ready", 0
local show

local function isOnSnake(x, y)
  for _, c in ipairs(snake) do if c.x == x and c.y == y then return true end end
  return false
end

local function start()
  snake, way, turns, waited, state = { { x = 5, y = 8 }, { x = 4, y = 8 }, { x = 3, y = 8 } }, KEYS.Right, {}, 0, "playing"
  food = { x = 11, y = 8 }
  show()
  panel:focus("board")
end

local function step()
  way = table.remove(turns, 1) or way
  local x, y = snake[1].x + way[1], snake[1].y + way[2]
  if x < 1 or y < 1 or x > CELLS or y > CELLS or isOnSnake(x, y) then
    state, best = "over", math.max(best, #snake - 3)
    return show()
  end
  table.insert(snake, 1, { x = x, y = y })
  if x == food.x and y == food.y then
    repeat food = { x = math.random(CELLS), y = math.random(CELLS) } until not isOnSnake(food.x, food.y)
  else
    table.remove(snake)
  end
  panel:redraw("board")
end

local function tick(seconds)
  waited = waited + seconds
  if waited >= STEP then
    waited = waited - STEP
    step()
  end
end

local function turn(to)
  local last = turns[#turns] or way
  if to and #turns < 2 and to[1] ~= -last[1] and to[2] ~= -last[2] then turns[#turns + 1] = to end
end

local function draw(a)
  local c = a.width / CELLS
  local items = { { kind = "path", points = { 0, 0, a.width, 0, a.width, a.height, 0, a.height }, close = true, fill = "line", fillOpacity = 0.5 } }
  if food and state == "playing" then
    items[2] = { kind = "shape", shape = "ellipse", x = (food.x - 0.85) * c, y = (food.y - 0.85) * c, width = 0.7 * c, height = 0.7 * c, fill = "red", color = "red" }
  end
  if #snake > 0 then
    local body = {}
    for _, s in ipairs(snake) do body[#body + 1], body[#body + 2] = (s.x - 0.5) * c, (s.y - 0.5) * c end
    items[#items + 1] = { kind = "path", points = body, color = "green", lineWidth = 0.75 * c }
    items[#items + 1] = { kind = "shape", shape = "ellipse", x = body[1] - 2, y = body[2] - 2, width = 4, height = 4, fill = "panel", color = "panel" }
  end
  local words = state == "over" and "Game over" or state == "ready" and "Arrow keys or a finger turn the snake"
  if words then
    items[#items + 1] = { kind = "text", x = a.width / 2, y = a.height / 2, anchor = "center", text = words, width = a.width - 24 }
  end
  return items, ("%s. Length %d"):format(words or "Playing", #snake)
end

function show()
  panel:setContent{
    { kind = "row",
      { kind = "label", text = ("Points %d"):format(math.max(0, #snake - 3)), bold = true },
      { kind = "label", text = ("Best %d"):format(best), style = "dimmed" } },
    { kind = "drawing", id = "board", label = "Snake board", aspect = 1, draw = draw,
      tick = state == "playing" and tick or nil,
      key = function(e) if not e.repeated then turn(KEYS[e.key]) end end,
      press = function() end,
      release = function(e)
        local dx, dy = e.x - e.start.x, e.y - e.start.y
        if state ~= "playing" or dx == dy then return end
        turn(math.abs(dx) > math.abs(dy) and { dx > 0 and 1 or -1, 0 } or { 0, dy > 0 and 1 or -1 })
      end },
    { kind = "button", id = "play", label = state == "ready" and "Play" or "Play again", style = "primary", run = start },
  }
end
show()
```
