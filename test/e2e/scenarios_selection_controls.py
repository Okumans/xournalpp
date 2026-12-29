"""The controls around an edit selection: corner/side resize handles and a rotate handle on a stem.

Visuals are constant in screen pixels (8 px corner squares, 12x5 pills, 10 px rotate ring); the
tests locate them from pixels and drive them with real pointer input.
"""
import time

import numpy as np

from e2elib import Frame, Rect, StrokeSpec, T, count_color, frame_diff, region, scenario

BOX: StrokeSpec = {"pts": [(260, 160), (460, 160), (460, 300), (260, 300), (260, 160)], "color": "#000000ff",
                   "width": 2.0}
SELECTION = (0x72, 0x9F, 0xCF)       # the fixed (accent-less) selection color
LEFT, TOP, RIGHT, BOTTOM = 258.0, 158.0, 462.0, 302.0   # the selection box: the stroke bounds plus a point of padding
DARK, LIGHT = "#333333", "#ffffff"


def open_selection(t: T, page: str, hover: bool = False) -> None:
    t.page_w = 800
    doc = t.fixture(width=800, height=480, bg=f"solid:{page}ff:plain", strokes=[{**BOX, "color": "#eceff4ff" if page == DARK else "#000000ff"}])
    t.launch(doc)
    t.select_tool("rect")
    t.park_pointer()
    frame = t.settle()
    if page == LIGHT:
        t.find_page()
    else:   # find_page() looks for a white page: locate the dark one by its color
        mask = np.abs(frame.astype(int) - np.array((0x33, 0x33, 0x33), dtype=int)).sum(axis=2) <= 6
        cols, rows = mask.sum(axis=0), mask.sum(axis=1)
        xs, ys = (cols >= 0.5 * cols.max()).nonzero()[0], (rows >= 0.5 * rows.max()).nonzero()[0]
        t.page_rect = (int(xs.min()), int(ys.min()), int(xs.max()), int(ys.max()))
    t.drag([t.pt(220, 120), t.pt(520, 340)], step=10)
    t.settle(timeout=2, quiet=0.2)
    if not hover:
        t.park_pointer()
        t.settle(timeout=2, quiet=0.3)


def page_rect(t: T) -> Rect:
    assert t.page_rect is not None
    return t.page_rect


def rotate_handle(t: T, frame: Frame, grown: float = 0) -> tuple[int, int]:
    """Center of the rotate ring: the topmost selection colored pixel in the column above the box's middle."""
    cx, ty = t.pt((LEFT + RIGHT + grown) / 2, TOP)
    page_top = page_rect(t)[1]
    col = np.abs(frame[page_top : ty - 6, cx].astype(int) - np.array(SELECTION, dtype=int)).sum(axis=1) <= 60
    top = page_top + int(np.nonzero(col)[0].min())
    return cx, top + round(5 * t.scale)


def snap_all(t: T, name: str) -> Frame:
    frame = t.settle(timeout=2, quiet=0.3)
    t.snap(name, frame)
    return frame


@scenario("selection.controls_dark_page", "selection")
def controls_dark(t: T) -> None:
    open_selection(t, DARK)
    frame = snap_all(t, "controls-dark")
    tr = t.pt(RIGHT, TOP)
    ring = rotate_handle(t, frame)
    t.check(ring[1] < t.pt(0, TOP)[1] - 12, "the rotate handle floats above the top edge", f"ring={ring}")

    def face(f: Frame) -> int:
        """White face pixels of the corner handle (the pointer hides part of the accent fill once hovered)."""
        return count_color(region(f, tr[0] - 8, tr[1] - 8, tr[0] + 8, tr[1] + 8), (255, 255, 255), tol=12)

    before = face(frame)
    t.check(before >= 10, "resize handles have a white face on a dark page", f"{before} px")
    t.move(*tr)
    time.sleep(0.2)
    hovered = snap_all(t, "controls-dark-hover")
    t.check(face(hovered) < before - 6, "the handle under the pointer is filled with the selection color",
            f"white {before} -> {face(hovered)} px")


@scenario("selection.controls_light_page", "selection")
def controls_light(t: T) -> None:
    open_selection(t, LIGHT)
    frame = snap_all(t, "controls-light")
    for name, (px, py) in {"top-left": (LEFT, TOP), "bottom-right": (RIGHT, BOTTOM)}.items():
        x, y = t.pt(px, py)
        patch = region(frame, x - 6, y - 6, x + 6, y + 6)
        bluish = int(((patch[..., 2].astype(int) - patch[..., 0].astype(int)) > 40).sum())
        t.check(count_color(patch, (255, 255, 255), tol=6) >= 10 and bluish >= 15,
                f"the {name} corner handle is a light square with a selection colored outline",
                f"white={count_color(patch, (255, 255, 255), tol=6)} bluish={bluish}")


@scenario("selection.corner_handle_resizes", "selection")
def corner_resizes(t: T) -> None:
    open_selection(t, LIGHT)
    x, y = t.pt(RIGHT, BOTTOM)
    t.drag([(x, y), (x + 60 * t.scale, y + 40 * t.scale)], step=6)
    t.settle()
    t.park_pointer()
    t.key("Escape")
    t.settle()
    t.save()
    x0, y0, x1, y1 = t.doc().strokes[0].bbox
    t.check(abs((x1 - x0) - 260) < 6 and abs((y1 - y0) - 180) < 6, "dragging the corner handle scales the selection",
            f"size={x1 - x0:.0f}x{y1 - y0:.0f}")


@scenario("selection.side_handle_resizes", "selection")
def side_resizes(t: T) -> None:
    open_selection(t, LIGHT)
    x, y = t.pt(RIGHT, (TOP + BOTTOM) / 2)
    t.drag([(x, y), (x + 50 * t.scale, y)], step=6)
    t.settle()
    t.park_pointer()
    t.key("Escape")
    t.settle()
    t.save()
    x0, y0, x1, y1 = t.doc().strokes[0].bbox
    t.check(abs((x1 - x0) - 250) < 6 and abs((y1 - y0) - 140) < 6, "dragging a side handle scales one axis only",
            f"size={x1 - x0:.0f}x{y1 - y0:.0f}")


@scenario("selection.rotate_handle_rotates", "selection")
def rotate_rotates(t: T) -> None:
    open_selection(t, LIGHT)
    frame = snap_all(t, "before-rotate")
    hx, hy = rotate_handle(t, frame)
    cx, cy = t.pt((LEFT + RIGHT) / 2, (TOP + BOTTOM) / 2)
    r = cy - hy
    # a quarter turn clockwise: from straight above the center to straight right of it
    t.drag([(hx, hy), (cx + r * 0.7, cy - r * 0.7), (cx + r, cy)], step=6)
    snap_all(t, "after-rotate")
    t.park_pointer()
    t.key("Escape")
    t.settle()
    t.save()
    x0, y0, x1, y1 = t.doc().strokes[0].bbox
    t.check(abs((x1 - x0) - 140) < 12 and abs((y1 - y0) - 200) < 12, "dragging the rotate handle turns the selection",
            f"size={x1 - x0:.0f}x{y1 - y0:.0f}")


@scenario("selection.delete_key_deletes", "selection")
def delete_key_deletes(t: T) -> None:
    """There is no delete button: the Delete key removes the selection, and one Ctrl+Z brings it back."""
    open_selection(t, LIGHT)
    frame = snap_all(t, "before-delete")
    red = np.abs(frame.astype(int) - np.array((0xC0, 0x1C, 0x28), dtype=int)).sum(axis=2) <= 40
    x0, y0, x1, y1 = page_rect(t)
    t.check(int(red[y0 + 6 : y1 - 6, x0 + 6 : x1 - 6].sum()) == 0, "no destructive-colored button is drawn")
    t.key("Delete")
    t.settle()
    t.save()
    t.check(len(t.doc().strokes) == 0, "the Delete key removes the selection", f"strokes left={len(t.doc().strokes)}")
    t.combo("ctrl+z")
    t.settle()
    t.save()
    t.check(len(t.doc().strokes) == 1, "one undo brings the stroke back", f"strokes={len(t.doc().strokes)}")


@scenario("selection.controls_tour", "selection")
def controls_tour(t: T) -> None:
    """Hover each kind of handle, resize, rotate, then delete with the Delete key: paced for a screen recording."""
    open_selection(t, DARK)
    frame = t.settle(timeout=2, quiet=0.3)
    ring = rotate_handle(t, frame)
    stops = [t.pt(LEFT, TOP), t.pt((LEFT + RIGHT) / 2, TOP), t.pt(RIGHT, (TOP + BOTTOM) / 2), t.pt(RIGHT, BOTTOM), ring]
    for x, y in stops:
        t.move(x, y)
        time.sleep(0.45)
    # resize from the bottom right corner
    x, y = t.pt(RIGHT, BOTTOM)
    t.drag([(x, y), (x + 70 * t.scale, y + 40 * t.scale)], step=3, delay=0.02)
    time.sleep(0.5)
    # rotate by about 30 degrees
    frame = t.settle(timeout=2, quiet=0.3)
    hx, hy = rotate_handle(t, frame, grown=70)
    cx, cy = t.pt((LEFT + RIGHT + 70) / 2, (TOP + BOTTOM + 40) / 2)
    r = cy - hy
    t.drag([(hx, hy), (cx + r * 0.5, cy - r * 0.87)], step=3, delay=0.02)
    time.sleep(0.6)
    t.settle(timeout=2, quiet=0.3)
    t.key("Delete")
    t.settle()
    t.save()
    t.check(len(t.doc().strokes) == 0, "the tour ends by deleting the selection", f"strokes left={len(t.doc().strokes)}")


def square(x: float, y: float, color: str, side: float = 60) -> StrokeSpec:
    pts = [(x, y), (x + side, y), (x + side, y + side), (x, y + side), (x, y)]
    return {"pts": pts, "color": color, "width": 2.0}


@scenario("selection.smart_shift_click", "selection")
def smart_shift_click(t: T) -> None:
    """Smart Select: Shift+click adds an object, also one inside the selection frame; elsewhere nothing changes."""
    colors = ("#000000ff", "#ff0000ff", "#0000ffff")
    t.start(strokes=[square(150, 150, colors[0]), square(300, 150, colors[1]), square(450, 150, colors[2])])
    t.tool("select")
    t.find_page()
    t.click(*t.pt(150, 180))        # the left edge of the first square
    t.mod_down("shift")
    t.click(*t.pt(510, 180))        # the right edge of the third one
    t.settle(timeout=2, quiet=0.15)
    t.click(*t.pt(300, 180))        # the second one, which lies inside the frame now
    t.click(*t.pt(420, 300))        # empty paper
    t.click(*t.pt(150, 180))        # a selected one
    t.mod_up("shift")
    t.settle(timeout=2, quiet=0.15)
    t.snap("all-three")
    t.key("Down", ["shift"])        # nudge: what is selected moves
    t.settle(timeout=2, quiet=0.15)
    t.save()
    tops = [s.bbox[1] for s in t.doc().strokes]
    t.check(len(tops) == 3 and all(y > 155 for y in tops), "all three squares are selected and move", f"tops={tops}")
    t.check(max(tops) - min(tops) < 0.5, "they move together", f"tops={tops}")


def lefts(t: T) -> list[float]:
    t.save()
    return [s.bbox[0] for s in t.doc().strokes]


def select_three(t: T) -> None:
    """Three squares which are apart enough not to be one handwriting, all selected."""
    t.start(strokes=[square(150, 100, "#000000ff"), square(300, 190, "#ff0000ff"), square(450, 280, "#0000ffff")])
    t.select_tool("rect")
    t.find_page()
    t.drag([t.pt(120, 70), t.pt(540, 370)], step=10)
    t.settle(timeout=2, quiet=0.2)


@scenario("arrange.align_keys", "selection")
def align_keys(t: T) -> None:
    """Alt+A lines the selection up on the left as one undo step; Alt+V opens no menu, it centres in the middle."""
    select_three(t)
    before = lefts(t)
    t.key("a", ["alt"])
    t.settle(timeout=2, quiet=0.2)
    t.snap("left")
    after = lefts(t)
    t.check(max(after) - min(after) < 0.5 and abs(after[0] - before[0]) < 0.5, "left edges line up", f"{after}")
    t.combo("ctrl+z")
    t.settle()
    t.check(lefts(t) == before, "one undo takes the alignment back", f"{lefts(t)} != {before}")
    t.key("v", ["alt"])
    t.settle(timeout=2, quiet=0.2)
    t.snap("middle")
    t.save()
    tops = [s.bbox[1] for s in t.doc().strokes]
    t.check(max(tops) - min(tops) < 0.5, "Alt+V lines up the middles", f"{tops}")


@scenario("arrange.space_keys", "selection")
def space_keys(t: T) -> None:
    """Alt+Shift+H gives equal spaces across, Alt+Shift+V down; each is one undo step and the outer two stay."""
    boxes = [square(150, 100, "#000000ff"), square(230, 300, "#ff0000ff", 40), square(450, 330, "#0000ffff")]
    t.start(strokes=boxes)
    t.select_tool("rect")
    t.find_page()
    t.drag([t.pt(120, 70), t.pt(540, 420)], step=10)
    t.settle(timeout=2, quiet=0.2)
    before = lefts(t)
    t.key("h", ["alt", "shift"])
    t.settle(timeout=2, quiet=0.2)
    t.snap("across")
    after = lefts(t)
    # The boxes of the strokes count without their line width: 210 to 450, less 40, in two halves
    t.check(abs(after[1] - before[1] - 80) < 0.5, "the middle one has equal spaces", f"{before} -> {after}")
    t.check(abs(after[0] - before[0]) < 0.01 and abs(after[2] - before[2]) < 0.01, "the outer two stay", f"{after}")
    t.key("v", ["alt", "shift"])
    t.settle(timeout=2, quiet=0.2)
    t.snap("down")
    t.save()
    tops = [s.bbox[1] for s in t.doc().strokes]
    t.check(abs(tops[1] - tops[0] - 125) < 0.5, "equal spaces down", f"{tops}")
    t.combo("ctrl+z")
    t.combo("ctrl+z")
    t.settle()
    t.check(lefts(t) == before, "two undos take both back", f"{lefts(t)} != {before}")


@scenario("arrange.align_palette", "selection")
def align_palette(t: T) -> None:
    """The command palette has the entries of the submenu."""
    select_three(t)
    t.combo("ctrl+k")
    t.settle()
    t.type("align right")
    t.settle()
    t.snap("palette")
    t.key("Return")
    t.settle()
    after = lefts(t)
    t.check(max(after) - min(after) < 0.5 and after[0] > 440, "Align Right from the palette", f"{after}")


@scenario("arrange.align_alt_without_selection", "selection")
def align_alt_idle(t: T) -> None:
    """Without a selection Alt with a letter of the commands does nothing: no menu opens."""
    t.start(strokes=[square(150, 100, "#000000ff")])
    t.tool("select")
    t.find_page()
    t.park_pointer()
    before = t.settle(timeout=2, quiet=0.3)
    for key in "ahdwvsb":
        t.key(key, ["alt"])
    for key in "hv":
        t.key(key, ["alt", "shift"])
    after = t.settle(timeout=2, quiet=0.3)
    t.snap("after", after)
    t.check(frame_diff(before, after) < 200, "nothing on the screen changes", f"{frame_diff(before, after)} px")
    t.check(lefts(t)[0] < 151, "nothing moves", "")


@scenario("arrange.align_alt_while_typing", "selection")
def align_alt_typing(t: T) -> None:
    """While a text is edited, Alt with a letter of the align commands opens no menu and ends nothing."""
    t.start()
    t.tool("text")
    t.find_page()
    t.click(*t.pt(250, 200))
    t.settle(timeout=2, quiet=0.15)
    t.type("ab")
    for key in "ahdwvsb":
        t.key(key, ["alt"])
    for key in "hv":
        t.key(key, ["alt", "shift"])
    t.settle(timeout=2, quiet=0.2)
    t.snap("editing")
    t.type("cd")
    t.settle(timeout=2, quiet=0.2)
    t.key("Escape")
    t.settle()
    t.save()
    texts = [x.text for x in t.doc().texts]
    t.check(texts == ["abcd"], "the text goes on as typed", f"{texts}")
