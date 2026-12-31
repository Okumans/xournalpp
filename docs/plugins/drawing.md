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
| `"image"` | `image` (from `xoj.image`), `x, y, width, height`, as for `layer:insert` |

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
