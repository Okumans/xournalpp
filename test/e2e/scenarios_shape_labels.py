"""Shape labels: with a select tool, a double-click on a shape (its outline, or the empty inside of a hollow one)
types a centred label into it. A click on the label text selects the shape. Esc or a click outside commits, an
empty text removes the label, the box grows to fit on commit, and one undo step restores text and size. With the pen
a double-click still draws dots."""
import numpy as np

from e2elib import Doc, ShapeItem, T, bbox_of_mask, region, scenario
from scenarios_shapes import click_then_delete, fmt, saved_doc, shape_tool, to_smart_select

LONG = "one two three four five six seven eight nine ten eleven twelve"


def draw_rectangle(t: T, x0: float = 300, y0: float = 200, x1: float = 500, y1: float = 260) -> ShapeItem | None:
    """Start, draw a hollow rectangle with the Shape tool, save, and return it as saved."""
    t.start()
    shape_tool(t, "rectangle")
    t.draw([(x0, y0), (x1, y1)], step=5)
    d = saved_doc(t)
    t.check(len(d.shapes) == 1, "one rectangle drawn", str([fmt(s) for s in d.shapes]))
    return d.shapes[0] if d.shapes else None


def double_click(t: T, x: float, y: float) -> None:
    """Double-click at page point (x, y)."""
    t.click(*t.pt(x, y), count=2)
    t.settle(timeout=2, quiet=0.25)


def type_label(t: T, text: str, snap: str | None = None) -> None:
    """Type into the open label editor, optionally take a screenshot, and commit with Esc."""
    t.type(text)
    t.settle(timeout=2, quiet=0.25)
    if snap:
        t.snap(snap)
    t.key("Escape")
    t.settle(timeout=2, quiet=0.25)


def only_shape(t: T, d: Doc) -> ShapeItem | None:
    t.check(len(d.shapes) == 1, "still exactly one shape", str([fmt(s) for s in d.shapes]))
    return d.shapes[0] if d.shapes else None


def ink_box(t: T, s: ShapeItem) -> tuple[float, float, float, float] | None:
    """Screen box of the dark pixels strictly inside the frame of closed shape `s` (its label), or None."""
    x0, y0, x1, y1 = s.bbox
    (sx0, sy0), (sx1, sy1) = t.pt(x0, y0), t.pt(x1, y1)
    inset = 6
    patch = region(t.frame(), sx0 + inset, sy0 + inset, sx1 - inset, sy1 - inset)
    box = bbox_of_mask(np.asarray(patch.sum(axis=2) < 300))
    if box is None:
        return None
    bx0, by0, bx1, by1 = box
    return sx0 + inset + bx0, sy0 + inset + by0, sx0 + inset + bx1, sy0 + inset + by1


def check_centred(t: T, s: ShapeItem) -> None:
    box = ink_box(t, s)
    t.check(box is not None, "the label is drawn inside the shape")
    if box is None:
        return
    cx, cy = t.pt(s.x, s.y)
    mx, my = (box[0] + box[2]) / 2, (box[1] + box[3]) / 2
    t.check(abs(mx - cx) <= 4 and abs(my - cy) <= 4, "the label is centred in the shape (within 4 px)",
            f"ink centre=({mx:.0f},{my:.0f}) shape centre=({cx},{cy}) ink={box}")


# --------------------------------------------------------------------------------------------------------------
@scenario("shape.default_font_of_label_and_text", "shapes")
def default_font_of_label_and_text(t: T) -> None:
    """A configuration without a saved font writes shape labels and new text in the shipped Excalifont."""
    t.start(settings={"font": ""})
    shape_tool(t, "rectangle")
    t.draw([(300, 150), (520, 250)], step=5)
    to_smart_select(t)
    d = saved_doc(t)
    if not t.check(len(d.shapes) == 1, "one rectangle drawn", str([fmt(s) for s in d.shapes])):
        return
    double_click(t, d.shapes[0].x, d.shapes[0].y)
    type_label(t, "A labelled shape")
    t.tool("text")
    t.settle(timeout=2, quiet=0.25)
    t.find_page()
    t.click(*t.pt(300, 320))
    t.settle(timeout=2, quiet=0.25)
    type_label(t, "Handwritten by default: 123 ABC abc")
    t.tool("select")
    t.park_pointer()
    t.settle(timeout=2, quiet=0.3)
    t.snap("default-font")
    d = saved_doc(t)
    t.check([(x.font, x.size) for x in d.texts] == [("Excalifont", 12.0)], "the new text is saved in Excalifont 12",
            str([(x.font, x.size) for x in d.texts]))
    fonts = [s.label_attrs.get("font") for s in d.shapes]
    t.check(fonts == ["Excalifont"], "the new label is saved in Excalifont", str(fonts))


@scenario("shape.double_click_rect_edits_label", "shapes")
def double_click_rect_edits_label(t: T) -> None:
    """Smart Select, double-click the rectangle's outline, type: the saved shape carries the label."""
    s = draw_rectangle(t)
    if not s:
        return
    to_smart_select(t)
    double_click(t, s.x, s.bbox[1])
    type_label(t, "Hello")
    s = only_shape(t, saved_doc(t))
    t.check(s is not None and s.label == "Hello", "<label> is \"Hello\"", str(s and s.label))
    t.check(s is not None and "align" not in s.label_attrs, "the label is centre aligned (no align attribute)",
            str(s and s.label_attrs))
    t.snap("committed")


@scenario("shape.double_click_hollow_center_edits_label", "shapes")
def double_click_hollow_center_edits_label(t: T) -> None:
    """A double-click in the empty centre of a hollow rectangle edits its label (a single click there selects
    nothing). The text is centred in the box."""
    s = draw_rectangle(t)
    if not s:
        return
    to_smart_select(t)
    double_click(t, s.x, s.y)
    type_label(t, "Hello", snap="label-editing")
    t.park_pointer()
    t.settle(timeout=2, quiet=0.3)
    t.snap("label-committed")
    d = saved_doc(t)
    s = only_shape(t, d)
    t.check(s is not None and s.label == "Hello", "<label> is \"Hello\"", str(s and s.label))
    if s:
        check_centred(t, s)


@scenario("shape.label_with_select_rect_tool", "shapes")
def label_with_select_rect_tool(t: T) -> None:
    """The rectangle-select tool also edits labels on a double-click, and its release selects nothing."""
    s = draw_rectangle(t)
    if not s:
        return
    t.select_tool("rect")
    t.park_pointer()
    t.settle(timeout=2, quiet=0.2)
    t.find_page()
    double_click(t, s.x, s.y)
    type_label(t, "Rect tool")
    s = only_shape(t, saved_doc(t))
    t.check(s is not None and s.label == "Rect tool", "<label> is \"Rect tool\"", str(s and s.label))


@scenario("shape.label_undo_redo", "shapes")
def label_undo_redo(t: T) -> None:
    """A long label grows the box on commit; one undo restores no label and the old height, redo brings both back."""
    s = draw_rectangle(t, 300, 200, 420, 230)
    if not s:
        return
    h0 = s.h
    to_smart_select(t)
    double_click(t, s.x, s.y)
    type_label(t, LONG)
    s = only_shape(t, saved_doc(t))
    if not s:
        return
    t.check(s.label == LONG, "the long label is saved", str(s.label))
    t.check(s.h > h0 + 5, "the box grew to fit the label", f"h {h0:.1f} -> {s.h:.1f}")
    h1 = s.h
    t.combo("ctrl+z")
    t.settle(timeout=2, quiet=0.25)
    s = only_shape(t, saved_doc(t))
    t.check(s is not None and s.label is None, "one undo removes the label", str(s and s.label))
    t.check(s is not None and abs(s.h - h0) < 0.01, "... and restores the height in the same step",
            f"h={s and s.h} expected {h0}")
    t.combo("ctrl+y")
    t.settle(timeout=2, quiet=0.25)
    s = only_shape(t, saved_doc(t))
    t.check(s is not None and s.label == LONG, "redo brings the label back", str(s and s.label))
    t.check(s is not None and abs(s.h - h1) < 0.01, "... with the grown height", f"h={s and s.h} expected {h1}")


@scenario("shape.label_empty_removes", "shapes")
def label_empty_removes(t: T) -> None:
    """Deleting all the text of a label removes it; one undo puts it back. Opening and closing changes nothing."""
    s = draw_rectangle(t)
    if not s:
        return
    to_smart_select(t)
    double_click(t, s.x, s.y)
    type_label(t, "Hello")
    s = only_shape(t, saved_doc(t))
    t.check(s is not None and s.label == "Hello", "the label is saved", str(s and s.label))
    if not s:
        return

    double_click(t, s.x, s.y)
    t.key("Escape")                       # no change: no undo step
    t.settle(timeout=2, quiet=0.25)
    double_click(t, s.x, s.y)
    t.combo("ctrl+a")
    t.key("BackSpace")
    t.key("Escape")
    t.settle(timeout=2, quiet=0.25)
    s = only_shape(t, saved_doc(t))
    t.check(s is not None and s.label is None, "an emptied label is removed", str(s and s.label))
    t.combo("ctrl+z")
    t.settle(timeout=2, quiet=0.25)
    s = only_shape(t, saved_doc(t))
    t.check(s is not None and s.label == "Hello", "one undo returns the old label (the no-op edit added no step)",
            str(s and s.label))


@scenario("shape.double_click_arrow_label", "shapes")
def double_click_arrow_label(t: T) -> None:
    """A double-click on an arrow types a label at its midpoint."""
    t.start()
    shape_tool(t, "arrow")
    t.draw([(200, 300), (500, 300)], step=5)
    d = saved_doc(t)
    t.check(len(d.shapes) == 1 and d.shapes[0].kind == "arrow", "one arrow drawn", str([fmt(s) for s in d.shapes]))
    if not d.shapes:
        return
    (ax, ay), (bx, by) = d.shapes[0].pts[0], d.shapes[0].pts[-1]
    to_smart_select(t)
    double_click(t, (ax + bx) / 2, (ay + by) / 2)
    type_label(t, "go")
    t.park_pointer()
    t.settle(timeout=2, quiet=0.3)
    t.snap("arrow-label")
    s = only_shape(t, saved_doc(t))
    t.check(s is not None and s.label == "go", "<label> of the arrow is \"go\"", str(s and s.label))


@scenario("shape.pen_double_click_draws_dots", "shapes")
def pen_double_click_draws_dots(t: T) -> None:
    """Owner rule: with the pen, a double-click inside a shape draws dots and opens no label editor."""
    s = draw_rectangle(t)
    if not s:
        return
    t.key("p")
    t.settle(timeout=2, quiet=0.12)
    t.find_page()
    double_click(t, s.x, s.y)
    d = saved_doc(t)
    s = only_shape(t, d)
    t.check(s is not None and s.label is None, "no label", str(s and s.label))
    t.check(len(d.strokes) >= 1, "the pen drew dots", f"strokes={len(d.strokes)}")


@scenario("shape.label_text_box_on_top_wins", "shapes")
def label_text_box_on_top_wins(t: T) -> None:
    """A text box lying over a shape is what a double-click edits, not the shape's label."""
    s = draw_rectangle(t, 300, 200, 500, 300)
    if not s:
        return
    t.tool("text")
    t.find_page()
    t.click(*t.pt(s.x - 20, s.y))
    t.settle(timeout=2, quiet=0.2)
    t.type("Top")
    t.key("Escape")
    t.settle(timeout=2, quiet=0.2)
    d = saved_doc(t)
    t.check(len(d.texts) == 1, "a text box over the rectangle", str([x.text for x in d.texts]))
    if not d.texts:
        return
    to_smart_select(t)
    tx = d.texts[0]
    double_click(t, tx.x + 8, tx.y + 8)
    t.type("Edited")                      # the double-click selected the word: typing replaces it
    t.key("Escape")
    t.settle(timeout=2, quiet=0.25)
    d = saved_doc(t)
    s = only_shape(t, d)
    t.check(s is not None and s.label is None, "the shape got no label", str(s and s.label))
    t.check(len(d.texts) == 1 and d.texts[0].text == "Edited", "the text box was edited",
            str([x.text for x in d.texts]))


@scenario("shape.label_survives_save_reload", "shapes")
def label_survives_save_reload(t: T) -> None:
    """A label is saved, drawn after reopening the file, and can be edited again."""
    s = draw_rectangle(t)
    if not s:
        return
    to_smart_select(t)
    double_click(t, s.x, s.y)
    type_label(t, "Hello")
    s = only_shape(t, saved_doc(t))
    if not s:
        return
    path = t.doc_path
    t.quit_discard()
    t.check(t.wait_exit(), "the app quits (nothing unsaved)")
    t.launch(path)
    t.park_pointer()
    t.settle()
    t.find_page()
    check_centred(t, s)
    t.snap("reopened")
    to_smart_select(t)
    double_click(t, s.x, s.y)
    t.key("End")
    type_label(t, " again")
    s = only_shape(t, saved_doc(t))
    t.check(s is not None and s.label == "Hello again", "the reopened label is edited in place", str(s and s.label))


@scenario("shape.click_label_text_selects_shape", "shapes")
def click_label_text_selects_shape(t: T) -> None:
    """A click on the label text of a hollow rectangle selects it; the empty inside away from the text still selects
    nothing."""
    s = draw_rectangle(t, 300, 200, 500, 300)
    if not s:
        return
    to_smart_select(t)
    double_click(t, s.x, s.bbox[1])
    type_label(t, "Hello")
    s = only_shape(t, saved_doc(t))
    if not s:
        return
    t.park_pointer()
    t.settle(timeout=2, quiet=0.2)
    d = click_then_delete(t, s.bbox[0] + 20, s.y)
    t.check(len(d.shapes) == 1, "a click in the empty inside, away from the text, selects nothing",
            str([fmt(x) for x in d.shapes]))
    d = click_then_delete(t, s.x + 5, s.y)
    t.check(len(d.shapes) == 0, "a click on the label text selects the rectangle (Delete removed it)",
            str([fmt(x) for x in d.shapes]))


@scenario("shape.click_arrow_label_text_selects_arrow", "shapes")
def click_arrow_label_text_selects_arrow(t: T) -> None:
    """A click on an arrow's label text, away from the line and its midpoint, selects the arrow."""
    t.start()
    shape_tool(t, "arrow")
    t.draw([(200, 300), (500, 300)], step=5)
    d = saved_doc(t)
    t.check(len(d.shapes) == 1 and d.shapes[0].kind == "arrow", "one arrow drawn", str([fmt(s) for s in d.shapes]))
    if not d.shapes:
        return
    (ax, ay), (bx, by) = d.shapes[0].pts[0], d.shapes[0].pts[-1]
    mx, my = (ax + bx) / 2, (ay + by) / 2
    to_smart_select(t)
    double_click(t, mx, my)
    # Three lines: the top one lies well beyond the line's click tolerance
    t.type("far away")
    t.key("Return")
    t.type("far away")
    t.key("Return")
    type_label(t, "far away")
    s = only_shape(t, saved_doc(t))
    t.check(s is not None and s.label is not None and s.label.count("far away") == 3, "a three-line label",
            str(s and s.label))
    t.park_pointer()
    t.settle(timeout=2, quiet=0.2)
    d = click_then_delete(t, mx, my - 40)
    t.check(len(d.shapes) == 1, "a click above the label selects nothing", str([fmt(x) for x in d.shapes]))
    d = click_then_delete(t, mx + 15, my - 15)
    t.check(len(d.shapes) == 0, "a click on the label text selects the arrow (Delete removed it)",
            str([fmt(x) for x in d.shapes]))


@scenario("shape.resize_clamped_by_label", "shapes")
def resize_clamped_by_label(t: T) -> None:
    """Dragging the bottom handle of a labelled rectangle far up stops where the label still fits; a mid-drag
    screenshot shows wrapped, unsquashed text."""
    s = draw_rectangle(t, 280, 180, 440, 290)
    if not s:
        return
    to_smart_select(t)
    double_click(t, s.x, s.y)
    type_label(t, LONG)
    s = only_shape(t, saved_doc(t))
    if not s:
        return
    h_with_label = s.h

    # Select the rectangle by clicking its outline
    t.click(*t.pt(s.x, s.bbox[1]))
    t.settle(timeout=2, quiet=0.2)

    # Grab the bottom-middle resize handle and drag far above the top edge
    hx, hy = t.pt(s.x, s.bbox[3])
    tx, ty = t.pt(s.x, s.bbox[1] + 5)
    t.move(hx, hy)
    t.down("left")
    n = 12
    for i in range(1, n + 1):
        t.move(hx, hy + (ty - hy) * i / n)
    t.settle(timeout=2, quiet=0.2)
    t.snap("mid-drag")
    t.up("left")
    t.settle(timeout=2, quiet=0.25)

    # Clear selection so the shape is finalized and saved
    t.click(*t.pt(50, 50))
    t.settle(timeout=2, quiet=0.25)
    s_after = only_shape(t, saved_doc(t))
    t.check(s_after is not None and s_after.h >= 25.0 and s_after.h <= h_with_label + 1.0,
            "height clamped where the label still fits (not crushed, did not grow)",
            f"h_before={h_with_label:.1f} h_after={s_after and s_after.h:.1f}")
    if not s_after:
        return

    # One Ctrl+Z restores the exact pre-resize height
    t.combo("ctrl+z")
    t.settle(timeout=2, quiet=0.25)
    s_undone = only_shape(t, saved_doc(t))
    t.check(s_undone is not None and abs(s_undone.h - h_with_label) <= 0.5,
            "single Ctrl+Z restores exact pre-resize height",
            f"h_before={h_with_label:.1f} h_undone={s_undone and s_undone.h:.1f}")

    # Redo back to clamped height, then enlarge downward immediately (no dead zone)
    t.combo("ctrl+y")
    t.settle(timeout=2, quiet=0.25)
    s_redone = only_shape(t, saved_doc(t))
    if not s_redone:
        return
    t.click(*t.pt(s_redone.x, s_redone.bbox[1]))
    t.settle(timeout=2, quiet=0.2)
    ehx, ehy = t.pt(s_redone.x, s_redone.bbox[3])
    t.move(ehx, ehy)
    t.down("left")
    for i in range(1, 7):
        t.move(ehx, ehy + 60.0 * i / 6)
    t.up("left")
    t.settle(timeout=2, quiet=0.25)
    t.click(*t.pt(50, 50))
    t.settle(timeout=2, quiet=0.25)
    s_enlarged = only_shape(t, saved_doc(t))
    t.check(s_enlarged is not None and s_enlarged.h > s_after.h + 30.0,
            "enlarging after clamp has no dead zone",
            f"h_clamped={s_after.h:.1f} h_enlarged={s_enlarged and s_enlarged.h:.1f}")

