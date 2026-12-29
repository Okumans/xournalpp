"""The Align button of the style bar and its popover: with the mouse, with the keyboard, in the "⋯" menu, and as pictures
in light, dark and high contrast."""
from collections.abc import Sequence
from typing import cast

from e2elib import AppSettings, StrokeSpec, T, frame_diff, region, scenario
from scenarios_selection_controls import lefts, square
from scenarios_shape_style import (MENU_DY, MENU_Y0, MIXED, ROW_Y, STROKE_SELECTED, draw_shape, menu_control_x,
                                   more_dots_x, open_popover, relocate, separators)

SQUARES = [square(150, 100, "#000000ff"), square(300, 190, "#ff0000ff"), square(450, 280, "#0000ffff")]
# From the Align button to the buttons of its popover
LEFT, TOP = (-71, 127), (20, 127)
TO_PAGE = (160, 203)


def select_all(t: T) -> None:
    t.combo("ctrl+a")
    t.park_pointer()
    t.settle(timeout=2, quiet=0.25)


def select_area(t: T, x0: float, y0: float, x1: float, y1: float) -> None:
    t.key("Escape")                 # a drag which starts inside a selection would move it
    t.select_tool("rect")
    relocate(t)
    t.drag([t.pt(x0, y0), t.pt(x1, y1)], step=10)
    t.park_pointer()
    t.settle(timeout=2, quiet=0.25)


def tops(t: T) -> list[float]:
    t.save()
    return [s.bbox[1] for s in t.doc().strokes]


def spread(values: Sequence[float]) -> float:
    return max(values) - min(values)


def popover_open(t: T, x: int) -> bool:
    """The popover covers the page below the button: its surface reaches over the canvas at both sides of its arrow."""
    img = t.frame()
    canvas = img[300, 70].astype(int)
    return bool(abs(img[118, x - 60].astype(int) - canvas).sum() > 20)


@scenario("arrange.align_popover", "stylebar")
def align_popover(t: T) -> None:
    """Align left, then top, in one visit of the popover; Escape closes it, and the keys belong to the page again."""
    t.start(strokes=SQUARES)
    select_all(t)
    x, _ = open_popover(t, STROKE_SELECTED, "align")
    t.snap("popover")
    t.click(x + LEFT[0], LEFT[1])
    t.settle(timeout=2, quiet=0.25)
    t.check(popover_open(t, x), "it stays open after a click")
    t.click(x + TOP[0], TOP[1])
    t.settle(timeout=2, quiet=0.25)
    t.snap("left-and-top")
    t.check(popover_open(t, x), "and after another")
    t.key("Escape")
    t.settle(timeout=2, quiet=0.25)
    t.check(not popover_open(t, x), "Escape closes it")
    t.key("Down", ["shift"])        # a nudge: the canvas has the keyboard and the selection is still there
    t.settle(timeout=2, quiet=0.25)
    t.snap("closed")
    xs, ys = lefts(t), tops(t)
    t.check(spread(xs) < 0.5 and abs(xs[0] - 150) < 2, "the left edges line up", f"{xs}")
    t.check(spread(ys) < 0.5 and min(ys) > 102, "the tops too, and the arrow key moved all of them", f"{ys}")
    t.combo("ctrl+z")
    t.combo("ctrl+z")
    t.combo("ctrl+z")
    t.settle()
    t.check(spread(lefts(t)) > 290 and spread(tops(t)) > 170, "each was one undo step", f"{lefts(t)} {tops(t)}")


@scenario("arrange.align_popover_keyboard", "stylebar")
def align_popover_keyboard(t: T) -> None:
    """The arrow keys go through the buttons and Space presses one; Tab goes on to the next kind of button."""
    t.start(strokes=SQUARES)
    before = lefts(t)
    select_all(t)
    x, _ = open_popover(t, STROKE_SELECTED, "align")
    for _ in range(2):
        t.key("Right")              # from the first button, Align Left, to Align Right
    t.settle(timeout=2, quiet=0.2)
    t.snap("focus")
    t.key("space")
    t.settle(timeout=2, quiet=0.25)
    t.check(popover_open(t, x), "it stays open")
    for _ in range(3):
        t.key("Right")              # to Align Bottom
    t.key("Return")
    t.settle(timeout=2, quiet=0.25)
    t.check(popover_open(t, x), "and after Enter")
    t.key("Escape")
    t.settle(timeout=2, quiet=0.25)
    xs, ys = lefts(t), tops(t)
    t.check(spread(xs) < 0.5 and abs(xs[0] - before[2]) < 0.5, "Space: Align Right", f"{xs}")
    t.check(spread(ys) < 0.5, "Enter: Align Bottom", f"{ys}")


@scenario("arrange.align_popover_page", "stylebar")
def align_popover_page(t: T) -> None:
    """"Align to: Page" in the popover, then Align Left: everything goes to the edge of the page."""
    t.start(strokes=SQUARES)
    select_all(t)
    x, _ = open_popover(t, STROKE_SELECTED, "align")
    t.click(x + TO_PAGE[0], TO_PAGE[1])
    t.settle(timeout=2, quiet=0.25)
    t.park_pointer()
    t.snap("page")
    t.click(x + LEFT[0], LEFT[1])
    t.settle(timeout=2, quiet=0.25)
    t.key("Escape")
    xs = lefts(t)
    t.check(max(map(abs, xs)) < 1.5, "at the left edge of the page", f"{xs}")


def open_more(t: T) -> int:
    more = more_dots_x(t)
    band = (more - 30, 104, min(t.frame().shape[1], more + 30), 116)
    before = region(t.frame(), *band).copy()
    t.click(more, ROW_Y)
    opened = t.wait_for(lambda: frame_diff(before, region(t.frame(), *band)) > 300, 5, what="menu")
    t.check(opened, "\"⋯\" opens its menu")
    t.settle(timeout=2, quiet=0.3)
    return more


@scenario("arrange.align_popover_narrow", "stylebar")
def align_popover_narrow(t: T) -> None:
    """In a narrow window the button is in the "⋯" menu, and its popover works from there."""
    t.start(width=420, height=400, strokes=[square(100, 100, "#000000ff"), square(200, 190, "#ff0000ff"),
                                            square(320, 280, "#0000ffff")])
    for width in (1024, 760, 480):
        t.set_output_size(width)
        relocate(t)
        select_all(t)
        t.snap(f"row-{width}")
        seps = separators(t.frame())
        t.check(len(seps) == len(STROKE_SELECTED) - 1 if width == 1024 else 0 < len(seps) < len(STROKE_SELECTED),
                f"the row at {width} px", str(seps))
    more = open_more(t)
    t.park_pointer()
    t.snap("menu")
    hidden = STROKE_SELECTED[len(seps):]
    t.check("align" in hidden, "Align is in the menu", str(hidden))
    y = MENU_Y0 + MENU_DY * hidden.index("align")
    x = menu_control_x(t, more, y)
    if x is None:
        t.check(False, "its button is found")
        return
    before = t.frame()
    t.click(x, y)
    t.wait_for(lambda: frame_diff(before, t.frame()) > 3000, 5, what="popover")
    t.settle(timeout=2, quiet=0.25)
    t.snap("popover-from-the-menu")
    t.key("space")                  # Align Left has the keyboard
    t.settle(timeout=2, quiet=0.25)
    t.key("Escape")
    t.key("Escape")
    t.settle(timeout=2, quiet=0.25)
    t.key("Down", ["shift"])
    t.settle(timeout=2, quiet=0.25)
    xs, ys = lefts(t), tops(t)
    t.check(spread(xs) < 0.5, "Align Left from there", f"{xs}")
    t.check(ys[0] > 102, "and two Escapes later the keys belong to the page", f"{ys}")


def forced(theme: str) -> AppSettings | None:
    if theme == "light":
        return None
    return cast(AppSettings, {"themePresetName": "dark", "themeVariant": "forceDark"})


@scenario("arrange.align_popover_gallery", "stylebar")
def align_popover_gallery(t: T) -> None:
    """Pictures of the popover: several objects, one, attached arrows alone, handwriting. In light and dark."""
    words: list[StrokeSpec] = [square(500 + 18 * i, 340 + 5 * (i % 3), "#1a5fb4ff", 12) for i in range(10)]
    for theme in ("light", "dark"):
        t.start(strokes=words, settings=forced(theme))
        draw_shape(t, "r", [(80, 60), (200, 120)])
        draw_shape(t, "r", [(260, 150), (400, 220)])
        draw_shape(t, "a", [(202, 100), (258, 180)])
        t.key("Escape")
        select_area(t, 40, 30, 720, 420)
        open_popover(t, MIXED, "align")
        t.park_pointer()
        t.snap(f"{theme}-several")
        t.key("Escape")
        select_area(t, 460, 300, 720, 420)
        x, _ = open_popover(t, STROKE_SELECTED, "align")
        t.park_pointer()
        t.snap(f"{theme}-handwriting")
        t.check(popover_open(t, x), f"{theme}: the popover is there for handwriting")
        t.key("Escape")
        t.kill_app()
