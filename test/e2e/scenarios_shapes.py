"""Live shapes: the Shape tool creates <shape> objects (rectangle, diamond, ellipse, line, arrow, double arrow), the
pen's shape recogniser turns rectangles into shapes, and the legacy export flattens them to strokes."""
import gzip
import time
from collections.abc import Sequence
from pathlib import Path

from e2elib import Doc, ShapeItem, T, grid_snap, region, scenario


def near(a: float, b: float, tol: float) -> bool:
    return abs(a - b) <= tol


def shape_tool(t: T, kind: str) -> None:
    """Select the Shape tool with `kind`: bare keys R/O/A, the shape dropdown, or the Ctrl+K command (diamond)."""
    keys = {"rectangle": "r", "ellipse": "o", "arrow": "a"}
    dropdown = {"line": "line", "double_arrow": "double_arrow"}
    if kind in keys:
        t.key(keys[kind])
        t.settle(timeout=2, quiet=0.12)
    elif kind in dropdown:
        t.dropdown("shape", dropdown[kind])
    else:
        t.command(kind)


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


@scenario("shape.line_shift_45deg", "shapes")
def line_shift_45deg(t: T) -> None:
    d = shape_case(t, "line", [(250, 150), (500, 230)], mods=("shift",))
    t.check(len(d.shapes) == 1, "one line shape saved", str([fmt(s) for s in d.shapes]))
    if d.shapes and len(d.shapes[0].pts) == 2:
        (xa, ya), (xb, yb) = d.shapes[0].pts
        dx, dy = abs(xb - xa), abs(yb - ya)
        t.check(near(dy, 0, 3) or near(dx, dy, 3) or near(dx, 0, 3),
                "Shift snaps the line to a multiple of 45 degrees", f"dx={dx:.0f} dy={dy:.0f}")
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


@scenario("shape.recognizer_rectangle", "shapes")
def recognizer_rectangle(t: T) -> None:
    t.start()
    t.dropdown("shape", "recognizer")           # pen + shape recogniser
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

    t.command("export as...", settle=False)
    t.settle(timeout=3, quiet=0.4)
    t.key("space")                              # Format row: open the list, pick the legacy format (5th)
    t.settle(timeout=2, quiet=0.3)
    for _ in range(4):
        t.key("Down")
    t.key("Return")
    t.settle(timeout=2, quiet=0.3)
    t.snap("export-legacy")
    t.key("Return")                             # Enter applies; the file chooser follows
    t.settle(timeout=3, quiet=0.5)
    out = t.work / "legacy.xopp"
    t.type_path(out)
    t.key("Return")
    t.settle(timeout=3)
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
