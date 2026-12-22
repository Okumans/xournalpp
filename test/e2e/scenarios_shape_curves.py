"""Live shapes, phase 5 task 2: bend points, midpoint insertion handles, bend-point removal, and 3-point self-loops."""
import math

from e2elib import Doc, Pt, ShapeItem, T, frame_diff, region, scenario
from scenarios_shape_style import LINEAR, TOOL_PLAIN_LINE, press, row_visible, separators
from scenarios_shapes import fmt, saved_doc, shape_tool, to_smart_select

START: Pt = (160, 220)
END: Pt = (440, 220)
BOX_A: tuple[Pt, Pt] = ((180, 200), (280, 280))
BOX_CENTRE: Pt = (230, 240)


def only_arrow(t: T, d: Doc) -> ShapeItem | None:
    arrows = [s for s in d.shapes if s.kind == "arrow"]
    t.check(len(arrows) == 1, "exactly one arrow saved", str([fmt(s) for s in d.shapes]))
    return arrows[0] if arrows else None


def draw_and_select_arrow(t: T, a: Pt = START, b: Pt = END) -> ShapeItem | None:
    t.start()
    shape_tool(t, "arrow")
    t.draw([a, b], step=5)
    s = only_arrow(t, saved_doc(t))
    if s is None or len(s.pts) != 2:
        return None
    to_smart_select(t)
    (x0, y0), (x1, y1) = s.pts
    # Select away from the midpoint so the subsequent midpoint drag is never mistaken for a double-click
    t.click(*t.pt(x0 + (x1 - x0) * 0.25, y0 + (y1 - y0) * 0.25))
    t.settle(timeout=2, quiet=0.4)
    return s


@scenario("shape.curve_insert_and_move_bend_point", "shapes")
def curve_insert_and_move_bend_point(t: T) -> None:
    s = draw_and_select_arrow(t)
    if s is None:
        return
    (x0, y0), (x1, y1) = s.pts
    mid: Pt = ((x0 + x1) / 2, (y0 + y1) / 2)
    bend_target: Pt = (mid[0], mid[1] - 75)

    # Drag midpoint upward to insert a bend point
    t.draw([mid, bend_target], step=5)
    t.park_pointer()
    t.settle(timeout=2, quiet=0.25)
    # Full-window screenshot while the 3-point curved arrow is still selected (shows endpoints, bend, midpoints)
    t.snap("curve-bend-handles")

    s2 = only_arrow(t, saved_doc(t))
    if s2 is None:
        return
    t.check(len(s2.pts) == 3, "midpoint drag inserts a bend point", f"pts={s2.pts}")
    if len(s2.pts) != 3:
        return
    t.check(s2.pts[1][1] < mid[1] - 40, "inserted bend point moved upward", f"pts={s2.pts}")
    inserted_bend = s2.pts[1]

    # Reselect away from the bend point and drag the bend point further right/down
    t.click(*t.pt(inserted_bend[0], inserted_bend[1]))
    t.settle(timeout=2, quiet=0.4)
    moved_target: Pt = (inserted_bend[0] + 55, inserted_bend[1] + 25)
    t.draw([inserted_bend, moved_target], step=5)
    s3 = only_arrow(t, saved_doc(t))
    if s3 is None or len(s3.pts) != 3:
        return
    t.check(math.dist(s3.pts[1], moved_target) < 16 and math.dist(s3.pts[1], inserted_bend) > 30,
            "bend point drag moved the bend point", f"{inserted_bend} -> {s3.pts[1]}, target {moved_target}")

    # Undo move bend point -> back to inserted bend point
    t.combo("ctrl+z")
    t.settle(timeout=2, quiet=0.25)
    s4 = only_arrow(t, saved_doc(t))
    if s4 is not None and len(s4.pts) == 3:
        t.check(math.dist(s4.pts[1], inserted_bend) < 1.0, "first undo restores bend position",
                f"{s4.pts[1]} expected {inserted_bend}")

    # Undo insert bend point -> back to 2-point straight arrow
    t.combo("ctrl+z")
    t.settle(timeout=2, quiet=0.25)
    s5 = only_arrow(t, saved_doc(t))
    if s5 is not None:
        t.check(len(s5.pts) == 2, "second undo removes inserted bend point", f"pts={s5.pts}")

    # Redo insert bend point -> back to 3-point curve
    t.combo("ctrl+y")
    t.settle(timeout=2, quiet=0.25)
    s6 = only_arrow(t, saved_doc(t))
    if s6 is not None:
        t.check(len(s6.pts) == 3, "redo restores inserted bend point", f"pts={s6.pts}")


@scenario("shape.curve_remove_bend_point", "shapes")
def curve_remove_bend_point(t: T) -> None:
    s = draw_and_select_arrow(t)
    if s is None:
        return
    (x0, y0), (x1, y1) = s.pts
    mid: Pt = ((x0 + x1) / 2, (y0 + y1) / 2)
    t.draw([mid, (mid[0], mid[1] - 70)], step=5)
    s2 = only_arrow(t, saved_doc(t))
    if s2 is None or len(s2.pts) != 3:
        t.check(False, "setup inserted bend point", str(fmt(s2) if s2 else None))
        return
    bend = s2.pts[1]

    # Double-click bend point to remove it
    t.click(*t.pt(bend[0], bend[1]), count=2)
    t.settle(timeout=2, quiet=0.25)
    s3 = only_arrow(t, saved_doc(t))
    if s3 is not None:
        t.check(len(s3.pts) == 2, "double-click removes bend point", f"pts={s3.pts}")

    # Undo restores the bend point
    t.combo("ctrl+z")
    t.settle(timeout=2, quiet=0.25)
    s4 = only_arrow(t, saved_doc(t))
    if s4 is None or len(s4.pts) != 3:
        t.check(False, "undo restored bend point", str(fmt(s4) if s4 else None))
        return
    bend = s4.pts[1]

    # Select arrow, hover bend point, press Delete -> removes only the bend point
    t.click(*t.pt(bend[0], bend[1]))
    t.settle(timeout=2, quiet=0.2)
    t.move(*t.pt(bend[0], bend[1]))
    t.settle(timeout=2, quiet=0.15)
    t.key("Delete")
    t.settle(timeout=2, quiet=0.25)
    s5 = only_arrow(t, saved_doc(t))
    if s5 is not None:
        t.check(len(s5.pts) == 2, "Delete on hovered bend point removes only the bend point", f"pts={s5.pts}")

    # Ctrl+Z restores it again
    t.combo("ctrl+z")
    t.settle(timeout=2, quiet=0.25)
    s6 = only_arrow(t, saved_doc(t))
    if s6 is not None:
        t.check(len(s6.pts) == 3, "undo restores bend point after Delete", f"pts={s6.pts}")


@scenario("shape.curve_bound_self_loop", "shapes")
def curve_bound_self_loop(t: T) -> None:
    t.start()
    shape_tool(t, "rectangle")
    t.draw([BOX_A[0], BOX_A[1]], step=5)
    d = saved_doc(t)
    boxes = [s for s in d.shapes if s.kind == "rectangle"]
    t.check(len(boxes) == 1, "one rectangle drawn", str([fmt(s) for s in d.shapes]))
    if len(boxes) != 1:
        return
    box = boxes[0]

    # Draw arrow starting bound to box right border band and ending free outside
    shape_tool(t, "arrow")
    t.draw([(box.x + box.w / 2 - 4, box.y), (390, 240)], step=5)
    arrow = only_arrow(t, saved_doc(t))
    if arrow is None or len(arrow.pts) != 2:
        return
    t.check(arrow.attrs.get("start") == box.id, "start bound to box", str(arrow.attrs))

    # Select arrow away from the midpoint and bend it upward via midpoint
    to_smart_select(t)
    (x0, y0), (x1, y1) = arrow.pts
    t.click(*t.pt(x0 + (x1 - x0) * 0.25, y0 + (y1 - y0) * 0.25))
    t.settle(timeout=2, quiet=0.4)
    t.draw([((x0 + x1) / 2, (y0 + y1) / 2), (350, 120)], step=5)
    arrow2 = only_arrow(t, saved_doc(t))
    if arrow2 is None or len(arrow2.pts) != 3:
        t.check(False, "arrow bent into 3 points", str(fmt(arrow2) if arrow2 else None))
        return

    # Drag free End onto the same box's top to form a self-loop
    end_pt = arrow2.pts[2]
    t.click(*t.pt(end_pt[0], end_pt[1]))
    t.settle(timeout=2, quiet=0.4)
    t.draw([end_pt, (BOX_CENTRE[0], BOX_A[0][1] + 4)], step=6)
    arrow3 = only_arrow(t, saved_doc(t))
    if arrow3 is None or len(arrow3.pts) != 3:
        t.check(False, "arrow stayed 3 points after self-bind", str(fmt(arrow3) if arrow3 else None))
        return
    t.check(arrow3.attrs.get("start") == box.id and arrow3.attrs.get("end") == box.id,
            "both ends self-bound to the same box", str(arrow3.attrs))
    old_start = arrow3.pts[0]
    old_end = arrow3.pts[2]
    bend = arrow3.pts[1]

    # Move box -> both bound ends follow while the bend point stays
    # Click bottom edge to select, wait outside double-click window, then drag inside to move
    t.click(*t.pt(box.x, box.y + box.h / 2))
    t.settle(timeout=2, quiet=0.5)
    t.draw([(box.x, box.y), (box.x, box.y + 60)], step=5)
    arrow4 = only_arrow(t, saved_doc(t))
    if arrow4 is None or len(arrow4.pts) != 3:
        return
    t.check(math.dist(arrow4.pts[0], old_start) > 20 and math.dist(arrow4.pts[2], old_end) > 20,
            "self-loop ends followed moved box", f"{old_start},{old_end} -> {arrow4.pts[0]},{arrow4.pts[2]}")
    t.check(math.dist(arrow4.pts[1], bend) < 1.0, "bend point preserved when box moved",
            f"{arrow4.pts[1]} expected {bend}")

    # Double-click bend point -> collapses to 2 points and safely unbinds End
    t.click(*t.pt(bend[0], bend[1]), count=2)
    t.settle(timeout=2, quiet=0.25)
    arrow5 = only_arrow(t, saved_doc(t))
    if arrow5 is None:
        return
    t.check(len(arrow5.pts) == 2, "double-click collapsed self-loop to 2 points", f"pts={arrow5.pts}")
    t.check(arrow5.attrs.get("start") == box.id and not arrow5.attrs.get("end"),
            "collapsing self-loop kept Start and cleared End", str(arrow5.attrs))

    # Undo restores both the bend point and the self-binding
    t.combo("ctrl+z")
    t.settle(timeout=2, quiet=0.25)
    arrow6 = only_arrow(t, saved_doc(t))
    if arrow6 is not None:
        t.check(len(arrow6.pts) == 3, "undo restored 3-point self-loop", f"pts={arrow6.pts}")
        t.check(arrow6.attrs.get("start") == box.id and arrow6.attrs.get("end") == box.id,
                "undo restored self-binding on both ends", str(arrow6.attrs))


@scenario("shape.curve_path_mode_toggle", "shapes")
def curve_path_mode_toggle(t: T) -> None:
    """Toggle a bent arrow between Curved and Sharp via the style row Path group, check undo, plain Line tool groups
    (Path without Heads), and narrow-window overflow without page jump."""
    t.start()
    # Plain Line tool shows Path without Heads
    shape_tool(t, "line")
    t.settle(timeout=2, quiet=0.25)
    t.check(row_visible(t), "plain Line tool shows the style row")
    t.check(len(separators(t.frame())) == len(TOOL_PLAIN_LINE) - 1,
            "plain Line tool shows Path without Heads", str(separators(t.frame())))

    # Draw an arrow and bend it upward into a 3-point curve (default Curved)
    shape_tool(t, "arrow")
    t.draw([START, END], step=5)
    s = only_arrow(t, saved_doc(t))
    if s is None or len(s.pts) != 2:
        return
    to_smart_select(t)
    (x0, y0), (x1, y1) = s.pts
    t.click(*t.pt(x0 + (x1 - x0) * 0.25, y0 + (y1 - y0) * 0.25))
    t.settle(timeout=2, quiet=0.4)
    mid: Pt = ((x0 + x1) / 2, (y0 + y1) / 2)
    t.draw([mid, (mid[0], mid[1] - 75)], step=5)
    t.park_pointer()
    t.settle(timeout=2, quiet=0.25)
    s2 = only_arrow(t, saved_doc(t))
    if s2 is None or len(s2.pts) != 3:
        t.check(False, "arrow bent into 3 points", str(fmt(s2) if s2 else None))
        return
    t.check(s2.attrs.get("path", "curved") == "curved", "bent arrow defaults to curved path", str(s2.attrs))

    # Reselect the bent arrow and capture a band around the upper curve midpoint
    bend = s2.pts[1]
    t.click(*t.pt(bend[0], bend[1]))
    t.settle(timeout=2, quiet=0.35)
    bx, by = t.pt(bend[0], bend[1])
    sample_band = (bx - 80, by - 40, bx + 80, by + 60)
    curved_img = region(t.frame(), *sample_band).copy()

    # Click Sharp in the style row Path group
    t.check(len(separators(t.frame())) == len(LINEAR) - 1,
            "selected bent arrow shows Path and Heads groups", str(separators(t.frame())))
    press(t, LINEAR, "path_sharp")
    t.park_pointer()
    t.settle(timeout=2, quiet=0.25)
    sharp_img = region(t.frame(), *sample_band).copy()
    t.check(frame_diff(curved_img, sharp_img) > 100,
            "toggling Sharp visually changes the bent arrow path",
            f"diff={frame_diff(curved_img, sharp_img):.1f}")

    s3 = only_arrow(t, saved_doc(t))
    if s3 is not None:
        t.check(s3.attrs.get("path") == "sharp", "clicking Sharp saves path='sharp'", str(s3.attrs))

    # Undo restores path='curved'
    t.combo("ctrl+z")
    t.settle(timeout=2, quiet=0.25)
    s4 = only_arrow(t, saved_doc(t))
    if s4 is not None:
        t.check(s4.attrs.get("path", "curved") == "curved", "Ctrl+Z restores path='curved'", str(s4.attrs))

    # Verify narrow-window overflow still works without page jump
    t.click(*t.pt(bend[0], bend[1]))
    t.settle(timeout=2, quiet=0.35)
    page_before = t.find_page()
    t.set_output_size(640)
    t.settle(timeout=2, quiet=0.3)
    seps_narrow = separators(t.frame())
    t.check(0 < len(seps_narrow) < len(LINEAR) - 1,
            "narrow window overflows trailing groups into more menu", str(seps_narrow))
    page_after = t.find_page()
    if page_before is not None and page_after is not None:
        t.check(abs(page_after[1] - page_before[1]) <= 2,
                "narrow-window overflow keeps page top stable", f"{page_before[1]} -> {page_after[1]}")
    else:
        t.check(False, "page visible before and after resize", f"{page_before} -> {page_after}")
