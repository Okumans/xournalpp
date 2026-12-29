"""Live shapes: the Shape tool creates <shape> objects (rectangle, diamond, ellipse, line, arrow, double arrow), the
pen's shape recogniser turns rectangles into shapes, and the legacy export flattens them to strokes."""
import gzip
import math
import time
from collections.abc import Sequence
from pathlib import Path

from e2elib import STRIP_Y, Doc, Frame, Layout, ShapeItem, T, frame_diff, grid_snap, make_pdf, region, scenario


def near(a: float, b: float, tol: float) -> bool:
    return abs(a - b) <= tol


def shape_tool(t: T, kind: str) -> None:
    """Select the Shape tool with `kind`: bare keys R/O/A, or the Shape button's dropdown."""
    keys = {"rectangle": "r", "ellipse": "o", "arrow": "a"}
    if kind in keys:
        t.key(keys[kind])
        t.settle(timeout=2, quiet=0.12)
    else:
        t.dropdown("shape", kind)


def shape_case(t: T, kind: str, drag: Sequence[tuple[float, float]], mods: Sequence[str] = ()) -> Doc:
    t.start()
    shape_tool(t, kind)
    t.draw(drag, mods=mods, step=5)
    t.save()
    return t.doc()


def fmt(s: ShapeItem) -> str:
    if s.closed:
        return f"{s.kind} centre=({s.x:.0f},{s.y:.0f}) w={s.w:.0f} h={s.h:.0f}"
    return f"{s.kind} pts={[(round(x), round(y)) for x, y in s.pts]} heads={s.heads}"


def dark_pixels(t: T, x: float, y: float, r: int = 4) -> int:
    img = t.frame()
    mx, my = t.pt(x, y)
    patch = region(img, mx - r, my - r, mx + r, my + r)
    return int((patch.sum(axis=2) < 600).sum())


# --------------------------------------------------------------------------------------------------------------
@scenario("shape.rectangle_saved", "shapes")
def rectangle_saved(t: T) -> None:
    d = shape_case(t, "rectangle", [(300, 200), (500, 300)])
    t.snap("rectangle")
    t.check(len(d.shapes) == 1 and d.shapes[0].kind == "rectangle", "exactly one <shape kind=\"rectangle\"> saved",
            str([fmt(s) for s in d.shapes]))
    t.check(len(d.strokes) == 0, "no stroke saved", f"strokes={len(d.strokes)}")
    if d.shapes:
        s = d.shapes[0]
        x0, y0, x1, y1 = s.bbox
        (ex0, ey0), (ex1, ey1) = grid_snap((300, 200)), grid_snap((500, 300))
        t.check(near(x0, ex0, 4) and near(y0, ey0, 4) and near(x1, ex1, 4) and near(y1, ey1, 4),
                "the frame equals the drag corners, snapped to the grid (within 4pt)", fmt(s))
    t.check(dark_pixels(t, 400, 200) > 3, "the top edge of the rectangle is drawn on the canvas")
    t.check(dark_pixels(t, 400, 250) == 0, "the inside stays unfilled")


@scenario("shape.snaps_to_ruled_lines", "shapes")
def snaps_to_ruled_lines(t: T) -> None:
    """Ruled paper draws a line every 24 pt from 80 pt down, and the corners of a shape go onto those lines, not onto
    the grid of the settings (every 14.17 pt)."""
    path = t.fixture("ruled.xopp", width=800, height=480, bg="solid:#ffffffff:ruled")
    t.page_w = 800
    t.launch(path)
    t.park_pointer()
    t.settle()
    t.find_page()
    shape_tool(t, "rectangle")
    t.draw([(103, 203), (303, 297)], step=5)
    t.save()
    d = t.doc()
    t.check(len(d.shapes) == 1, "one shape saved", str([fmt(s) for s in d.shapes]))
    if d.shapes:
        x0, y0, x1, y1 = d.shapes[0].bbox
        t.check(near(y0, 80 + 5 * 24, 0.5) and near(y1, 80 + 9 * 24, 0.5), "top and bottom lie on ruled lines",
                fmt(d.shapes[0]))
        t.check(near(x0, 7 * 14.17, 0.5) and near(x1, 21 * 14.17, 0.5),
                "across, where the paper has no lines, the grid of the settings holds", fmt(d.shapes[0]))
    t.snap("on-the-lines")


@scenario("shape.rectangle_shift_square", "shapes")
def rectangle_shift_square(t: T) -> None:
    d = shape_case(t, "rectangle", [(250, 150), (500, 250)], mods=("shift",))
    t.check(len(d.shapes) == 1, "one shape saved", str([fmt(s) for s in d.shapes]))
    if d.shapes:
        s = d.shapes[0]
        t.check(near(s.w, s.h, 3) and near(s.w, 250, 4), "Shift constrains the rectangle to a square", fmt(s))
    t.snap("square")


@scenario("shape.ellipse", "shapes")
def ellipse(t: T) -> None:
    d = shape_case(t, "ellipse", [(250, 150), (500, 300)])
    t.check(len(d.shapes) == 1 and d.shapes[0].kind == "ellipse", "one ellipse shape saved",
            str([fmt(s) for s in d.shapes]))
    if d.shapes:
        s = d.shapes[0]
        (ex0, ey0), (ex1, ey1) = grid_snap((250, 150)), grid_snap((500, 300))
        t.check(near(s.x - s.w / 2, ex0, 4) and near(s.y - s.h / 2, ey0, 4) and near(s.x + s.w / 2, ex1, 4)
                and near(s.y + s.h / 2, ey1, 4), "the ellipse's frame matches the drag (grid-snapped)", fmt(s))
    t.snap("ellipse")


@scenario("shape.line", "shapes")
def line(t: T) -> None:
    d = shape_case(t, "line", [(250, 150), (500, 300)])
    t.check(len(d.shapes) == 1 and d.shapes[0].kind == "line", "one line shape saved", str([fmt(s) for s in d.shapes]))
    if d.shapes:
        s = d.shapes[0]
        t.check(len(s.pts) == 2, "the line has two points", fmt(s))
        t.check(s.heads == ("none", "none"), "a line has no heads", fmt(s))
        if len(s.pts) == 2:
            # rotation snapping (on by default) may nudge the release point onto a 15-degree step
            t.check(near(s.pts[0][0], 250, 3) and near(s.pts[0][1], 150, 3) and near(s.pts[1][0], 500, 8)
                    and near(s.pts[1][1], 300, 8), "the line starts at the press point and ends near the release point",
                    fmt(s))
    t.snap("line")


@scenario("shape.line_shift_15deg", "shapes")
def line_shift_15deg(t: T) -> None:
    # 17.7 degrees from the press: Shift snaps it to 15, not to 0 or 45
    d = shape_case(t, "line", [(250, 150), (500, 230)], mods=("shift",))
    t.check(len(d.shapes) == 1, "one line shape saved", str([fmt(s) for s in d.shapes]))
    if d.shapes and len(d.shapes[0].pts) == 2:
        (xa, ya), (xb, yb) = d.shapes[0].pts
        angle = math.degrees(math.atan2(yb - ya, xb - xa))
        t.check(near(angle, 15, 0.5), "Shift snaps the line to a multiple of 15 degrees (here 15)",
                f"angle={angle:.2f} pts={d.shapes[0].pts}")
    t.snap("line-shift")


@scenario("shape.arrow", "shapes")
def arrow(t: T) -> None:
    d = shape_case(t, "arrow", [(250, 150), (500, 300)])
    t.check(len(d.shapes) == 1 and d.shapes[0].kind == "arrow", "one arrow shape saved",
            str([fmt(s) for s in d.shapes]))
    if d.shapes and len(d.shapes[0].pts) == 2:
        s = d.shapes[0]
        t.check(s.heads == ("none", "arrow"), "the arrow has a head at its end only", fmt(s))
        t.check(near(s.pts[1][0], 500, 8) and near(s.pts[1][1], 300, 8), "the tip is at the release point", fmt(s))
    t.snap("arrow")


@scenario("shape.each_kind", "shapes")
def each_kind(t: T) -> None:
    t.start()
    kinds = ("diamond", "ellipse", "line", "arrow", "double_arrow")
    for i, kind in enumerate(kinds):
        shape_tool(t, kind)
        y = 60 + i * 80
        t.draw([(200, y), (420, y + 50)], step=5)
    t.snap("each-kind")
    t.save()
    d = t.doc()
    got = [(s.kind, s.heads if not s.closed else None) for s in d.shapes]
    want = [("diamond", None), ("ellipse", None), ("line", ("none", "none")), ("arrow", ("none", "arrow")),
            ("arrow", ("arrow", "arrow"))]
    t.check(got == want, "the saved kinds and heads match the chosen kinds", str(got))
    t.check(len(d.strokes) == 0, "no strokes", f"strokes={len(d.strokes)}")


@scenario("shape.five_in_a_row", "shapes")
def five_in_a_row(t: T) -> None:
    """Anti-goal guard: five boxes take five drags, the tool stays active after each one."""
    t.start()
    shape_tool(t, "rectangle")
    for i in range(5):
        x = 80 + i * 140
        t.draw([(x, 150), (x + 100, 260)], step=6)
    t.snap("five")
    t.save()
    d = t.doc()
    t.check(len(d.shapes) == 5 and all(s.kind == "rectangle" for s in d.shapes), "five drags give five rectangles",
            str([fmt(s) for s in d.shapes]))
    t.check(len(d.strokes) == 0, "and no strokes", f"strokes={len(d.strokes)}")


@scenario("shape.click_inserts_nothing", "shapes")
def click_inserts_nothing(t: T) -> None:
    t.start()
    t.draw([(200, 100), (500, 120)])           # a pen stroke: the last undo entry
    shape_tool(t, "rectangle")
    x, y = t.pt(400, 300)
    t.click(x, y)
    t.settle(timeout=2, quiet=0.15)
    t.combo("ctrl+z")                           # undoes the pen stroke if the click added nothing to undo
    t.settle(timeout=2, quiet=0.15)
    t.save()
    d = t.doc()
    t.check(len(d.shapes) == 0, "a click without a drag inserts no shape", str([fmt(s) for s in d.shapes]))
    t.check(len(d.strokes) == 0, "the click left the undo stack alone (Ctrl+Z undid the pen stroke)",
            f"strokes={len(d.strokes)}")


@scenario("shape.escape_cancels", "shapes")
def escape_cancels(t: T) -> None:
    """Esc during a shape drag cancels it without creating an object."""
    t.start()
    shape_tool(t, "rectangle")
    x, y = t.pt(250, 150)
    t.move(x, y)
    t.down()
    for i in range(1, 15):
        t.move(x + i * 12, y + i * 8)
        time.sleep(0.01)
    t.settle(timeout=1, quiet=0.1)
    t.snap("preview")
    t.key("Escape")
    t.up()
    t.settle()
    t.save()
    d = t.doc()
    t.check(len(d.shapes) == 0 and len(d.strokes) == 0, "Esc during a shape drag creates nothing",
            f"shapes={len(d.shapes)} strokes={len(d.strokes)}")


@scenario("shape.pen_unaffected", "shapes")
def pen_unaffected(t: T) -> None:
    t.start()
    t.draw([(150, 80), (300, 110), (450, 80)])
    shape_tool(t, "rectangle")
    t.color("red")                              # changes the Shape tool's colour only
    t.draw([(150, 180), (350, 280)], step=5)
    t.key("p")
    t.settle(timeout=2, quiet=0.12)
    t.draw([(150, 380), (300, 410), (450, 380)])
    t.save()
    d = t.doc()
    t.check(len(d.strokes) == 2 and all(s.tool == "pen" for s in d.strokes), "the pen draws <stroke>s",
            str([(s.tool, len(s.pts)) for s in d.strokes]))
    t.check(len(d.shapes) == 1, "the Shape tool draws one <shape>", str([fmt(s) for s in d.shapes]))
    if len(d.strokes) == 2 and d.shapes:
        a, b = d.strokes
        t.check(a.color == b.color, "the pen colour is unchanged by the Shape tool's colour", f"{a.color} {b.color}")
        t.check(d.shapes[0].color.lower() != a.color.lower(), "the shape has the Shape tool's own colour",
                f"shape={d.shapes[0].color} pen={a.color}")


from scenarios_shape_style import PEN_TOOL, press

@scenario("shape.recognizer_rectangle", "shapes")
def recognizer_rectangle(t: T) -> None:
    t.start()
    press(t, PEN_TOOL, "draw_recognizer")       # pen + shape recogniser
    t.draw([(250, 150), (450, 153), (452, 300), (248, 297), (251, 152)], step=3)
    t.snap("recognized")
    t.save()
    d = t.doc()
    t.check(len(d.shapes) == 1 and d.shapes[0].kind == "rectangle",
            "a rough rectangle drawn with the pen becomes one <shape kind=\"rectangle\">",
            str([fmt(s) for s in d.shapes]))
    t.check(len(d.strokes) == 0, "and no stroke", f"strokes={len(d.strokes)}")
    if d.shapes:
        s = d.shapes[0]
        t.check(near(s.w, 200, 10) and near(s.h, 148, 10), "the shape covers the drawn rectangle", fmt(s))


@scenario("shape.legacy_export", "shapes")
def legacy_export(t: T) -> None:
    t.start()
    shape_tool(t, "rectangle")
    t.key("f")                                  # fill on
    t.settle(timeout=2, quiet=0.12)
    t.draw([(150, 120), (350, 260)], step=5)
    shape_tool(t, "arrow")
    t.draw([(420, 150), (650, 300)], step=5)
    t.save()
    d = t.doc()
    t.check(len(d.shapes) == 2 and d.shapes[0].fill is not None, "a filled rectangle and an arrow are drawn",
            str([(fmt(s), s.fill) for s in d.shapes]))

    t.open_window("export as...")
    t.key("space")                              # Format row: open the list, pick the legacy format (5th)
    t.settle(timeout=2, quiet=0.3)
    for _ in range(4):
        t.key("Down")
    t.key("Return")
    t.settle(timeout=2, quiet=0.3)
    t.snap("export-legacy")
    t.key("Return")                             # Enter applies; the file chooser follows
    out = t.work / "legacy.xopp"
    t.choose_file(out)
    files = lambda: sorted(t.work.glob("legacy*.xopp"))
    t.check(bool(t.wait_for(lambda: bool(files()) and files()[0].stat().st_size > 100, 15)),
            "the legacy export writes a file")
    fs = files()
    if not fs:
        return
    raw = Path(fs[0]).read_bytes()
    try:
        raw = gzip.decompress(raw)
    except OSError:
        pass
    text = raw.decode("utf-8", "replace")
    t.check('fileversion="6"' in text, "the legacy file has fileversion=\"6\"", text[:200])
    t.check("<shape" not in text, "the legacy file has no <shape>")
    t.check(text.count("<stroke") >= 3, "shapes are flattened into >= 3 strokes", f"{text.count('<stroke')} strokes")


# --------------------------------------------------------------------------------------------------------------
# Toolbar: the SHAPE item and the trimmed DRAW combo
# --------------------------------------------------------------------------------------------------------------
def button_box(t: T, name: str) -> Frame:
    """The header strip button `name` as an image (its icon and its checked pill)."""
    x, y = t.layout.strip[name]
    return t.frame()[y - 17 : y + 18, x - 17 : x + 18]


@scenario("shape.toolbar_combo", "shapes")
def toolbar_combo(t: T) -> None:
    t.start()
    t.key("p")                                  # pen active: the Shape button is not checked
    t.settle(timeout=2, quiet=0.12)
    initial = button_box(t, "shape")
    t.snap("shape-button-initial")
    t.dropdown("shape", "diamond")              # Diamond from the Shape button's popover
    t.check(t.tool_active("shape"), "picking a kind from the popover checks the Shape button")
    t.draw([(300, 200), (500, 300)], step=5)
    t.key("p")                                  # leave the tool: the button keeps the diamond icon, unchecked
    t.settle(timeout=2, quiet=0.12)
    diamond = button_box(t, "shape")
    t.snap("shape-button-diamond")
    t.check(not t.tool_active("shape"), "P unchecks the Shape button")
    t.check(frame_diff(initial, diamond) > 20, "the Shape button shows the diamond icon after picking Diamond",
            f"diff={frame_diff(initial, diamond)}")
    t.command("double arrow")                   # Ctrl+K picks a kind: the icon follows
    t.key("p")
    t.settle(timeout=2, quiet=0.12)
    double = button_box(t, "shape")
    t.check(frame_diff(diamond, double) > 20, "the icon follows a kind picked from the command palette",
            f"diff={frame_diff(diamond, double)}")
    t.tb("shape")                               # the button itself selects the Shape tool with the current kind
    t.settle(timeout=2, quiet=0.12)
    t.draw([(300, 350), (500, 420)], step=5)
    t.save()
    d = t.doc()
    got = [(s.kind, s.heads if not s.closed else None) for s in d.shapes]
    t.check(got == [("diamond", None), ("arrow", ("arrow", "arrow"))],
            "the diamond and the double arrow (the button's current kind) were drawn", str(got))


@scenario("shape.draw_combo_trimmed", "shapes")
def draw_combo_trimmed(t: T) -> None:
    """In a custom layout that keeps the legacy DRAW combo, DRAW lists only coordinate system, spline and recogniser
    (no shape kinds any more)."""
    cfg = t.xdg / "config" / "xournalpp"
    cfg.mkdir(parents=True, exist_ok=True)
    (cfg / "toolbar.ini").write_text("[Mine]\nname=Mine\ntoolbarVersion=2\ntoolbarTop1=PEN,DRAW\n")
    strip = {"pen": (606, STRIP_Y), "draw": (642, STRIP_Y), "draw_dd": (672, STRIP_Y)}
    t.start(layout=Layout("Mine", strip))
    t.tb("draw_dd")
    t.settle(timeout=2, quiet=0.15)
    img = t.frame()
    t.snap("draw-popover", img)
    x, _ = t.layout.strip["draw_dd"]

    def ink(row: int) -> int:
        y = 83 + 30 * row                       # rows are 30 px apart, the first one at y=83
        band = region(img, x - 60, y - 8, x + 60, y + 8)
        return int((band.sum(axis=2) < 450).sum())

    t.check(all(ink(r) > 10 for r in range(3)), "DRAW lists three entries (coordinate system, spline, recogniser)",
            str([ink(r) for r in range(3)]))
    t.check(all(ink(r) == 0 for r in range(3, 8)), "DRAW lists no shape kinds any more",
            str([ink(r) for r in range(3, 8)]))


@scenario("shape.custom_layout_gets_shape", "shapes")
def custom_layout_gets_shape(t: T) -> None:
    """A custom layout from before the Shape tool (DRAW, no Shape item) gets the Shape button right before DRAW."""
    cfg = t.xdg / "config" / "xournalpp"
    cfg.mkdir(parents=True, exist_ok=True)
    (cfg / "toolbar.ini").write_text("[Mine]\nname=Mine\ntoolbarTop1=PEN,DRAW\n")
    strip = {"pen": (573, STRIP_Y), "shape": (609, STRIP_Y)}   # SHAPE was inserted before DRAW
    t.start(layout=Layout("Mine", strip))
    t.snap("custom-layout")
    t.key("o")                                  # the Shape tool picks the ellipse, then P leaves it
    t.key("p")
    t.settle(timeout=2, quiet=0.12)
    t.tb("shape")                               # the inserted SHAPE button selects the Shape tool: an ellipse
    t.settle(timeout=2, quiet=0.12)
    t.check(t.tool_active("shape"), "the Shape button the layout got is checked once clicked")
    t.draw([(300, 150), (500, 250)], step=5)
    t.save()
    got = [s.kind for s in t.doc().shapes]
    t.check(got == ["ellipse"], "the inserted Shape button draws", str(got))


@scenario("shape.old_item_id_is_a_shape_item", "shapes")
def old_item_id_is_a_shape_item(t: T) -> None:
    """In a layout from before the Shape tool, DRAW_RECTANGLE is the Rectangle item; it counts as a Shape item, so
    no Shape button is added."""
    cfg = t.xdg / "config" / "xournalpp"
    cfg.mkdir(parents=True, exist_ok=True)
    (cfg / "toolbar.ini").write_text("[Mine]\nname=Mine\ntoolbarTop1=PEN,DRAW,DRAW_RECTANGLE\n")
    strip = {"pen": (588, STRIP_Y), "draw": (624, STRIP_Y), "old_rect": (690, STRIP_Y)}
    t.start(layout=Layout("Mine", strip))
    t.tb("old_rect")
    t.settle(timeout=2, quiet=0.12)
    t.draw([(300, 300), (500, 400)], step=5)
    t.save()
    got = [s.kind for s in t.doc().shapes]
    t.check(got == ["rectangle"], "DRAW_RECTANGLE of the old layout is the Rectangle item", str(got))


# --------------------------------------------------------------------------------------------------------------
# Selecting shapes: a click hits the outline within 6 screen pixels; the empty inside of a hollow shape does nothing
# --------------------------------------------------------------------------------------------------------------
PDF_W, PDF_H = 612, 792
PDF_TEXT_Y = 80                                 # the line of "Highlight me please" (page coordinates)


def to_smart_select(t: T) -> None:
    """Switch to Smart Select (the style row of the Shape tool goes away) and find the page again."""
    t.tool("select")
    t.park_pointer()
    t.settle(timeout=2, quiet=0.2)
    t.find_page()


def saved_doc(t: T) -> Doc:
    t.save()
    t.find_page()
    return t.doc()


def click_then_delete(t: T, x: float, y: float) -> Doc:
    """Smart Select click at page point (x, y), Delete what got selected, and return the saved document."""
    t.click(*t.pt(x, y))
    t.settle(timeout=2, quiet=0.2)
    t.key("Delete")
    t.settle(timeout=2, quiet=0.2)
    return saved_doc(t)


@scenario("shape.click_hollow_center_does_nothing", "shapes")
def click_hollow_center_does_nothing(t: T) -> None:
    """The empty centre of a hollow rectangle selects nothing; a click 4 px off its edge selects it."""
    t.start()
    shape_tool(t, "rectangle")
    t.draw([(300, 200), (500, 300)], step=5)
    d = saved_doc(t)
    t.check(len(d.shapes) == 1, "one rectangle drawn", str([fmt(s) for s in d.shapes]))
    if not d.shapes:
        return
    x0, y0, x1, y1 = d.shapes[0].bbox
    to_smart_select(t)
    d = click_then_delete(t, (x0 + x1) / 2, (y0 + y1) / 2)
    t.check(len(d.shapes) == 1, "a click in the empty centre selects nothing (Delete keeps the rectangle)",
            str([fmt(s) for s in d.shapes]))
    d = click_then_delete(t, (x0 + x1) / 2, y0 - 4)
    t.check(len(d.shapes) == 0, "a click 4 px outside the edge selects the rectangle (Delete removed it)",
            str([fmt(s) for s in d.shapes]))


@scenario("shape.lasso_inside_hollow_rectangle_selects_content", "shapes")
def lasso_inside_hollow_rectangle(t: T) -> None:
    """Dragging inside a big hollow rectangle starts a lasso, which picks up the stroke inside and not the shape.

    Regression guard: it also passes without the wide tolerance. It keeps the hollow inside from ever counting as a
    hit on a press (Interior is not a click hit), so the press does not move the rectangle instead of lassoing."""
    t.start()
    shape_tool(t, "rectangle")
    t.draw([(200, 100), (600, 400)], step=5)
    t.key("p")
    t.settle(timeout=2, quiet=0.12)
    t.find_page()
    t.draw([(350, 250), (400, 280), (450, 250)])
    d = saved_doc(t)
    t.check(len(d.shapes) == 1 and len(d.strokes) == 1, "a rectangle and a stroke inside it",
            f"shapes={len(d.shapes)} strokes={len(d.strokes)}")
    to_smart_select(t)
    t.drag([t.pt(240, 140), t.pt(560, 360)], step=6)
    t.settle(timeout=2, quiet=0.2)
    t.snap("lasso-inside")
    t.key("Delete")
    t.settle(timeout=2, quiet=0.2)
    d = saved_doc(t)
    t.check(len(d.strokes) == 0 and len(d.shapes) == 1, "only the stroke was selected (Delete removed it)",
            f"shapes={len(d.shapes)} strokes={len(d.strokes)}")


@scenario("shape.click_thin_arrow", "shapes")
def click_thin_arrow(t: T) -> None:
    """A click 4 px off a thin arrow's body selects it."""
    t.start()
    shape_tool(t, "arrow")
    t.draw([(300, 360), (500, 360)], step=5)
    d = saved_doc(t)
    t.check(len(d.shapes) == 1 and not d.shapes[0].closed, "one arrow drawn", str([fmt(s) for s in d.shapes]))
    if not d.shapes:
        return
    pts = d.shapes[0].pts
    mid_x, mid_y = (pts[0][0] + pts[-1][0]) / 2, (pts[0][1] + pts[-1][1]) / 2
    to_smart_select(t)
    d = click_then_delete(t, mid_x, mid_y + 4)
    t.check(len(d.shapes) == 0, "a click 4 px off the arrow's body selects it (Delete removed it)",
            str([fmt(s) for s in d.shapes]))


@scenario("shape.stroke_beside_shape_wins", "shapes")
def stroke_beside_shape_wins(t: T) -> None:
    """A stroke lying 3 px inside a rectangle's edge is picked over the rectangle (in front of it) on a click on the
    stroke: the nearest hit wins, not the widest tolerance."""
    top = grid_snap((300, 200))[1]
    t.start()
    t.draw([(340, top + 3), (400, top + 3), (460, top + 3)])
    shape_tool(t, "rectangle")
    t.draw([(300, 200), (500, 300)], step=5)
    d = saved_doc(t)
    t.check(len(d.shapes) == 1 and len(d.strokes) == 1, "a stroke under a rectangle's top edge",
            f"shapes={len(d.shapes)} strokes={len(d.strokes)}")
    if not d.shapes:
        return
    t.check(near(d.shapes[0].bbox[1], top, 1), "the rectangle's top edge is where the stroke expects it",
            fmt(d.shapes[0]))
    to_smart_select(t)
    d = click_then_delete(t, 400, top + 3)
    t.check(len(d.strokes) == 0 and len(d.shapes) == 1, "the click selected the stroke, not the rectangle",
            f"shapes={len(d.shapes)} strokes={len(d.strokes)}")


@scenario("shape.click_stroke_on_filled_rectangle", "shapes")
def click_stroke_on_filled_rectangle(t: T) -> None:
    """A stroke lying under a filled rectangle: a click on the stroke selects the stroke (a fill-only hit ranks below
    a stroke hit), a click on the fill elsewhere selects the rectangle."""
    t.start()
    t.draw([(350, 250), (400, 270), (450, 250)])
    shape_tool(t, "rectangle")
    t.key("f")                                  # fill on
    t.settle(timeout=2, quiet=0.12)
    t.draw([(300, 200), (500, 300)], step=5)
    d = saved_doc(t)
    t.check(len(d.shapes) == 1 and d.shapes[0].fill is not None and len(d.strokes) == 1,
            "a stroke under a filled rectangle",
            f"shapes={[(fmt(s), s.fill) for s in d.shapes]} strokes={len(d.strokes)}")
    if not d.shapes or not d.strokes:
        return
    sx, sy = d.strokes[0].pts[1][0], d.strokes[0].pts[1][1]
    to_smart_select(t)
    d = click_then_delete(t, sx, sy)
    t.check(len(d.strokes) == 0 and len(d.shapes) == 1, "the click on the stroke selected the stroke",
            f"shapes={len(d.shapes)} strokes={len(d.strokes)}")
    d = click_then_delete(t, 330, 280)
    t.check(len(d.shapes) == 0, "a click on the fill selects the rectangle (Delete removed it)",
            str([fmt(s) for s in d.shapes]))


def pdf_text_page(t: T) -> None:
    pdf = t.work / "text.pdf"
    make_pdf(pdf, pages=1, texts=["Highlight me please"])
    t.start(width=PDF_W, height=PDF_H, pdf=pdf)
    time.sleep(1.0)                             # the PDF page renders and its text becomes searchable
    t.settle(timeout=8)
    # Hide the floating StyleBar overlay so find_page() sees the real top edge of the tall PDF page.
    t.tool("select")
    t.find_page()


@scenario("shape.pdf_highlight_next_to_highlight", "shapes")
def pdf_highlight_next_to_highlight(t: T) -> None:
    """The wide tolerance is for shapes only: pressing 3 px beside a highlighter stroke still starts a PDF text
    selection and leaves the stroke alone.

    Regression guard: it also passes without the shape tolerance. It keeps strokes on the tight ACTION_RADIUS (now
    CLASSIC_PICK_RADIUS), so nobody widens it for every element."""
    pdf_text_page(t)
    t.key("h")                                  # the highlighter
    t.settle(timeout=2, quiet=0.12)
    t.draw([(72, PDF_TEXT_Y), (110, PDF_TEXT_Y), (150, PDF_TEXT_Y)], step=5)
    d = saved_doc(t)
    hl = [s for s in d.strokes if s.tool == "highlighter"]
    t.check(len(hl) == 1, "one highlighter stroke over the first letters",
            str([(s.tool, len(s.pts)) for s in d.strokes]))
    if not hl:
        return
    before_bbox = hl[0].bbox
    edge = before_bbox[2] + hl[0].width / 2     # the stroke's right edge
    press = edge + 3
    t.check(press < 220, "the press is still on the word, not in the gap after it", f"x={press:.1f}")
    to_smart_select(t)
    before = t.frame()
    t.drag([t.pt(press, PDF_TEXT_Y), t.pt(press + 60, PDF_TEXT_Y), t.pt(290, PDF_TEXT_Y)], step=6)
    t.settle(timeout=3)
    time.sleep(0.4)
    after = t.settle()
    t.snap("pdf-selection-next-to-highlight")
    t.check(frame_diff(before, after) > 4000, "the drag selects PDF text (selection and floating toolbar shown)",
            f"diff={frame_diff(before, after)}")
    d = saved_doc(t)
    hl = [s for s in d.strokes if s.tool == "highlighter"]
    t.check(len(hl) == 1 and all(near(a, b, 0.5) for a, b in zip(hl[0].bbox, before_bbox)),
            "the highlighter stroke was not selected or moved", str([s.bbox for s in hl]))


@scenario("shape.pdf_text_inside_hollow_rectangle", "shapes")
def pdf_text_inside_hollow_rectangle(t: T) -> None:
    """A hollow rectangle drawn over PDF text: dragging on the text inside it selects the text, not the rectangle.

    Regression guard: it also passes without the shape tolerance. It keeps the hollow inside from ever counting as a
    hit on a press (Interior is not a click hit), so PDF text keeps priority there."""
    pdf_text_page(t)
    shape_tool(t, "rectangle")
    t.draw([(50, 130), (500, 55)], step=5)
    d = saved_doc(t)
    t.check(len(d.shapes) == 1, "one rectangle over the text", str([fmt(s) for s in d.shapes]))
    if not d.shapes:
        return
    before_bbox = d.shapes[0].bbox
    to_smart_select(t)
    before = t.frame()
    t.drag([t.pt(100, PDF_TEXT_Y), t.pt(200, PDF_TEXT_Y), t.pt(300, PDF_TEXT_Y)], step=6)
    t.settle(timeout=3)
    time.sleep(0.4)
    after = t.settle()
    t.snap("pdf-selection-in-rectangle")
    t.check(frame_diff(before, after) > 4000, "the drag selects PDF text (selection and floating toolbar shown)",
            f"diff={frame_diff(before, after)}")
    d = saved_doc(t)
    t.check(len(d.shapes) == 1 and all(near(a, b, 0.5) for a, b in zip(d.shapes[0].bbox, before_bbox)),
            "the rectangle was not selected or moved", str([fmt(s) for s in d.shapes]))


@scenario("shape.free_arrow_inside_container", "shapes")
def free_arrow_inside_container(t: T) -> None:
    """Drawing an arrow strictly inside a large container rectangle leaves both ends unbound."""
    t.start()
    shape_tool(t, "rectangle")
    t.draw([(100, 100), (450, 350)], step=5)
    shape_tool(t, "arrow")
    t.draw([(200, 200), (350, 250)], step=5)
    t.settle(timeout=2, quiet=0.2)
    t.snap("free-arrow-inside-box")
    d = saved_doc(t)
    arrows = [s for s in d.shapes if not s.closed]
    t.check(len(arrows) == 1, "one arrow drawn inside container", str([fmt(s) for s in d.shapes]))
    if arrows:
        a = arrows[0]
        t.check("start" not in a.attrs and "end" not in a.attrs,
                "arrow drawn inside large rectangle is completely unbound", str(a.attrs))


@scenario("shape.smart_select_hover_diagonal_arrow", "shapes")
def smart_select_hover_diagonal_arrow(t: T) -> None:
    """Hovering a diagonal arrow with Smart Select shows a path-hugging hover halo, not a giant AABB."""
    t.start()
    shape_tool(t, "arrow")
    t.draw([(150, 150), (420, 360)], step=5)
    d = saved_doc(t)
    t.check(len(d.shapes) == 1 and not d.shapes[0].closed, "diagonal arrow created", str([fmt(s) for s in d.shapes]))
    if not d.shapes:
        return
    pts = d.shapes[0].pts
    mx, my = (pts[0][0] + pts[-1][0]) / 2, (pts[0][1] + pts[-1][1]) / 2
    to_smart_select(t)
    t.move(*t.pt(mx, my))
    t.settle(timeout=2, quiet=0.2)
    t.snap("hover-diagonal-arrow")


@scenario("shape.bind_arrow_to_text_and_move", "shapes")
def bind_arrow_to_text_and_move(t: T) -> None:
    """An arrow bound from a closed shape to a standalone Text box highlights the text, follows it on move, and
    round-trips through .xopp with id= only on the bound <text>."""
    t.start()
    shape_tool(t, "rectangle")
    t.draw([(80, 140), (200, 220)], step=5)
    # Place a standalone text box to the right
    t.key("t")
    t.settle(timeout=2, quiet=0.12)
    t.click(*t.pt(350, 175))
    t.settle(timeout=2, quiet=0.12)
    t.type("Target")
    t.key("Escape")
    t.settle(timeout=2, quiet=0.2)

    d = saved_doc(t)
    rects = [s for s in d.shapes if s.closed]
    t.check(len(rects) == 1 and len(d.texts) == 1, "rectangle and standalone text created",
            f"shapes={len(d.shapes)} texts={len(d.texts)}")
    if not rects or not d.texts:
        return
    t.check("id" not in d.texts[0].attrs, "unbound <text> does not emit id=", str(d.texts[0].attrs))

    rx1 = rects[0].bbox[2]
    ry = (rects[0].bbox[1] + rects[0].bbox[3]) / 2
    tx, ty = d.texts[0].x + 20, d.texts[0].y + 8

    # Drag arrow from rectangle right border band to the text box, capturing mid-drag highlight
    shape_tool(t, "arrow")
    t.move(*t.pt(rx1 - 2, ry))
    t.down()
    t.settle(timeout=2, quiet=0.12)
    t.move(*t.pt(tx, ty))
    t.settle(timeout=2, quiet=0.2)
    t.snap("arrow-bind-text-hover")
    t.up()
    t.settle(timeout=2, quiet=0.2)

    d = saved_doc(t)
    arrows = [s for s in d.shapes if not s.closed]
    t.check(len(arrows) == 1 and len(d.texts) == 1, "arrow bound to shape and text",
            f"arrows={len(arrows)} texts={len(d.texts)}")
    if not arrows or not d.texts:
        return
    a = arrows[0]
    text_id = d.texts[0].attrs.get("id")
    t.check(a.attrs.get("start") == rects[0].id, "arrow start bound to rectangle", str(a.attrs))
    t.check(text_id is not None and a.attrs.get("end") == text_id,
            "arrow end bound to standalone text with emitted id=", f"arrow={a.attrs} text={d.texts[0].attrs}")

    old_end = a.pts[-1]
    # Move the text box down by 80 pt using Smart Select
    to_smart_select(t)
    t.drag([t.pt(tx, ty), t.pt(tx, ty + 80)], step=6)
    t.settle(timeout=2, quiet=0.2)
    d2 = saved_doc(t)
    arrows2 = [s for s in d2.shapes if not s.closed]
    t.check(len(arrows2) == 1 and arrows2[0].pts[-1][1] > old_end[1] + 40,
            "bound arrow followed moved standalone text box",
            f"old_end={old_end} new_end={arrows2[0].pts[-1] if arrows2 else None}")
