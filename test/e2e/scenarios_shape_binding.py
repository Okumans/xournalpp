"""Live shapes, phase 4 task 4: arrows and lines bind to closed shapes while drawing and while dragging an end."""
import math
import time

from e2elib import Doc, Pt, ShapeItem, T, frame_diff, region, scenario
from scenarios_shapes import fmt, saved_doc, shape_tool, to_smart_select

BOX_A: tuple[Pt, Pt] = ((120, 160), (220, 240))
BOX_B: tuple[Pt, Pt] = ((360, 160), (460, 240))
BOX_A_BIND: Pt = (216, 200)
BOX_B_BIND: Pt = (364, 200)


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
    ax, ay = t.pt(*BOX_A_BIND)
    bx, by = t.pt(*BOX_B_BIND)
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
    # Drag end dot into box B's left border band
    t.draw([(x1, y1), BOX_B_BIND], step=6)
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
    t.draw([BOX_A_BIND, BOX_B_BIND], step=6, mods=("ctrl",))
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
    t.draw([BOX_A_BIND, BOX_B_BIND], step=6)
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

    # Hover in box A's right border band WITHOUT pressing
    t.move(*t.pt(box.x + box.w / 2 - 4, box.y))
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


def draw_two_boxes_and_arrow(t: T) -> tuple[ShapeItem, ShapeItem, ShapeItem] | None:
    boxes = draw_two_boxes(t)
    if boxes is None:
        return None
    box_a, box_b = boxes
    shape_tool(t, "arrow")
    t.draw([BOX_A_BIND, BOX_B_BIND], step=6)
    arrow = find_linear(t, saved_doc(t), "arrow")
    if arrow is None or len(arrow.pts) != 2:
        return None
    t.check(arrow.attrs.get("start") == box_a.id and arrow.attrs.get("end") == box_b.id,
            "arrow starts bound to both boxes", str(arrow.attrs))
    return box_a, box_b, arrow


def end_outside_box(box: ShapeItem, pt: Pt) -> bool:
    r = min(box.w, box.h) * 0.25
    # Rotate pt into the box's local (unrotated) coordinate frame before checking the rounded rect distance.
    vx, vy = pt[0] - box.x, pt[1] - box.y
    ca, sa = math.cos(-box.angle), math.sin(-box.angle)
    lx = vx * ca - vy * sa
    ly = vx * sa + vy * ca
    dx = max(abs(lx) - (box.w / 2 - r), 0.0)
    dy = max(abs(ly) - (box.h / 2 - r), 0.0)
    return math.hypot(dx, dy) > r


@scenario("shape.bind_follow_move", "shapes")
def bind_follow_move(t: T) -> None:
    setup = draw_two_boxes_and_arrow(t)
    if setup is None:
        return
    box_a, box_b, arrow0 = setup

    to_smart_select(t)
    # Click box B's outline (top edge) to select it
    t.click(*t.pt(box_b.x, box_b.y - box_b.h / 2))
    t.settle(timeout=2, quiet=0.2)
    # Drag box B down-right
    t.draw([(box_b.x, box_b.y), (box_b.x + 60, box_b.y + 80)], step=8)
    t.settle(timeout=2, quiet=0.2)
    # Finalize selection by clicking empty space
    t.click(*t.pt(60, 60))
    t.settle(timeout=2, quiet=0.2)

    d = saved_doc(t)
    moved_b = next((s for s in d.shapes if s.id == box_b.id), None)
    arrow1 = next((s for s in d.shapes if s.id == arrow0.id), None)
    t.check(moved_b is not None and arrow1 is not None, "box B and arrow still saved")
    if moved_b is None or arrow1 is None or len(arrow1.pts) != 2:
        return
    t.check(moved_b.y > box_b.y + 40, "box B moved down", f"{moved_b.y} vs {box_b.y}")
    t.check(arrow1.pts[1][1] > arrow0.pts[1][1] + 30, "arrow end followed box B down",
            f"{arrow1.pts} vs {arrow0.pts}")
    t.check(end_outside_box(moved_b, arrow1.pts[1]), "arrow end outside moved box B",
            f"end={arrow1.pts[1]} box=({moved_b.x},{moved_b.y},{moved_b.w},{moved_b.h})")
    t.check(end_outside_box(box_a, arrow1.pts[0]), "arrow start outside box A",
            f"start={arrow1.pts[0]} box=({box_a.x},{box_a.y},{box_a.w},{box_a.h})")


@scenario("shape.bind_follow_resize_rotate", "shapes")
def bind_follow_resize_rotate(t: T) -> None:
    setup = draw_two_boxes_and_arrow(t)
    if setup is None:
        return
    _box_a, box_b, arrow0 = setup

    to_smart_select(t)
    t.click(*t.pt(box_b.x, box_b.y - box_b.h / 2))
    t.settle(timeout=2, quiet=0.2)
    # Drag bottom-right resize handle outward
    t.draw([(box_b.x + box_b.w / 2, box_b.y + box_b.h / 2),
            (box_b.x + box_b.w / 2 + 40, box_b.y + box_b.h / 2 + 30)], step=6)
    t.settle(timeout=2, quiet=0.2)
    t.click(*t.pt(60, 60))
    t.settle(timeout=2, quiet=0.2)

    d = saved_doc(t)
    b1 = next((s for s in d.shapes if s.id == box_b.id), None)
    a1 = next((s for s in d.shapes if s.id == arrow0.id), None)
    if b1 is None or a1 is None or len(a1.pts) != 2:
        t.check(False, "box B and arrow found after resize")
        return
    t.check(b1.w > box_b.w + 15, "box B resized wider", f"{b1.w} vs {box_b.w}")
    t.check(end_outside_box(b1, a1.pts[1]), "arrow end outside resized box B",
            f"end={a1.pts[1]} box=({b1.x},{b1.y},{b1.w},{b1.h})")

    # Rotate box B via the rotate handle above its box
    t.click(*t.pt(b1.x, b1.y - b1.h / 2))
    t.settle(timeout=2, quiet=0.2)
    t.draw([(b1.x, b1.y - b1.h / 2 - 28), (b1.x + 55, b1.y - b1.h / 2 - 10)], step=6)
    t.settle(timeout=2, quiet=0.2)
    t.click(*t.pt(60, 60))
    t.settle(timeout=2, quiet=0.2)

    d2 = saved_doc(t)
    b2 = next((s for s in d2.shapes if s.id == box_b.id), None)
    a2 = next((s for s in d2.shapes if s.id == arrow0.id), None)
    if b2 is None or a2 is None or len(a2.pts) != 2:
        t.check(False, "box B and arrow found after rotate")
        return
    t.check(abs(b2.angle) > 0.1, "box B rotated", f"angle={b2.angle}")
    t.check(a2.attrs.get("end") == b2.id, "arrow end still bound after rotate", str(a2.attrs))
    t.check(end_outside_box(b2, a2.pts[1]), "arrow end outside rotated box B",
            f"end={a2.pts[1]} box=({b2.x},{b2.y},{b2.w},{b2.h},{b2.angle})")


@scenario("shape.bind_undo_redo", "shapes")
def bind_undo_redo(t: T) -> None:
    setup = draw_two_boxes_and_arrow(t)
    if setup is None:
        return
    _box_a, box_b, arrow0 = setup

    to_smart_select(t)
    t.click(*t.pt(box_b.x, box_b.y - box_b.h / 2))
    t.settle(timeout=2, quiet=0.2)
    t.draw([(box_b.x, box_b.y), (box_b.x, box_b.y + 90)], step=6)
    t.settle(timeout=2, quiet=0.2)
    t.click(*t.pt(60, 60))
    t.settle(timeout=2, quiet=0.2)

    d_moved = saved_doc(t)
    a_moved = next((s for s in d_moved.shapes if s.id == arrow0.id), None)
    if a_moved is None or len(a_moved.pts) != 2:
        t.check(False, "arrow saved after move")
        return
    t.check(a_moved.pts[1][1] > arrow0.pts[1][1] + 40, "arrow end moved with box B",
            f"{a_moved.pts[1]} vs {arrow0.pts[1]}")

    # Undo restores box B and reroutes arrow end back
    t.combo("ctrl+z")
    t.settle(timeout=2, quiet=0.25)
    d_undo = saved_doc(t)
    a_undo = next((s for s in d_undo.shapes if s.id == arrow0.id), None)
    if a_undo is not None and len(a_undo.pts) == 2:
        t.check(math.dist(a_undo.pts[1], arrow0.pts[1]) < 0.5, "undo restores bound end",
                f"{a_undo.pts[1]} vs {arrow0.pts[1]}")

    # Redo re-applies move and reroutes arrow end again
    t.combo("ctrl+y")
    t.settle(timeout=2, quiet=0.25)
    d_redo = saved_doc(t)
    a_redo = next((s for s in d_redo.shapes if s.id == arrow0.id), None)
    if a_redo is not None and len(a_redo.pts) == 2:
        t.check(math.dist(a_redo.pts[1], a_moved.pts[1]) < 0.5, "redo restores moved bound end",
                f"{a_redo.pts[1]} vs {a_moved.pts[1]}")


@scenario("shape.bind_delete_target_keeps_end", "shapes")
def bind_delete_target_keeps_end(t: T) -> None:
    setup = draw_two_boxes_and_arrow(t)
    if setup is None:
        return
    _box_a, box_b, arrow0 = setup

    to_smart_select(t)
    t.click(*t.pt(box_b.x, box_b.y - box_b.h / 2))
    t.settle(timeout=2, quiet=0.2)
    t.key("Delete")
    t.settle(timeout=2, quiet=0.25)

    d_del = saved_doc(t)
    a_del = next((s for s in d_del.shapes if s.id == arrow0.id), None)
    t.check(a_del is not None, "arrow survives deleting box B")
    if a_del is None or len(a_del.pts) != 2:
        return
    t.check(math.dist(a_del.pts[1], arrow0.pts[1]) < 0.1, "deleted target leaves arrow end put",
            f"{a_del.pts[1]} vs {arrow0.pts[1]}")
    t.check(not a_del.attrs.get("end"), "dormant binding omitted on save", str(a_del.attrs))

    # Undo restores box B and binding
    t.combo("ctrl+z")
    t.settle(timeout=2, quiet=0.25)
    d_undo = saved_doc(t)
    a_undo = next((s for s in d_undo.shapes if s.id == arrow0.id), None)
    if a_undo is not None:
        t.check(a_undo.attrs.get("end") == box_b.id, "undo restores end binding", str(a_undo.attrs))


@scenario("shape.bind_copy_paste_both", "shapes")
def bind_copy_paste_both(t: T) -> None:
    setup = draw_two_boxes_and_arrow(t)
    if setup is None:
        return
    box_a, box_b, arrow0 = setup

    to_smart_select(t)
    # Select all (both boxes and arrow)
    t.combo("ctrl+a")
    t.settle(timeout=2, quiet=0.2)
    t.combo("ctrl+c")
    t.settle(timeout=2, quiet=0.2)
    t.click(*t.pt(300, 420))
    t.settle(timeout=2, quiet=0.15)
    t.combo("ctrl+v")
    t.settle(timeout=2, quiet=0.3)
    t.click(*t.pt(60, 60))
    t.settle(timeout=2, quiet=0.2)

    d = saved_doc(t)
    orig_ids = {box_a.id, box_b.id, arrow0.id}
    new_arrows = [s for s in d.shapes if s.kind == "arrow" and s.id != arrow0.id]
    new_boxes = {s.id for s in d.shapes if s.kind == "rectangle" and s.id not in orig_ids}
    t.check(len(new_arrows) == 1, "one pasted arrow", str([fmt(s) for s in d.shapes]))
    t.check(len(new_boxes) == 2, "two pasted boxes", str([fmt(s) for s in d.shapes]))
    if new_arrows:
        na = new_arrows[0]
        t.check(na.attrs.get("start") in new_boxes, "pasted arrow start bound to pasted box", str(na.attrs))
        t.check(na.attrs.get("end") in new_boxes, "pasted arrow end bound to pasted box", str(na.attrs))


@scenario("shape.bind_copy_paste_arrow_only", "shapes")
def bind_copy_paste_arrow_only(t: T) -> None:
    setup = draw_two_boxes_and_arrow(t)
    if setup is None:
        return
    _box_a, _box_b, arrow0 = setup

    to_smart_select(t)
    (x0, y0), (x1, y1) = arrow0.pts
    t.click(*t.pt((x0 + x1) / 2, (y0 + y1) / 2))
    t.settle(timeout=2, quiet=0.2)
    t.combo("ctrl+c")
    t.settle(timeout=2, quiet=0.2)
    t.click(*t.pt(300, 420))
    t.settle(timeout=2, quiet=0.15)
    t.combo("ctrl+v")
    t.settle(timeout=2, quiet=0.3)
    t.click(*t.pt(60, 60))
    t.settle(timeout=2, quiet=0.2)

    d = saved_doc(t)
    new_arrows = [s for s in d.shapes if s.kind == "arrow" and s.id != arrow0.id]
    t.check(len(new_arrows) == 1, "one pasted arrow", str([fmt(s) for s in d.shapes]))
    if new_arrows:
        na = new_arrows[0]
        t.check(not na.attrs.get("start") and not na.attrs.get("end"), "pasted arrow alone is unbound", str(na.attrs))


@scenario("shape.bind_ten_arrows_smoke", "shapes")
def bind_ten_arrows_smoke(t: T) -> None:
    t.start()
    shape_tool(t, "rectangle")
    t.draw([(240, 220), (340, 300)], step=5)
    d0 = saved_doc(t)
    closed = [s for s in d0.shapes if s.kind == "rectangle"]
    t.check(len(closed) == 1, "central box drawn")
    if len(closed) != 1:
        return
    box = closed[0]

    shape_tool(t, "arrow")
    hw, hh = box.w / 2.0, box.h / 2.0
    r = min(box.w, box.h) * 0.25
    for i in range(10):
        ang = 2.0 * math.pi * i / 10.0
        ox = box.x + math.cos(ang) * 140.0
        oy = box.y + math.sin(ang) * 120.0
        # Binary-search the exact rounded-rectangle boundary along the ray from centre
        dx, dy = math.cos(ang), math.sin(ang)
        lo, hi = 0.0, math.hypot(hw, hh)
        for _ in range(20):
            mid = (lo + hi) * 0.5
            qx = max(abs(dx * mid) - (hw - r), 0.0)
            qy = max(abs(dy * mid) - (hh - r), 0.0)
            sdf = math.hypot(qx, qy) + min(max(abs(dx * mid) - (hw - r), abs(dy * mid) - (hh - r)), 0.0) - r
            if sdf < 0.0:
                lo = mid
            else:
                hi = mid
        tx, ty = box.x + dx * lo, box.y + dy * lo
        t.draw([(ox, oy), (tx, ty)], step=4)
    d1 = saved_doc(t)
    arrows = [s for s in d1.shapes if s.kind == "arrow"]
    t.check(len(arrows) == 10, "ten arrows drawn", f"count={len(arrows)}")
    t.check(all(a.attrs.get("end") == box.id for a in arrows), "all ten arrows bound to box")

    # Zoom to 200% and drag target
    for _ in range(4):
        t.combo("ctrl+plus")
    t.settle(timeout=2, quiet=0.2)

    to_smart_select(t)
    t.click(*t.pt(box.x, box.y - box.h / 2))
    t.settle(timeout=2, quiet=0.2)
    t0 = time.monotonic()
    t.draw([(box.x, box.y), (box.x + 50, box.y + 40)], step=12)
    elapsed_ms = (time.monotonic() - t0) * 1000.0
    print(f"bind_ten_arrows_smoke drag elapsed={elapsed_ms:.1f}ms ({elapsed_ms / 12:.1f}ms/step)")
    t.click(*t.pt(60, 60))
    t.settle(timeout=2, quiet=0.2)

    d2 = saved_doc(t)
    box2 = next((s for s in d2.shapes if s.id == box.id), None)
    arrows2 = [s for s in d2.shapes if s.kind == "arrow"]
    t.check(box2 is not None and len(arrows2) == 10, "box and ten arrows survive drag")
    if box2 is not None:
        t.check(all(end_outside_box(box2, a.pts[1]) for a in arrows2 if len(a.pts) == 2),
                "all ten arrows followed target outside its outline")
