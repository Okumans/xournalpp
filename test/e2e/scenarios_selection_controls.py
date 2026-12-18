"""The controls around an edit selection: corner/side resize handles, rotate handle on a stem, delete button.

Visuals are constant in screen pixels (8 px corner squares, 12x5 pills, 10 px rotate ring, 16 px delete button); the
tests locate them from pixels and drive them with real pointer input.
"""
import time

import numpy as np

from e2elib import Frame, Rect, StrokeSpec, T, bbox_of_mask, count_color, region, scenario

BOX: StrokeSpec = {"pts": [(260, 160), (460, 160), (460, 300), (260, 300), (260, 160)], "color": "#000000ff",
                   "width": 2.0}
SELECTION = (0x72, 0x9F, 0xCF)       # the fixed (accent-less) selection color
LEFT, TOP, RIGHT, BOTTOM = 258.0, 158.0, 462.0, 302.0   # the selection box: the stroke bounds plus a point of padding
DARK, LIGHT = "#333333", "#ffffff"


def open_selection(t: T, page: str, hover: bool = False) -> None:
    t.page_w = 800
    doc = t.fixture(width=800, height=480, bg=f"solid:{page}ff:plain", strokes=[{**BOX, "color": "#eceff4ff" if page == DARK else "#000000ff"}])
    t.launch(doc)
    t.park_pointer()
    frame = t.settle()
    if page == LIGHT:
        t.find_page()
    else:   # find_page() looks for a white page: locate the dark one by its color
        mask = np.abs(frame.astype(int) - np.array((0x33, 0x33, 0x33), dtype=int)).sum(axis=2) <= 6
        cols, rows = mask.sum(axis=0), mask.sum(axis=1)
        xs, ys = (cols >= 0.5 * cols.max()).nonzero()[0], (rows >= 0.5 * rows.max()).nonzero()[0]
        t.page_rect = (int(xs.min()), int(ys.min()), int(xs.max()), int(ys.max()))
    t.select_tool("rect")
    t.drag([t.pt(220, 120), t.pt(520, 340)], step=10)
    t.settle(timeout=2, quiet=0.2)
    if not hover:
        t.park_pointer()
        t.settle(timeout=2, quiet=0.3)


def page_rect(t: T) -> Rect:
    assert t.page_rect is not None
    return t.page_rect


def red_button(t: T, frame: Frame) -> tuple[int, int, int, int] | None:
    """Screen bbox of the delete button: the destructive colored pixels inside the page."""
    x0, y0, x1, y1 = page_rect(t)
    d = np.abs(frame[y0:y1, x0:x1].astype(int) - np.array((0xC0, 0x1C, 0x28), dtype=int)).sum(axis=2)
    box = bbox_of_mask(d <= 40)
    return None if box is None else (box[0] + x0, box[1] + y0, box[2] + x0, box[3] + y0)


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
    btn = red_button(t, frame)
    t.check(btn is not None and (btn[2] - btn[0]) >= 12, "the delete button is drawn in the destructive color",
            f"bbox={btn}")
    tr = t.pt(RIGHT, TOP)
    if btn:
        t.check(btn[0] > tr[0] and btn[3] < tr[1], "the delete button sits outside the top right corner",
                f"button={btn} corner={tr}")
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
    btn = red_button(t, frame)
    t.check(btn is not None and (btn[2] - btn[0]) >= 12, "the delete button is drawn in the destructive color",
            f"bbox={btn}")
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


@scenario("selection.delete_button_deletes", "selection")
def delete_deletes(t: T) -> None:
    open_selection(t, LIGHT)
    btn = red_button(t, snap_all(t, "before-delete"))
    t.check(btn is not None, "the delete button is on screen")
    if btn:
        t.click((btn[0] + btn[2]) / 2, (btn[1] + btn[3]) / 2)
        t.settle()
        t.save()
        t.check(len(t.doc().strokes) == 0, "clicking the delete button removes the selection",
                f"strokes left={len(t.doc().strokes)}")


@scenario("selection.controls_tour", "selection")
def controls_tour(t: T) -> None:
    """Hover each kind of handle, resize, rotate, then delete: paced for a screen recording."""
    open_selection(t, DARK)
    frame = t.settle(timeout=2, quiet=0.3)
    ring = rotate_handle(t, frame)
    btn = red_button(t, frame)
    t.check(btn is not None, "the delete button is on screen")
    stops = [t.pt(LEFT, TOP), t.pt((LEFT + RIGHT) / 2, TOP), t.pt(RIGHT, (TOP + BOTTOM) / 2), t.pt(RIGHT, BOTTOM), ring]
    if btn:
        stops.append(((btn[0] + btn[2]) // 2, (btn[1] + btn[3]) // 2))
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
    # the delete button follows the rotated box; find it again
    frame = t.settle(timeout=2, quiet=0.3)
    btn = red_button(t, frame)
    if btn:
        t.move((btn[0] + btn[2]) // 2, (btn[1] + btn[3]) // 2)
        time.sleep(0.5)
        t.click((btn[0] + btn[2]) // 2, (btn[1] + btn[3]) // 2)
    t.settle()
    t.save()
    t.check(len(t.doc().strokes) == 0, "the tour ends by deleting the selection", f"strokes left={len(t.doc().strokes)}")
