"""Live shapes, phase 4 task 4: arrows and lines bind to closed shapes while drawing and while dragging an end."""
import math

from e2elib import Doc, Pt, ShapeItem, T, frame_diff, region, scenario
from scenarios_shapes import fmt, saved_doc, shape_tool, to_smart_select

BOX_A: tuple[Pt, Pt] = ((120, 160), (220, 240))
BOX_B: tuple[Pt, Pt] = ((360, 160), (460, 240))
BOX_A_CENTRE: Pt = (170, 200)
BOX_B_CENTRE: Pt = (410, 200)


def draw_two_boxes(t: T) -> tuple[ShapeItem, ShapeItem] | None:
    t.start()
    shape_tool(t, "rectangle")
    t.draw([BOX_A[0], BOX_A[1]], step=5)
    t.draw([BOX_B[0], BOX_B[1]], step=5)
    d: Doc = saved_doc(t)
    closed = [s for s in d.shapes if s.kind == "rectangle"]
    t.check(len(closed) == 2, "two rectangles drawn", str([fmt(s) for s in d.shapes]))
    if len(closed) != 2:
        return None
    closed.sort(key=lambda s: s.x)
    return closed[0], closed[1]


def find_linear(t: T, d: Doc, kind: str) -> ShapeItem | None:
    found = [s for s in d.shapes if s.kind == kind]
    t.check(len(found) == 1, f"one {kind} saved", str([fmt(s) for s in d.shapes]))
    return found[0] if found else None


@scenario("shape.bind_while_drawing", "shapes")
def bind_while_drawing(t: T) -> None:
    boxes = draw_two_boxes(t)
    if boxes is None:
        return
    box_a, box_b = boxes
    before = t.frame()

    shape_tool(t, "arrow")
    ax, ay = t.pt(*BOX_A_CENTRE)
    bx, by = t.pt(*BOX_B_CENTRE)
    t.move(ax, ay)
    t.down()
    for i in range(1, 9):
        t.move(ax + (bx - ax) * i / 8, ay + (by - ay) * i / 8)
    t.settle(timeout=2, quiet=0.15)
    t.snap("bind-mid-draw")
    mid = t.frame()
    t.check(frame_diff(before, mid) > 100, "preview and binding highlight shown mid-drag")

    # Verify a highlight outline appears just outside box B's top edge regardless of accent colour
    b_top_x, b_top_y = t.pt(box_b.x, box_b.y - box_b.h / 2)
    before_strip = region(before, b_top_x - 20, b_top_y - 12, b_top_x + 20, b_top_y + 2)
    mid_strip = region(mid, b_top_x - 20, b_top_y - 12, b_top_x + 20, b_top_y + 2)
    changed = frame_diff(before_strip, mid_strip)
    t.check(changed > 10, "binding highlight outline drawn around target", f"changed={changed}")

    t.up()
    t.settle(timeout=2, quiet=0.2)
    arrow = find_linear(t, saved_doc(t), "arrow")
    if arrow is None:
        return
    t.check(arrow.attrs.get("start") == box_a.id, "start bound to box A",
            f"start={arrow.attrs.get('start')} expected={box_a.id}")
    t.check(arrow.attrs.get("end") == box_b.id, "end bound to box B",
            f"end={arrow.attrs.get('end')} expected={box_b.id}")
    if len(arrow.pts) == 2:
        t.check(arrow.pts[0][0] > box_a.x + box_a.w / 2, "start lands outside box A right edge", str(arrow.pts))
        t.check(arrow.pts[1][0] < box_b.x - box_b.w / 2, "end lands outside box B left edge", str(arrow.pts))


@scenario("shape.bind_endpoint_drag", "shapes")
def bind_endpoint_drag(t: T) -> None:
    boxes = draw_two_boxes(t)
    if boxes is None:
        return
    _box_a, box_b = boxes

    shape_tool(t, "arrow")
    t.draw([(260, 320), (310, 320)], step=5)
    arrow = find_linear(t, saved_doc(t), "arrow")
    if arrow is None or len(arrow.pts) != 2:
        return
    t.check(not arrow.attrs.get("start") and not arrow.attrs.get("end"), "starts unbound", str(arrow.attrs))

    to_smart_select(t)
    (x0, y0), (x1, y1) = arrow.pts
    t.click(*t.pt((x0 + x1) / 2, (y0 + y1) / 2))
    t.settle(timeout=2, quiet=0.2)
    # Drag end dot into box B
    t.draw([(x1, y1), BOX_B_CENTRE], step=6)
    t.snap("bind-endpoint-dragged")
    arrow2 = find_linear(t, saved_doc(t), "arrow")
    if arrow2 is None or len(arrow2.pts) != 2:
        return
    t.check(not arrow2.attrs.get("start"), "start stays unbound after endpoint drag", str(arrow2.attrs))
    t.check(arrow2.attrs.get("end") == box_b.id, "end bound after endpoint drag",
            f"end={arrow2.attrs.get('end')} expected={box_b.id}")
    # Box B has rounded corners (r = min(w, h) * 0.25): check the landing point lies outside the rounded corner
    ex, ey = arrow2.pts[1]
    r = min(box_b.w, box_b.h) * 0.25
    dx = max(abs(ex - box_b.x) - (box_b.w / 2 - r), 0.0)
    dy = max(abs(ey - box_b.y) - (box_b.h / 2 - r), 0.0)
    t.check(math.hypot(dx, dy) > r, "bound end lands outside box B",
            f"pts={arrow2.pts} box_b=({box_b.x},{box_b.y},{box_b.w},{box_b.h}) dist={math.hypot(dx, dy):.2f} r={r:.2f}")

    # Undo unbinds and restores old free end
    t.combo("ctrl+z")
    t.settle(timeout=2, quiet=0.25)
    arrow3 = find_linear(t, saved_doc(t), "arrow")
    if arrow3 is not None and len(arrow3.pts) == 2:
        t.check(not arrow3.attrs.get("end"), "undo unbinds end", str(arrow3.attrs))
        t.check(math.dist(arrow3.pts[1], arrow.pts[1]) < 0.5, "undo restores end point",
                f"{arrow3.pts[1]} expected {arrow.pts[1]}")


@scenario("shape.bind_ctrl_suppresses", "shapes")
def bind_ctrl_suppresses(t: T) -> None:
    boxes = draw_two_boxes(t)
    if boxes is None:
        return

    shape_tool(t, "arrow")
    t.draw([BOX_A_CENTRE, BOX_B_CENTRE], step=6, mods=("ctrl",))
    t.settle(timeout=2, quiet=0.2)

    arrow = find_linear(t, saved_doc(t), "arrow")
    if arrow is None:
        return
    t.check(not arrow.attrs.get("start"), "Ctrl suppresses start binding", str(arrow.attrs))
    t.check(not arrow.attrs.get("end"), "Ctrl suppresses end binding", str(arrow.attrs))


@scenario("shape.line_binds_too", "shapes")
def line_binds_too(t: T) -> None:
    boxes = draw_two_boxes(t)
    if boxes is None:
        return
    box_a, box_b = boxes

    shape_tool(t, "line")
    t.draw([BOX_A_CENTRE, BOX_B_CENTRE], step=6)
    line = find_linear(t, saved_doc(t), "line")
    if line is None:
        return
    t.check(line.attrs.get("start") == box_a.id, "line start bound to box A",
            f"start={line.attrs.get('start')} expected={box_a.id}")
    t.check(line.attrs.get("end") == box_b.id, "line end bound to box B",
            f"end={line.attrs.get('end')} expected={box_b.id}")


@scenario("shape.bind_hover_highlight", "shapes")
def bind_hover_highlight(t: T) -> None:
    t.start()
    shape_tool(t, "rectangle")
    t.draw([BOX_A[0], BOX_A[1]], step=5)
    d: Doc = saved_doc(t)
    closed = [s for s in d.shapes if s.kind == "rectangle"]
    t.check(len(closed) == 1, "one rectangle drawn", str([fmt(s) for s in d.shapes]))
    if len(closed) != 1:
        return
    box = closed[0]

    shape_tool(t, "arrow")
    # Park pointer far away first to capture a clean baseline frame
    t.move(*t.pt(420, 320))
    t.settle(timeout=2, quiet=0.15)
    before = t.frame()

    # Hover inside box A WITHOUT pressing
    t.move(*t.pt(box.x, box.y))
    t.settle(timeout=2, quiet=0.15)
    t.snap("bind-hover-highlight")
    hovered = t.frame()

    top_x, top_y = t.pt(box.x, box.y - box.h / 2)
    before_strip = region(before, top_x - 20, top_y - 12, top_x + 20, top_y + 2)
    hovered_strip = region(hovered, top_x - 20, top_y - 12, top_x + 20, top_y + 2)
    changed_hover = frame_diff(before_strip, hovered_strip)
    t.check(changed_hover > 10, "hover highlight outline drawn around box", f"changed={changed_hover}")

    # Move pointer away WITHOUT pressing and confirm highlight disappears
    t.move(*t.pt(420, 320))
    t.settle(timeout=2, quiet=0.15)
    after = t.frame()
    after_strip = region(after, top_x - 20, top_y - 12, top_x + 20, top_y + 2)
    changed_after = frame_diff(before_strip, after_strip)
    t.check(changed_after < 5, "hover highlight cleared after moving away", f"changed={changed_after}")
