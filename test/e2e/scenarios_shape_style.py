"""The contextual style row under the header bar (StyleBar): it appears for selected shapes and for the Shape tool,
edits them with one undo step per change, and leaves the pen and non-shape elements alone.

The row is centred, so where a control is depends on the visible groups. The scenarios find the 1 px separators
between the groups on screen and click at fixed offsets from them (every group has a constant width: the value labels
and pictures take the same space whatever they show). The page keeps its screen position when the row appears
(shapestyle.no_page_jump checks it); the scenarios still locate it again after each change, which costs little and
keeps a regression there from failing every scenario at once.
"""
from collections.abc import Callable, Sequence
from typing import cast

import numpy as np

from e2elib import (COLORS, AppSettings, Doc, Frame, Point, ShapeItem, StrokeSpec, T, count_color, frame_diff, region,
                    scenario)

ROW_Y = 75                   # centre line of the row's controls (the row spans y 54..95, under the header bar)
SEP_BAND = (66, 78)          # the group separators cross this band

# x offset of each control from the separator left of its group (the first group: from the separator right of it)
OFFSETS: dict[str, int] = {
    "stroke": -28, "fill": 70,
    "width_very_fine": 58, "width_fine": 81, "width_medium": 104, "width_thick": 127, "width_very_thick": 150,
    "solid": 20, "dashed": 47, "dashdot": 74, "dotted": 101, "sharp": 20, "round": 47,
    "draw_default": 20, "draw_coord": 47, "draw_spline": 74, "draw_recognizer": 101,
    "path_sharp": 20, "path_curved": 47,
    "start": 76, "end": 139, "tool_head": 76,
    "text_size_dec": 52, "text_size": 100, "text_size_inc": 150,
    "align_left": 20, "align_center": 47, "align_right": 74,
    "text_color": 28, "text_color_linear": 28,
    "opacity": 93, "align": 30, "front": 20, "back": 101,
}
CONTROL_GROUP: dict[str, str] = {
    "stroke": "stroke", "fill": "fill",
    "width_very_fine": "width", "width_fine": "width", "width_medium": "width", "width_thick": "width",
    "width_very_thick": "width",
    "solid": "lineStyle", "dashed": "lineStyle", "dashdot": "lineStyle", "dotted": "lineStyle", "sharp": "corners",
    "round": "corners",
    "draw_default": "drawingMode", "draw_coord": "drawingMode", "draw_spline": "drawingMode",
    "draw_recognizer": "drawingMode",
    "path_sharp": "path", "path_curved": "path",
    "start": "heads", "end": "heads", "tool_head": "heads",
    "text_size_dec": "font", "text_size": "font", "text_size_inc": "font",
    "align_left": "textAlign", "align_center": "textAlign", "align_right": "textAlign",
    "text_color": "textColor", "text_color_linear": "textColor",
    "opacity": "opacity", "align": "align", "front": "order", "back": "order",
}

# The visible groups per context
CLOSED = ("stroke", "fill", "width", "lineStyle", "corners", "opacity", "link", "align", "order")
LINEAR = ("stroke", "width", "lineStyle", "path", "heads", "opacity", "link", "align", "order")
CLOSED_LABELLED = ("stroke", "fill", "width", "lineStyle", "corners", "font", "textColor", "textAlign", "opacity",
                   "link", "align", "order")
LINEAR_LABELLED = ("stroke", "width", "lineStyle", "path", "heads", "font", "textColor", "opacity", "link", "align", "order")
MIXED = ("stroke", "width", "lineStyle", "link", "align", "order")
PEN_TOOL = ("stroke", "fill", "width", "lineStyle", "drawingMode")
HIGHLIGHTER_TOOL = ("stroke", "fill", "width", "drawingMode")
ERASER_TOOL = ("eraserMode", "width")
STROKE_SELECTED = ("stroke", "fill", "width", "lineStyle", "link", "align", "order")
TOOL_CLOSED = ("stroke", "fill", "width", "lineStyle", "corners", "opacity")
TOOL_LINEAR = ("stroke", "width", "lineStyle", "path", "heads", "opacity")
TOOL_PLAIN_LINE = ("stroke", "width", "lineStyle", "path", "opacity")

# Popover geometry, relative to the centre of the control that opened it
SWATCH_DX0, SWATCH_DX, SWATCH_COLS = {"stroke": -84, "fill": -84}, 42, 5
SWATCH_Y0, SWATCH_DY = {"stroke": 130, "fill": 130}, 42
SLIDER = {"opacity": (141, -89, 90), "fill": (338, -108, 108)}    # y, x of 0 %, x of 100 %
HEAD_Y0, HEAD_DY = 127, 34
HEADS = ("none", "arrow", "triangle", "dot", "bar")

# Shape tool thickness at the very fine, fine, medium, thick and very thick sizes
SHAPE_VF, SHAPE_S, SHAPE_M, SHAPE_L, SHAPE_VT = 0.42, 0.85, 1.41, 2.26, 5.67


# ----------------------------------------------------------------------------------------------------------------
# Locating the row
# ----------------------------------------------------------------------------------------------------------------
def separators(img: Frame) -> list[int]:
    """x of the 1 px separators between the row's groups (none while the row is hidden)."""
    bg = img[55, img.shape[1] // 2].astype(int)
    d = np.abs(img[SEP_BAND[0] : SEP_BAND[1]].astype(int) - bg).sum(axis=2)
    return [x for x in range(1, img.shape[1] - 1)
            if d[:, x].min() > 15 and d[:, x].max() - d[:, x].min() < 12 and d[:, x - 1].max() < 6
            and d[:, x + 1].max() < 6]


def row_visible(t: T) -> bool:
    """The floating centered StyleBar tab is shown under the header bar with its bottom border/shadow."""
    img = t.settle(timeout=2, quiet=0.2)
    cx = img.shape[1] // 2
    header = img[20, 3].astype(int)
    tab_top = img[55, cx].astype(int)
    below_top = img[92, cx].astype(int)
    below_shadow = img[93, cx].astype(int)
    # --window-bg-color matches the flat Libadwaita top bar (#fafafb / #222226); the 1px shadow hairline sits at y=93.
    return bool(np.abs(header - tab_top).sum() < 60 and np.abs(below_top - below_shadow).sum() > 20)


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
    """Find the page again (after the row or the window changed)."""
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
    t.check(row_visible(t), "the pen shows the contextual style bar at start")
    t.check(len(separators(t.frame())) == len(PEN_TOOL) - 1,
            "pen shows Stroke/Fill/Width/LineStyle/DrawingMode groups", str(separators(t.frame())))
    t.draw([(600, 100), (700, 150)], step=5)                 # a pen stroke for later
    t.tool("highlighter")
    t.check(row_visible(t), "the highlighter shows the row")
    t.check(len(separators(t.frame())) == len(HIGHLIGHTER_TOOL) - 1,
            "highlighter shows Stroke/Fill/Width/DrawingMode groups", str(separators(t.frame())))
    t.tool("eraser")
    t.check(row_visible(t), "the eraser shows the row")
    t.check(len(separators(t.frame())) == len(ERASER_TOOL) - 1,
            "eraser shows EraserMode/Width groups", str(separators(t.frame())))
    t.tool("text")
    t.check(row_visible(t), "the text tool shows the row")
    draw_shape(t, "r", RECT_PTS)
    t.check(row_visible(t), "the Shape tool shows the row")
    t.snap("shape-tool")
    t.tool("select")                                         # Smart Select (empty selection)
    t.check(not row_visible(t), "Smart Select with nothing selected hides the row")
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
    t.check(row_visible(t), "selecting a pen stroke shows the row")
    t.check(len(separators(t.frame())) == len(STROKE_SELECTED) - 1,
            "with Stroke/Fill/Width/LineStyle/Order groups", str(separators(t.frame())))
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
    press(t, CLOSED, "width_very_thick")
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
    t.check(abs(s.width - SHAPE_VT) < 0.01, "Width: the very thick circle", str(s.width))
    t.check(s.attrs.get("style") == "dash", "Line style: dashed", str(s.attrs.get("style")))
    t.check(s.attrs.get("corners") == "sharp", "Corners: sharp", str(s.attrs.get("corners")))
    t.check(s.attrs.get("opacity") == "0.5", "Opacity: 50 %", str(s.attrs.get("opacity")))

    # One Ctrl+Z per change, newest first
    steps: list[tuple[str, Callable[[ShapeItem], bool]]] = [
        ("opacity", lambda x: "opacity" not in x.attrs),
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
            "only the common groups: Stroke, Width, LineStyle, Order", str(separators(t.frame())))
    pick_swatch(t, MIXED, "stroke", "red")
    d = saved(t)
    t.check(len(d.shapes) == 2 and all(s.color.lower() == "#ff0000ff" for s in d.shapes), "both shapes turn red",
            str([s.color for s in d.shapes]))
    t.check(len(d.strokes) == 1 and d.strokes[0].color.lower().startswith("#ff0000"),
            "the pen stroke turns red too", str([s.color for s in d.strokes]))
    d = undo(t)
    t.check(len(d.shapes) == 2 and all(s.color.lower() != "#ff0000ff" for s in d.shapes),
            "one Ctrl+Z restores both shapes", str([s.color for s in d.shapes]))
    t.check(len(d.strokes) == 1 and not d.strokes[0].color.lower().startswith("#ff0000"),
            "and restores the pen stroke colour", str([s.color for s in d.strokes]))


@scenario("shapestyle.tool_defaults", "shapestyle")
def tool_defaults(t: T) -> None:
    t.start()
    t.draw([(150, 80), (300, 110)], step=5)                  # the pen's width before
    t.key("r")
    relocate(t)
    t.check(row_visible(t), "the Shape tool shows the row without a selection")
    set_opacity(t, TOOL_CLOSED, 50)
    press(t, TOOL_CLOSED, "width_fine")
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
    t.check(s is not None and abs(s.width - SHAPE_S) < 0.01, "and the width of the fine circle",
            str(s.width if s else None))
    t.check(len(d.strokes) == 2 and abs(d.strokes[0].width - d.strokes[1].width) < 0.01,
            "the pen keeps its width", str([x.width for x in d.strokes]))


@scenario("shapestyle.tool_head", "shapestyle")
def tool_head(t: T) -> None:
    """No selection, the Shape tool on Arrow: the row's single Head control sets the head of the next arrow."""
    t.start()
    t.key("a")
    relocate(t)
    t.check(row_visible(t), "the Shape tool (Arrow) shows the row without a selection")
    t.check(len(separators(t.frame())) == len(TOOL_LINEAR) - 1, "with the arrow's tool groups (Heads, no Order)",
            str(separators(t.frame())))
    bx, _ = open_popover(t, TOOL_LINEAR, "tool_head")
    t.snap("tool-head-popover")
    # The tool has one head style: the list holds the four heads, without None
    t.click(bx, HEAD_Y0 + HEAD_DY * (HEADS.index("triangle") - 1))
    t.settle(timeout=2, quiet=0.2)
    t.park_pointer()
    t.snap("tool-head-triangle")
    relocate(t)
    t.draw(ARROW_PTS, step=5)
    s = only_shape(t, saved(t))
    t.check(s is not None and s.attrs.get("heads") == "none triangle", "the new arrow has heads=\"none triangle\"",
            str(s.attrs if s else None))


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


# ----------------------------------------------------------------------------------------------------------------
# The Text group (labelled shapes)
# ----------------------------------------------------------------------------------------------------------------
# Popovers of the Text group, relative to the centre of the control that opened them
SIZE_DX0, SIZE_DX, SIZE_COLS = -75, 50, 4
SIZE_Y0, SIZE_DY = 128, 36
FONT_STEPS = (6, 8, 9, 10, 11, 12, 14, 16, 18, 20, 24, 28, 32, 36, 48, 72)
RED = "#ff0000ff"


def label_shape(t: T, x: float, y: float, text: str = "Hi") -> None:
    """Double-click the shape's centre with Smart Select and type its label."""
    t.tool("select")
    t.park_pointer()
    relocate(t)
    t.click(*t.pt(x, y), count=2)
    t.settle(timeout=2, quiet=0.25)
    t.type(text)
    t.settle(timeout=2, quiet=0.25)
    t.key("Escape")
    t.settle(timeout=2, quiet=0.25)


def pick_text_swatch(t: T, groups: Sequence[str], color: str, button: str = "text_color") -> None:
    bx, _ = open_popover(t, groups, button)
    i = COLORS.index(color)
    # The same popover as Stroke's
    x0, y0 = SWATCH_DX0["stroke"], SWATCH_Y0["stroke"]
    t.click(bx + x0 + SWATCH_DX * (i % SWATCH_COLS), y0 + SWATCH_DY * (i // SWATCH_COLS))
    t.settle(timeout=2, quiet=0.2)
    t.park_pointer()


def pick_text_size(t: T, groups: Sequence[str], size: int) -> None:
    bx, _ = open_popover(t, groups, "text_size")
    i = FONT_STEPS.index(size)
    t.click(bx + SIZE_DX0 + SIZE_DX * (i % SIZE_COLS), SIZE_Y0 + SIZE_DY * (i // SIZE_COLS))
    t.settle(timeout=2, quiet=0.2)
    t.park_pointer()


@scenario("shapestyle.label_size_and_colour", "shapestyle")
def label_size_and_colour(t: T) -> None:
    """A labelled rectangle shows the Text group between Corners and Opacity. The size menu, the alignment toggles
    and the colour popover edit the label (not the stroke), a size that does not fit grows the box, and each edit is
    one Ctrl+Z."""
    t.start()
    draw_shape(t, "r", [(300, 200), (440, 230)])
    label_shape(t, 370, 215)
    before = only_shape(t, saved(t))
    if not before:
        return
    t.check(before.label == "Hi", "the rectangle has a label", str(before.label))
    select_object(t, 370, 200)
    t.check(row_visible(t), "the rectangle is selected and the row is shown")
    t.check(len(separators(t.frame())) == len(CLOSED_LABELLED) - 1, "with the Text group between Corners and Opacity",
            str(separators(t.frame())))
    t.snap("text-group")

    open_popover(t, CLOSED_LABELLED, "text_color")
    t.snap("text-colour-popover")
    t.key("Escape")
    t.settle(timeout=2, quiet=0.2)
    open_popover(t, CLOSED_LABELLED, "text_size")
    t.snap("text-size-popover")
    t.key("Escape")
    t.settle(timeout=2, quiet=0.2)

    # Colour: the label turns red, the stroke stays
    pick_text_swatch(t, CLOSED_LABELLED, "red")
    s = only_shape(t, saved(t))
    if not s:
        return
    t.check(s.label_attrs.get("color", "").lower() == RED, "Text colour: the label is red", str(s.label_attrs))
    t.check(s.color.lower() == before.color.lower(), "... and the stroke colour is unchanged",
            f"{before.color} -> {s.color}")
    t.check(s.label == "Hi" and abs(s.h - before.h) < 0.01, "... the box is unchanged", f"h {before.h} -> {s.h}")

    # Size: 36 pt does not fit the 30 pt box, which grows about its centre
    select_object(t, 370, 200)
    pick_text_size(t, CLOSED_LABELLED, 36)
    s = only_shape(t, saved(t))
    if not s:
        return
    t.check(s.label_attrs.get("size") in ("36", "36.0"), "Text size: 36", str(s.label_attrs))
    t.check(s.h > before.h + 10, "the box grew to fit the label", f"h {before.h} -> {s.h}")
    t.check(abs(s.y - before.y) < 0.5, "... about its centre", f"y {before.y} -> {s.y}")
    grown = s

    # One Ctrl+Z puts back the size and the frame
    u = only_shape(t, undo(t))
    t.check(u is not None and u.label_attrs.get("size") in ("12", "12.0") and abs(u.h - before.h) < 0.01,
            "one Ctrl+Z restores the size and the box height", str(u and (u.label_attrs, u.h)))
    t.combo("ctrl+shift+z")
    t.settle(timeout=2, quiet=0.2)
    r = only_shape(t, saved(t))
    t.check(r is not None and abs(r.h - grown.h) < 0.01 and r.label_attrs.get("size") in ("36", "36.0"),
            "Ctrl+Shift+Z brings both back", str(r and (r.label_attrs, r.h)))

    # Alignment (the box is taller now)
    select_object(t, 370, grown.y - grown.h / 2)
    press(t, CLOSED_LABELLED, "align_left")
    s = only_shape(t, saved(t))
    t.check(s is not None and s.label_attrs.get("align") == "left", "Text alignment: left",
            str(s and s.label_attrs))
    u = only_shape(t, undo(t))
    t.check(u is not None and "align" not in u.label_attrs, "one Ctrl+Z restores the centred label",
            str(u and u.label_attrs))


@scenario("shapestyle.label_text_on_arrow", "shapestyle")
def label_text_on_arrow(t: T) -> None:
    """A labelled arrow has the Text group too, with the size and the colour (no alignment: its label is always
    centred). The colour changes the label, not the arrow."""
    t.start()
    draw_shape(t, "a", ARROW_PTS)
    label_shape(t, 400, 390, "go")
    before = only_shape(t, saved(t))
    if not before:
        return
    select_object(t, 400, 390)
    t.check(row_visible(t), "the arrow is selected and the row is shown")
    t.check(len(separators(t.frame())) == len(LINEAR_LABELLED) - 1, "with the Text group after Heads",
            str(separators(t.frame())))
    t.snap("arrow-text-group")
    pick_text_size(t, LINEAR_LABELLED, 24)
    s = only_shape(t, saved(t))
    t.check(s is not None and s.label == "go" and s.label_attrs.get("size") in ("24", "24.0"), "Text size: 24",
            str(s and s.label_attrs))
    t.check(s is not None and "align" not in s.label_attrs, "the label stays centred", str(s and s.label_attrs))

    select_object(t, 400, 390)
    pick_text_swatch(t, LINEAR_LABELLED, "red", "text_color_linear")
    s = only_shape(t, saved(t))
    t.check(s is not None and s.label_attrs.get("color", "").lower() == RED, "Text colour: the label is red",
            str(s and s.label_attrs))
    t.check(s is not None and s.color.lower() == before.color.lower(), "... and the arrow's colour is unchanged",
            f"{before.color} -> {s and s.color}")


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
    open_popover(t, CLOSED, "fill")
    t.snap("dark-fill-popover")
    t.key("Escape")
    t.settle(timeout=2, quiet=0.2)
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


# ----------------------------------------------------------------------------------------------------------------
# Narrow windows and the page position
# ----------------------------------------------------------------------------------------------------------------
MORE_DX = 26                 # the "⋯" button: x offset from the separator left of it
# The "⋯" menu lists the groups that do not fit, one row each: y of the first row and the step between rows (rows of
# groups that fit or do not apply take no space)
MENU_Y0, MENU_DY = 124, 34


def marker_y(t: T) -> float | None:
    """Mean screen y of the blue marker stroke in the canvas, or None when it is not on screen."""
    img = t.settle(timeout=2, quiet=0.25)
    band = img[100:690, 60:1200].astype(int)
    blue = (band[..., 2] > 200) & (band[..., 0] < 60) & (band[..., 1] < 60)
    ys = blue.nonzero()[0]
    return float(ys.mean()) + 100 if len(ys) > 50 else None


@scenario("shapestyle.overflow_narrow", "shapestyle")
def overflow_narrow(t: T) -> None:
    """In a narrow window the row keeps its first groups and moves the rest into "⋯", whose controls still edit the
    shape. (At 1024 px every group of a rectangle fits: the row is about 945 px wide.)"""
    t.start(width=500, height=360)
    t.set_output_size(1024)
    relocate(t)
    draw_shape(t, "r", [(120, 100), (320, 220)])
    start = only_shape(t, saved(t))                          # where the rectangle is (saving ends a selection)
    select_object(t, 220, 100)
    t.check(row_visible(t), "the rectangle is selected and the row is shown")
    seps = separators(t.frame())
    t.snap("row-1024")
    t.check(len(seps) == len(CLOSED) - 1, "at 1024 px every group of a rectangle fits", str(seps))
    t.set_output_size(640)
    relocate(t)
    seps = separators(t.frame())
    t.snap("row-640")
    t.check(0 < len(seps) < len(CLOSED) - 1, "the row has fewer groups than a wide window, plus the \"⋯\" button",
            str(seps))
    if not seps:
        return
    more = seps[-1] + MORE_DX
    band = (more - 30, 104, more + 30, 116)
    before = region(t.frame(), *band).copy()
    t.click(more, ROW_Y)
    opened = t.wait_for(lambda: frame_diff(before, region(t.frame(), *band)) > 300, 5, what="menu")
    t.settle(timeout=2, quiet=0.25)
    t.park_pointer()
    t.snap("more-menu")
    t.check(opened, "\"⋯\" opens a menu")
    if not opened:
        return
    # The menu lists the groups that did not fit, in order, one row each
    hidden = CLOSED[len(seps):]
    t.check("opacity" in hidden and "order" in hidden, "Opacity and Order moved into the menu", str(hidden))
    if "opacity" not in hidden:
        return
    oy = MENU_Y0 + MENU_DY * hidden.index("opacity")
    ox = menu_control_x(t, more, oy)
    t.check(ox is not None, "the menu's Opacity control is found", str(ox))
    if ox is None:
        return
    t.click(ox, oy)
    t.settle(timeout=2, quiet=0.3)
    t.snap("menu-opacity")
    # The slider has the keyboard: 100 % -> 50 % in five steps of 10, each its own edit; the shape stays where it is
    for _ in range(5):
        t.key("Left")
        t.settle(timeout=2, quiet=0.15)
    t.key("Escape")
    t.settle(timeout=2, quiet=0.2)
    t.key("Escape")
    t.settle(timeout=2, quiet=0.2)
    t.park_pointer()
    s = only_shape(t, saved(t))
    t.check(s is not None and s.attrs.get("opacity") == "0.5", "five Left keys on the menu's Opacity set opacity 0.5",
            str(s.attrs if s else None))
    if s and start:
        t.check((s.attrs.get("x"), s.attrs.get("y")) == (start.attrs.get("x"), start.attrs.get("y")),
                "the arrow keys stayed on the slider: the shape did not move",
                f"{start.attrs.get('x')},{start.attrs.get('y')} -> {s.attrs.get('x')},{s.attrs.get('y')}")
    u = only_shape(t, undo(t))
    t.check(u is not None and u.attrs.get("opacity") == "0.6", "each key was its own edit: one Ctrl+Z gives 0.6",
            str(u.attrs if u else None))


def menu_control_x(t: T, more_x: int, y: int) -> int | None:
    """x of the control in the menu row at y: its dark text, right of the row's dim title."""
    img = t.frame()
    x0 = max(0, more_x - 250)
    band = img[y - 7 : y + 8, x0:].astype(int)
    dark = (band.max(axis=2) < 100).any(axis=0).nonzero()[0]
    return int(dark.mean()) + x0 if len(dark) > 10 else None


@scenario("shapestyle.no_page_jump", "shapestyle")
def no_page_jump(t: T) -> None:
    """Showing and hiding the row leaves the page where it is on screen."""
    marker: StrokeSpec = {"page": 1, "color": "#0000ffff", "width": 6, "pts": [(150, 150), (350, 150)]}
    t.start(pages=3, strokes=[marker])
    t.scroll(dy=5)
    t.settle()
    y0 = marker_y(t)
    t.check(y0 is not None and 200 < y0 < 500, "page 2's marker is on screen, away from the edges", str(y0))
    if y0 is None:
        return

    def same(what: str) -> None:
        y = marker_y(t)
        t.check(y is not None and abs(y - y0) <= 1, f"{what}: the marker stays at y {y0:.1f}", str(y))

    t.tool("select")
    t.check(not row_visible(t), "Smart Select with nothing selected hides the row")
    same("hidden (Smart Select)")
    t.key("r")
    t.check(row_visible(t), "the Shape tool shows the row")
    t.snap("row-shown")
    same("shown (Shape)")
    x0 = 300
    t.drag([(x0, int(y0) + 60), (x0 + 200, int(y0) + 160)], step=5)
    t.park_pointer()
    t.key("p")
    t.check(row_visible(t), "the pen keeps the row shown")
    same("shown (Pen)")
    t.tool("eraser")
    t.check(row_visible(t), "the eraser keeps the row shown")
    same("shown (Eraser)")
    t.tool("text")
    t.check(row_visible(t), "the text tool keeps the row shown")
    same("shown (Text)")
    t.select_tool("object")
    t.check(not row_visible(t), "Select Object with nothing selected hides the row")
    same("hidden (Select Object)")
    t.click(x0 + 100, int(y0) + 60)
    t.settle(timeout=2, quiet=0.2)
    t.park_pointer()
    t.check(row_visible(t), "selecting the rectangle on page 2 shows the row")
    same("shape selected")
    t.click(x0 + 100, int(y0) + 200)
    t.settle(timeout=2, quiet=0.2)
    t.park_pointer()
    t.check(not row_visible(t), "clicking empty space hides the row")
    same("deselected")


def more_dots_x(t: T) -> int:
    """x of the "⋯" button, the last control of the row: its rightmost grey dot inside the centered StyleBar tab
    (a focus ring may hide the separator left of it)."""
    img = t.frame()
    cx = img.shape[1] // 2
    top = img[55].astype(int)
    bg = top[cx]
    # Expand from cx to stay strictly within the contiguous StyleBar tab and away from its side borders/shadows.
    left = cx
    while left > 0 and np.abs(top[left - 1] - bg).sum() < 30:
        left -= 1
    right = cx
    while right + 1 < img.shape[1] and np.abs(top[right + 1] - bg).sum() < 30:
        right += 1
    x0 = min(cx, left + 8)
    x1 = max(cx, right - 8)
    band = img[ROW_Y - 2 : ROW_Y + 3, x0:x1].astype(int)
    grey = (band.max(axis=2) - band.min(axis=2) < 20) & (np.abs(band - bg).sum(axis=2) > 200)
    xs = grey.any(axis=0).nonzero()[0]
    return int(xs.max()) + x0 - 7 if len(xs) else 0


# The narrowest output of gallery_narrow. The window cannot get much narrower than the header bar's own minimum;
# with the five width circles the row's Stroke, Width and Line style groups plus the "⋯" button need about 405 px.
NARROWEST = 420


@scenario("shapestyle.gallery_narrow", "shapestyle")
def gallery_narrow(t: T) -> None:
    """The row and its "⋯" menu in narrow windows, light and dark: for looking at, with a few sanity checks."""
    for dark in (False, True):
        settings = cast(AppSettings, {"themePresetName": "dark", "themeVariant": "forceDark"}) if dark else None
        name = "dark" if dark else "light"
        t.start(width=300, height=300, settings=settings)
        t.set_output_size(760)
        relocate(t)
        draw_shape(t, "a", [(60, 120), (240, 180)])
        select_object(t, 150, 150)
        t.check(row_visible(t), f"{name}: the arrow is selected and the row is shown")
        for width in (760, 640, 480, NARROWEST):
            t.set_output_size(width)
            relocate(t)
            seps = separators(t.frame())
            t.snap(f"{name}-arrow-{width}")
            if not seps or width == 760:
                continue
            t.park_pointer()
            more = more_dots_x(t)
            t.click(more, ROW_Y)
            t.settle(timeout=2, quiet=0.3)
            t.park_pointer()
            t.snap(f"{name}-arrow-{width}-menu")
            t.key("Escape")
            t.settle(timeout=2, quiet=0.2)
        t.check(row_visible(t), f"{name}: the row is still shown at {NARROWEST} px")
        t.kill_app()
        t.set_output_size(1280)
