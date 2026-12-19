"""The shape style row under the header bar (ShapeStyleBar): it appears for selected shapes and for the Shape tool,
edits them with one undo step per change, and leaves the pen and non-shape elements alone.

The row is centred, so where a control is depends on the visible groups. The scenarios find the 1 px separators
between the groups on screen and click at fixed offsets from them (every group has a constant width: the value labels
and pictures take the same space whatever they show). Revealing the row moves the page down (until the page-jump
compensation lands), so the page is located again after each change of the row's visibility.
"""
from collections.abc import Sequence
from typing import cast

import numpy as np

from e2elib import COLORS, AppSettings, Doc, Frame, Point, ShapeItem, T, count_color, frame_diff, region, scenario

ROW_Y = 75                   # centre line of the row's controls (the row spans y 54..95, under the header bar)
SEP_BAND = (68, 80)          # the group separators cross this band

# x offset of each control from the separator left of its group (the first group: from the separator right of it)
OFFSETS: dict[str, int] = {
    "stroke": -34, "fill": 80, "width_s": 65, "width_m": 90, "width_l": 115, "solid": 28, "dashed": 57, "dotted": 86,
    "sharp": 24, "round": 45, "start": 85, "end": 143, "opacity": 100, "front": 28, "back": 58,
}
CONTROL_GROUP: dict[str, str] = {
    "stroke": "stroke", "fill": "fill", "width_s": "width", "width_m": "width", "width_l": "width",
    "solid": "lineStyle", "dashed": "lineStyle", "dotted": "lineStyle", "sharp": "corners", "round": "corners",
    "start": "heads", "end": "heads", "opacity": "opacity", "front": "order", "back": "order",
}

# The visible groups per context
CLOSED = ("stroke", "fill", "width", "lineStyle", "corners", "opacity", "order")
LINEAR = ("stroke", "width", "lineStyle", "heads", "opacity", "order")
MIXED = ("stroke", "width", "lineStyle", "opacity", "order")
TOOL_CLOSED = ("stroke", "fill", "width", "lineStyle", "corners", "opacity")

# Popover geometry, relative to the centre of the control that opened it
SWATCH_DX0, SWATCH_DX, SWATCH_COLS = {"stroke": -68, "fill": -127}, 34, 5
SWATCH_Y0, SWATCH_DY = {"stroke": 125, "fill": 161}, 34
FILL_NONE_Y = 124
SLIDER = {"opacity": (124, -74, 78), "fill": (265, -76, 77)}    # y, x of 0 %, x of 100 %
HEAD_Y0, HEAD_DY = 124, 30
HEADS = ("none", "arrow", "triangle", "dot", "bar")

SHAPE_S, SHAPE_M, SHAPE_L = 0.85, 1.41, 2.26     # Shape tool thickness at the fine, medium and thick sizes


# ----------------------------------------------------------------------------------------------------------------
# Locating the row
# ----------------------------------------------------------------------------------------------------------------
def separators(img: Frame) -> list[int]:
    """x of the 1 px separators between the row's groups (none while the row is hidden)."""
    bg = img[60, 5].astype(int)
    d = np.abs(img[SEP_BAND[0] : SEP_BAND[1]].astype(int) - bg).sum(axis=2)
    return [x for x in range(1, img.shape[1] - 1)
            if d[:, x].min() > 15 and d[:, x].max() - d[:, x].min() < 12 and d[:, x - 1].max() < 6
            and d[:, x + 1].max() < 6]


def row_visible(t: T) -> bool:
    """The row is shown: the band under the header bar has the header's background instead of the canvas."""
    img = t.settle(timeout=2, quiet=0.2)
    header, below = img[20, 150].astype(int), img[70, 150].astype(int)
    return bool(np.abs(header - below).sum() < 6)


def control(t: T, groups: Sequence[str], name: str) -> Point:
    """Screen point of a row control, given the visible groups in order."""
    seps = separators(t.frame())
    if len(seps) != len(groups) - 1:
        t.check(False, f"the row shows {len(groups)} groups ({', '.join(groups)})", f"separators at {seps}")
        raise RuntimeError("row layout not as expected")
    i = list(groups).index(CONTROL_GROUP[name])
    base = seps[0] if i == 0 else seps[i - 1]
    return base + OFFSETS[name], ROW_Y


def press(t: T, groups: Sequence[str], name: str) -> Point:
    """Click a row control; returns where."""
    p = control(t, groups, name)
    t.click(*p)
    t.settle(timeout=2, quiet=0.2)
    return p


def open_popover(t: T, groups: Sequence[str], name: str) -> Point:
    """Click a menu button of the row and wait until its popover is on screen (just below the row)."""
    p = control(t, groups, name)
    band = (p[0] - 30, 104, p[0] + 30, 116)
    before = region(t.frame(), *band).copy()
    t.click(*p)
    opened = t.wait_for(lambda: frame_diff(before, region(t.frame(), *band)) > 300, 5, what="popover")
    t.settle(timeout=2, quiet=0.25)
    if not opened:
        t.check(False, f"the {name} popover opens")
        raise RuntimeError("popover did not open")
    return p


def pick_swatch(t: T, groups: Sequence[str], which: str, color: str) -> None:
    """Open the Stroke or Fill popover and click a palette colour."""
    bx, _ = open_popover(t, groups, which)
    i = COLORS.index(color)
    t.click(bx + SWATCH_DX0[which] + SWATCH_DX * (i % SWATCH_COLS), SWATCH_Y0[which] + SWATCH_DY * (i // SWATCH_COLS))
    t.settle(timeout=2, quiet=0.2)
    if which == "fill":
        t.key("Escape")                 # the Fill popover stays open after a pick (Stroke's closes)
        t.settle(timeout=2, quiet=0.2)
    t.park_pointer()


def slider_x(bx: int, which: str, percent: float) -> int:
    _, x0, x1 = SLIDER[which]
    return int(round(bx + x0 + (x1 - x0) * percent / 100))


def set_opacity(t: T, groups: Sequence[str], percent: int) -> None:
    """Open the Opacity popover and click its slider at `percent` (the slider jumps there)."""
    bx, _ = open_popover(t, groups, "opacity")
    t.click(slider_x(bx, "opacity", percent), SLIDER["opacity"][0])
    t.settle(timeout=2, quiet=0.2)
    t.key("Escape")
    t.settle(timeout=2, quiet=0.2)
    t.park_pointer()


def pick_head(t: T, which: str, head: str) -> None:
    bx, _ = open_popover(t, LINEAR, which)
    t.click(bx, HEAD_Y0 + HEAD_DY * HEADS.index(head))
    t.settle(timeout=2, quiet=0.2)
    t.park_pointer()


# ----------------------------------------------------------------------------------------------------------------
# Canvas helpers
# ----------------------------------------------------------------------------------------------------------------
def relocate(t: T) -> None:
    """Find the page again: showing or hiding the row moves it."""
    t.settle(timeout=2, quiet=0.2)
    t.find_page()


def click_ink(t: T, x: float, y: float, r: int = 8) -> None:
    """Click the darkest pixel of the column at page point (x, y) +- r px: the outline of a thin shape."""
    img = t.frame()
    sx, sy = t.pt(x, y)
    col = img[sy - r : sy + r + 1, sx].astype(int).sum(axis=1)
    t.click(sx, sy - r + int(col.argmin()))
    t.settle(timeout=2, quiet=0.2)
    t.park_pointer()
    relocate(t)


def draw_shape(t: T, key: str, pts: Sequence[tuple[float, float]]) -> None:
    """Draw with the Shape tool (bare key r: rectangle, a: arrow)."""
    t.key(key)
    relocate(t)
    t.draw(pts, step=5)


def select_object(t: T, x: float, y: float) -> None:
    """Select Object, then click the outline at page point (x, y)."""
    t.select_tool("object")
    relocate(t)
    click_ink(t, x, y)


def saved(t: T) -> Doc:
    t.save()
    relocate(t)
    return t.doc()


def only_shape(t: T, d: Doc) -> ShapeItem | None:
    t.check(len(d.shapes) == 1, "one shape in the document", str([s.attrs for s in d.shapes]))
    return d.shapes[0] if d.shapes else None


def undo(t: T) -> Doc:
    t.combo("ctrl+z")
    t.settle(timeout=2, quiet=0.2)
    return saved(t)


RECT_PTS = [(300, 200), (500, 300)]
ARROW_PTS = [(300, 360), (500, 420)]


# ----------------------------------------------------------------------------------------------------------------
# Scenarios
# ----------------------------------------------------------------------------------------------------------------
@scenario("shapestyle.row_visibility", "shapestyle")
def row_visibility(t: T) -> None:
    t.start()
    t.check(not row_visible(t), "no row at start (pen, nothing selected)")
    t.draw([(600, 100), (700, 150)], step=5)                 # a pen stroke for later
    draw_shape(t, "r", RECT_PTS)
    t.check(row_visible(t), "the Shape tool shows the row")
    t.snap("shape-tool")
    t.key("p")
    t.check(not row_visible(t), "the pen hides it")
    relocate(t)
    t.tool("select")                                         # Smart Select
    relocate(t)
    click_ink(t, 400, 200)
    t.check(row_visible(t), "clicking the rectangle with the select tool shows the row")
    t.check(len(separators(t.frame())) == len(CLOSED) - 1, "with the rectangle's groups",
            str(separators(t.frame())))
    t.snap("rectangle-selected")
    x, y = t.pt(400, 440)
    t.click(x, y)                                            # empty page
    t.park_pointer()
    t.check(not row_visible(t), "clicking empty space hides it")
    relocate(t)
    click_ink(t, 650, 125)                                   # the pen stroke only
    t.check(not row_visible(t), "a selection without shapes shows no row")
    t.key("Delete")                                          # proves the stroke was selected
    d = saved(t)
    t.check(len(d.strokes) == 0 and len(d.shapes) == 1, "the stroke was the selection (Delete removed it)",
            f"strokes={len(d.strokes)} shapes={len(d.shapes)}")


@scenario("shapestyle.edit_closed_shape", "shapestyle")
def edit_closed_shape(t: T) -> None:
    t.start()
    draw_shape(t, "r", RECT_PTS)
    select_object(t, 400, 200)
    before = only_shape(t, saved(t))
    select_object(t, 400, 200)
    t.check(row_visible(t), "the rectangle is selected and the row is shown")

    pick_swatch(t, CLOSED, "stroke", "red")
    pick_swatch(t, CLOSED, "fill", "blue")
    press(t, CLOSED, "width_l")
    press(t, CLOSED, "dashed")
    press(t, CLOSED, "sharp")
    set_opacity(t, CLOSED, 50)
    t.snap("edited")
    s = only_shape(t, saved(t))
    if not s or not before:
        return
    t.check(s.color.lower() == "#ff0000ff", "Stroke: red", s.color)
    t.check(s.fill is not None and s.fill.lower().endswith("80"), "Fill: a palette colour at the fill opacity (50 %)",
            str(s.fill))
    t.check(abs(s.width - SHAPE_L) < 0.01, "Width: L", str(s.width))
    t.check(s.attrs.get("style") == "dash", "Line style: dashed", str(s.attrs.get("style")))
    t.check(s.attrs.get("corners") == "sharp", "Corners: sharp", str(s.attrs.get("corners")))
    t.check(s.attrs.get("opacity") == "0.5", "Opacity: 50 %", str(s.attrs.get("opacity")))

    # One Ctrl+Z per change, newest first
    steps = [("opacity", lambda x: "opacity" not in x.attrs),
             ("corners", lambda x: x.attrs.get("corners") == "round"),
             ("line style", lambda x: "style" not in x.attrs),
             ("width", lambda x: abs(x.width - before.width) < 0.01),
             ("fill", lambda x: x.fill is None),
             ("stroke colour", lambda x: x.color.lower() == before.color.lower())]
    for what, restored in steps:
        u = only_shape(t, undo(t))
        t.check(u is not None and restored(u), f"one Ctrl+Z restores the {what}", str(u.attrs if u else None))


@scenario("shapestyle.edit_arrow_heads", "shapestyle")
def edit_arrow_heads(t: T) -> None:
    t.start()
    draw_shape(t, "a", ARROW_PTS)
    select_object(t, 400, 390)
    t.check(row_visible(t), "the arrow is selected and the row is shown")
    t.check(len(separators(t.frame())) == len(LINEAR) - 1, "with the arrow's groups (Heads, no Fill or Corners)",
            str(separators(t.frame())))
    pick_head(t, "start", "dot")
    t.snap("start-dot")
    pick_head(t, "end", "triangle")
    t.snap("end-triangle")
    s = only_shape(t, saved(t))
    t.check(s is not None and s.attrs.get("heads") == "dot triangle", "heads=\"dot triangle\" is saved",
            str(s.attrs if s else None))


@scenario("shapestyle.mixed_selection", "shapestyle")
def mixed_selection(t: T) -> None:
    t.start()
    t.draw([(600, 100), (700, 150)], step=5)                 # a black pen stroke
    draw_shape(t, "r", RECT_PTS)
    draw_shape(t, "a", ARROW_PTS)
    t.select_tool("rect")
    relocate(t)
    t.drag([t.pt(250, 60), t.pt(760, 460)], step=10)
    t.park_pointer()
    relocate(t)
    t.check(row_visible(t), "a selection with shapes shows the row")
    t.snap("mixed")
    t.check(len(separators(t.frame())) == len(MIXED) - 1,
            "only the groups every shape has: no Fill, Corners or Heads", str(separators(t.frame())))
    pick_swatch(t, MIXED, "stroke", "red")
    d = saved(t)
    t.check(len(d.shapes) == 2 and all(s.color.lower() == "#ff0000ff" for s in d.shapes), "both shapes turn red",
            str([s.color for s in d.shapes]))
    t.check(len(d.strokes) == 1 and not d.strokes[0].color.lower().startswith("#ff0000"),
            "the pen stroke keeps its colour", str([s.color for s in d.strokes]))
    d = undo(t)
    t.check(len(d.shapes) == 2 and all(s.color.lower() != "#ff0000ff" for s in d.shapes),
            "one Ctrl+Z restores both shapes", str([s.color for s in d.shapes]))


@scenario("shapestyle.tool_defaults", "shapestyle")
def tool_defaults(t: T) -> None:
    t.start()
    t.draw([(150, 80), (300, 110)], step=5)                  # the pen's width before
    t.key("r")
    relocate(t)
    t.check(row_visible(t), "the Shape tool shows the row without a selection")
    set_opacity(t, TOOL_CLOSED, 50)
    press(t, TOOL_CLOSED, "width_s")
    t.park_pointer()
    t.snap("tool-settings")
    t.draw(RECT_PTS, step=5)
    t.key("p")
    relocate(t)
    t.draw([(150, 420), (300, 450)], step=5)
    d = saved(t)
    s = d.shapes[0] if d.shapes else None
    t.check(s is not None and s.attrs.get("opacity") == "0.5", "the new rectangle has opacity 0.5",
            str(s.attrs if s else None))
    t.check(s is not None and abs(s.width - SHAPE_S) < 0.01, "and the S width", str(s.width if s else None))
    t.check(len(d.strokes) == 2 and abs(d.strokes[0].width - d.strokes[1].width) < 0.01,
            "the pen keeps its width", str([x.width for x in d.strokes]))


@scenario("shapestyle.palette_still_works", "shapestyle")
def palette_still_works(t: T) -> None:
    t.start()
    draw_shape(t, "r", RECT_PTS)
    select_object(t, 400, 200)
    # The floating palette is centred on the canvas, which the row moved down: find its first (black) swatch
    img = t.frame()
    col = img[120:260, 30].astype(int).sum(axis=1)
    dark = np.nonzero(col < 120)[0]
    t.check(len(dark) > 0, "the floating palette is found", "")
    black_y = 120 + int(dark.mean()) if len(dark) else 0
    t.click(30, black_y + 40 * COLORS.index("red"))
    t.settle(timeout=2, quiet=0.2)
    t.park_pointer()
    relocate(t)
    bx, by = control(t, CLOSED, "stroke")
    t.snap("palette-red")
    dot = region(t.frame(), bx - 22, by - 9, bx, by + 9)
    t.check(count_color(dot, (255, 0, 0), tol=60) > 40, "the row's stroke dot shows the new colour",
            f"red px={count_color(dot, (255, 0, 0), tol=60)}")
    s = only_shape(t, saved(t))
    t.check(s is not None and s.color.lower() == "#ff0000ff", "the palette recolours the selected shape",
            str(s.color if s else None))


@scenario("shapestyle.opacity_drag_one_undo", "shapestyle")
def opacity_drag_one_undo(t: T) -> None:
    t.start()
    draw_shape(t, "r", RECT_PTS)
    select_object(t, 400, 200)
    bx, _ = open_popover(t, CLOSED, "opacity")
    y = SLIDER["opacity"][0]
    # Grab the knob at 100 % and drag it through 80, 60 and 40 % to 30 % in one gesture
    t.drag([(slider_x(bx, "opacity", p), y) for p in (100, 80, 60, 40, 30)], step=3, delay=0.02)
    t.snap("dragged")
    t.key("Escape")
    t.settle(timeout=2, quiet=0.2)
    t.park_pointer()
    s = only_shape(t, saved(t))
    t.check(s is not None and s.attrs.get("opacity") == "0.3", "the drag sets opacity 0.3",
            str(s.attrs if s else None))
    u = only_shape(t, undo(t))
    t.check(u is not None and "opacity" not in u.attrs, "one Ctrl+Z restores 100 %: the drag was one undo step",
            str(u.attrs if u else None))


@scenario("shapestyle.gallery_dark", "shapestyle")
def gallery_dark(t: T) -> None:
    """The row in the dark style: Shape tool, a rectangle, an arrow and a mixed selection."""
    t.start(settings=cast(AppSettings, {"themePresetName": "dark", "themeVariant": "forceDark"}))
    t.draw([(600, 100), (700, 150)], step=5)
    draw_shape(t, "r", RECT_PTS)
    t.park_pointer()
    t.check(row_visible(t), "Shape tool: the row is shown")
    t.snap("dark-tool")
    draw_shape(t, "a", ARROW_PTS)
    select_object(t, 400, 200)
    t.check(len(separators(t.frame())) == len(CLOSED) - 1, "rectangle: its groups", str(separators(t.frame())))
    t.snap("dark-rectangle")
    click_ink(t, 400, 390)
    t.check(len(separators(t.frame())) == len(LINEAR) - 1, "arrow: its groups", str(separators(t.frame())))
    t.snap("dark-arrow")
    open_popover(t, LINEAR, "end")
    t.snap("dark-heads-popover")
    t.key("Escape")
    t.settle(timeout=2, quiet=0.2)
    t.select_tool("rect")
    relocate(t)
    t.drag([t.pt(250, 60), t.pt(760, 460)], step=10)
    t.park_pointer()
    relocate(t)
    t.check(len(separators(t.frame())) == len(MIXED) - 1, "mixed: the common groups", str(separators(t.frame())))
    t.snap("dark-mixed")
    open_popover(t, MIXED, "stroke")
    t.snap("dark-stroke-popover")
