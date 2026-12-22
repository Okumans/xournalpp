"""Live shapes, phase 4: a selected line or arrow shows a dot on each end instead of a box, and dragging a dot moves
that end alone, with undo."""
import math

import numpy as np

from e2elib import Doc, Pt, ShapeItem, T, frame_diff, region, scenario
from scenarios_shapes import fmt, near, saved_doc, shape_tool, to_smart_select

START: Pt = (250, 150)
END: Pt = (450, 250)


def only(t: T, d: Doc) -> ShapeItem | None:
    t.check(len(d.shapes) == 1, "exactly one shape saved", str([fmt(s) for s in d.shapes]))
    return d.shapes[0] if d.shapes else None


def draw_and_select(t: T, kind: str, a: Pt = START, b: Pt = END) -> ShapeItem | None:
    """Draws one shape of `kind` with the Shape tool, then selects it with Smart Select. Returns it as saved."""
    t.start()
    shape_tool(t, kind)
    t.draw([a, b], step=5)
    s = only(t, saved_doc(t))
    if s is None or len(s.pts) != 2:
        return None
    to_smart_select(t)
    (x0, y0), (x1, y1) = s.pts
    t.click(*t.pt((x0 + x1) / 2, (y0 + y1) / 2))
    t.settle(timeout=2, quiet=0.2)
    return s


def same(p: Pt, q: Pt, tol: float = 0.5) -> bool:
    return near(p[0], q[0], tol) and near(p[1], q[1], tol)


def check_endpoint_drag(t: T, kind: str) -> None:
    s = draw_and_select(t, kind)
    if s is None:
        return
    start, end = s.pts
    target: Pt = (end[0] + 60, end[1] + 70)
    t.draw([end, target], step=5)
    t.snap(f"{kind}-dragged")
    s2 = only(t, saved_doc(t))
    if s2 is None or len(s2.pts) != 2:
        return
    t.check(same(s2.pts[0], start), "the start did not move", f"{start} -> {s2.pts[0]}")
    # The grid and the angle snap of the settings may nudge the end by a few points
    t.check(math.dist(s2.pts[1], target) < 16 and math.dist(s2.pts[1], end) > 40,
            "the end followed the pointer", f"end {end} -> {s2.pts[1]}, pointer {target}")
    t.check(s2.heads == s.heads, "the heads stayed", f"{s.heads} -> {s2.heads}")

    t.combo("ctrl+z")
    t.settle(timeout=2, quiet=0.25)
    s3 = only(t, saved_doc(t))
    if s3 is not None:
        t.check(same(s3.pts[0], start) and same(s3.pts[1], end), "one Ctrl+Z puts both ends back",
                f"{s3.pts} expected {s.pts}")
    t.combo("ctrl+y")
    t.settle(timeout=2, quiet=0.25)
    s4 = only(t, saved_doc(t))
    if s4 is not None:
        t.check(same(s4.pts[0], s2.pts[0]) and same(s4.pts[1], s2.pts[1]), "Ctrl+Y applies the drag again",
                f"{s4.pts} expected {s2.pts}")

    # The other end, dragged away from the first one: the dragged one is the start this time
    t.combo("ctrl+z")
    t.settle(timeout=2, quiet=0.25)
    # Saving ended the selection: select the arrow again
    t.click(*t.pt((start[0] + end[0]) / 2, (start[1] + end[1]) / 2))
    t.settle(timeout=2, quiet=0.2)
    t.draw([start, (start[0] - 40, start[1] + 90)], step=5)
    s5 = only(t, saved_doc(t))
    if s5 is not None and len(s5.pts) == 2:
        t.check(same(s5.pts[1], end), "dragging the start leaves the end where it was", f"{s5.pts}")
        t.check(math.dist(s5.pts[0], start) > 40, "the start moved", f"{start} -> {s5.pts[0]}")


@scenario("shape.endpoint_drag_arrow", "shapes")
def endpoint_drag_arrow(t: T) -> None:
    check_endpoint_drag(t, "arrow")


@scenario("shape.endpoint_drag_double_arrow", "shapes")
def endpoint_drag_double_arrow(t: T) -> None:
    check_endpoint_drag(t, "double_arrow")


@scenario("shape.endpoint_drag_line", "shapes")
def endpoint_drag_line(t: T) -> None:
    check_endpoint_drag(t, "line")


@scenario("shape.endpoint_dots_and_midflight", "shapes")
def endpoint_dots_and_midflight(t: T) -> None:
    """Screenshots: the selected arrow with a dot on each end and no box, and the same arrow mid-drag."""
    t.start()
    shape_tool(t, "arrow")
    t.draw([START, END], step=5)
    s = only(t, saved_doc(t))
    if s is None or len(s.pts) != 2:
        return
    to_smart_select(t)
    before = t.frame()
    (x0, y0), (x1, y1) = s.pts
    t.click(*t.pt((x0 + x1) / 2, (y0 + y1) / 2))
    t.settle(timeout=2, quiet=0.2)
    t.park_pointer()
    t.settle(timeout=2, quiet=0.2)
    after = t.frame()
    t.snap("arrow-selected")
    for name, (px, py) in (("start", s.pts[0]), ("end", s.pts[1])):
        sx, sy = t.pt(px, py)
        diff = frame_diff(region(before, sx - 9, sy - 9, sx + 9, sy + 9), region(after, sx - 9, sy - 9, sx + 9, sy + 9))
        t.check(diff > 90, f"a 16 px dot is drawn on the {name}", f"diff={diff}")
    # No box: the corner of the bounding box away from the arrow is untouched by the selection
    cx, cy = t.pt(s.pts[0][0], s.pts[1][1])
    diff = frame_diff(region(before, cx - 14, cy - 14, cx + 14, cy + 14), region(after, cx - 14, cy - 14, cx + 14, cy + 14))
    t.check(diff == 0, "no box or resize handle at the corner of the bounding box", f"diff={diff}")

    ex, ey = t.pt(*s.pts[1])
    t.move(ex, ey)
    t.down()
    for i in range(1, 9):
        t.move(ex + 7 * i, ey + 9 * i)
    t.settle(timeout=2, quiet=0.15)
    t.snap("arrow-mid-drag")
    live = t.frame()
    t.check(frame_diff(after, live) > 200, "the arrow follows the pointer while dragging")
    # The dot being dragged keeps a halo around it, wider than the pointer, painted at the end
    halo = region(live, ex + 56 - 16, ey + 72 - 16, ex + 56 + 16, ey + 72 + 16)
    h = halo.astype(int)
    tinted = np.asarray((h[..., 2] - h[..., 0] > 15) & (h[..., 0] > 150))  # light blue: neither page, ink nor cursor
    t.check(int(tinted.sum()) > 150, "a translucent halo is drawn around the end being dragged",
            f"tinted={int(tinted.sum())}")
    t.up()
    t.settle(timeout=2, quiet=0.2)
    d = saved_doc(t)
    s2 = only(t, d)
    if s2 is not None:
        t.check(same(s2.pts[0], s.pts[0]) and math.dist(s2.pts[1], s.pts[1]) > 40, "the drag is saved",
                f"{s.pts} -> {s2.pts}")


@scenario("shape.endpoint_escape_cancels", "shapes")
def endpoint_escape_cancels(t: T) -> None:
    s = draw_and_select(t, "arrow")
    if s is None:
        return
    ex, ey = t.pt(*s.pts[1])
    t.move(ex, ey)
    t.down()
    for i in range(1, 9):
        t.move(ex + 8 * i, ey + 8 * i)
    t.settle(timeout=2, quiet=0.15)
    t.key("Escape")
    t.settle(timeout=2, quiet=0.15)
    t.up()
    t.settle(timeout=2, quiet=0.2)
    s2 = only(t, saved_doc(t))
    if s2 is not None:
        t.check(same(s2.pts[0], s.pts[0]) and same(s2.pts[1], s.pts[1]), "Escape puts the end back", f"{s2.pts}")
    t.combo("ctrl+z")
    t.settle(timeout=2, quiet=0.2)
    d = saved_doc(t)
    t.check(len(d.shapes) == 0, "the cancelled drag left no undo step: Ctrl+Z undid the drawing of the arrow",
            str([fmt(x) for x in d.shapes]))


@scenario("shape.endpoint_press_off_line_falls_through", "shapes")
def endpoint_press_off_line_falls_through(t: T) -> None:
    """With a selected diagonal line, a press inside its bounding box but off the line starts a lasso (Smart Select),
    and the line does not move."""
    t.start()
    t.key("p")                                  # a stroke in the corner of the line's box, away from the line
    t.settle(timeout=2, quiet=0.12)
    t.find_page()
    t.draw([(300, 270), (320, 280), (340, 270)])
    shape_tool(t, "line")
    t.draw([(250, 150), (450, 300)], step=5)
    d = saved_doc(t)
    if len(d.shapes) != 1 or len(d.strokes) != 1 or len(d.shapes[0].pts) != 2:
        t.check(False, "a line and a stroke", f"shapes={len(d.shapes)} strokes={len(d.strokes)}")
        return
    line = d.shapes[0]
    (x0, y0), (x1, y1) = line.pts
    to_smart_select(t)
    t.click(*t.pt((x0 + x1) / 2, (y0 + y1) / 2))
    t.settle(timeout=2, quiet=0.2)
    t.check(line.bbox[0] < 280 < 340 < line.bbox[2] and line.bbox[1] < 260 < line.bbox[3], "the stroke is inside the box")
    # Press away from the line (inside the box) and drag around the stroke
    t.drag([t.pt(285, 262), t.pt(355, 295)], step=6)
    t.settle(timeout=2, quiet=0.2)
    t.snap("lasso-from-inside-the-box")
    t.key("Delete")
    t.settle(timeout=2, quiet=0.2)
    d = saved_doc(t)
    t.check(len(d.strokes) == 0, "the press started a selection: it caught the stroke (Delete removed it)",
            f"strokes={len(d.strokes)}")
    t.check(len(d.shapes) == 1 and same(d.shapes[0].pts[0], line.pts[0]) and same(d.shapes[0].pts[1], line.pts[1]),
            "the line did not move", str([fmt(s) for s in d.shapes]))


@scenario("shape.endpoint_shift_snaps_angle", "shapes")
def endpoint_shift_snaps_angle(t: T) -> None:
    s = draw_and_select(t, "line", (250, 150), (450, 150))
    if s is None:
        return
    start, end = s.pts
    target: Pt = (start[0] + 150, start[1] + 110)           # 36 degrees from the start
    t.draw([end, target], step=5, mods=("shift",))
    s2 = only(t, saved_doc(t))
    if s2 is None or len(s2.pts) != 2:
        return
    t.check(same(s2.pts[0], start), "the start did not move", f"{s2.pts[0]}")
    dx, dy = s2.pts[1][0] - s2.pts[0][0], s2.pts[1][1] - s2.pts[0][1]
    steps = math.degrees(math.atan2(dy, dx)) / 15
    t.check(abs(steps - round(steps)) < 0.02 and abs(dy) > 20, "Shift snaps the angle to a multiple of 15 degrees",
            f"angle={math.degrees(math.atan2(dy, dx)):.2f} end={s2.pts[1]}")
    t.snap("shift-snapped")
