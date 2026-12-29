"""Choosing the object which the others are lined up with: a click on the selection, Alt+N, the open Align popover, and
the frame and the pin as pictures in light and dark, on a white and on a dark page."""
import time

from e2elib import Frame, StrokeSpec, T, frame_diff, region, scenario
from scenarios_align_bar import LEFT, SQUARES, forced, popover_open, select_all, spread, tops
from scenarios_selection_controls import lefts, square
from scenarios_shape_style import MIXED, STROKE_SELECTED, draw_shape, open_popover, relocate


def tap(t: T, x: float, y: float) -> None:
    """A click on the page, apart from the one before (they would make a double click)."""
    time.sleep(0.6)
    t.click(*t.pt(x, y))
    t.park_pointer()
    t.settle(timeout=2, quiet=0.25)


def around(t: T, x: float, y: float, r: float = 22) -> Frame:
    """The canvas around the upper left corner of an object, where the pin is."""
    sx, sy = t.pt(x, y)
    return region(t.frame(), int(sx - r), int(sy - r), int(sx + 2 * r), int(sy + r)).copy()


@scenario("arrange.align_to_chosen", "selection")
def align_to_chosen(t: T) -> None:
    """A click on one of the selected squares: the others line up with it. One undo step; a second click ends it."""
    t.start(strokes=SQUARES)
    select_all(t)
    relocate(t)
    plain = around(t, 300, 190)
    t.snap("selected")
    tap(t, 330, 190)
    t.snap("chosen")
    t.check(frame_diff(plain, around(t, 300, 190)) > 150, "its frame and pin are shown")
    t.command("align left")
    t.settle(timeout=2, quiet=0.25)
    t.snap("aligned")
    xs, ys = lefts(t), tops(t)
    t.check(spread(xs) < 0.5 and abs(xs[0] - 299) < 1.5, "the others came to it, it stayed", f"{xs}")
    t.check(spread(ys) > 170, "only sideways", f"{ys}")
    t.combo("ctrl+z")
    t.park_pointer()
    t.settle(timeout=2, quiet=0.25)
    xs = lefts(t)
    t.check(spread(xs) > 290, "one undo step, the click was none", f"{xs}")
    t.check(frame_diff(plain, around(t, 300, 190)) > 150, "still chosen after the undo")
    tap(t, 330, 190)
    t.check(frame_diff(plain, around(t, 300, 190)) < 150, "a second click: none")
    t.command("align left")
    xs = lefts(t)
    t.check(spread(xs) < 0.5 and abs(xs[0] - 149) < 1.5, "the leftmost edge again", f"{xs}")


@scenario("arrange.align_choose_with_the_keyboard", "selection")
def align_choose_with_the_keyboard(t: T) -> None:
    """Alt+N goes from object to object; the third one is the target."""
    t.start(strokes=SQUARES)
    select_all(t)
    relocate(t)
    plain = [around(t, x, y) for x, y in ((150, 100), (300, 190), (450, 280))]
    for i, (x, y) in enumerate(((150, 100), (300, 190), (450, 280))):
        t.key("n", ["alt"])
        t.settle(timeout=2, quiet=0.25)
        t.check(frame_diff(plain[i], around(t, x, y)) > 150, f"object {i + 1} is chosen")
    t.command("align top")
    ys = tops(t)
    t.check(spread(ys) < 0.5 and abs(ys[0] - 279) < 1.5, "all at the top of the last one", f"{ys}")
    t.combo("ctrl+z")
    t.key("n", ["alt"])
    t.settle(timeout=2, quiet=0.25)
    t.check(frame_diff(plain[2], around(t, 450, 280)) < 150, "after the last one: none")


@scenario("arrange.align_popover_and_the_canvas", "stylebar")
def align_popover_and_the_canvas(t: T) -> None:
    """The first click on the page with the popover open chooses the object there, and the popover stays."""
    t.start(strokes=SQUARES)
    select_all(t)
    relocate(t)
    plain = around(t, 300, 190)
    x, _ = open_popover(t, STROKE_SELECTED, "align")
    tap(t, 330, 250)                # the lower edge, which the popover does not cover
    t.snap("chosen")
    t.check(popover_open(t, x), "the popover is still open")
    t.click(x + LEFT[0], LEFT[1])
    t.settle(timeout=2, quiet=0.25)
    xs = lefts(t)
    t.check(spread(xs) < 0.5 and abs(xs[0] - 299) < 1.5, "lined up with the clicked square", f"{xs}")
    t.check(popover_open(t, x), "and again")
    t.combo("ctrl+z")
    t.settle(timeout=2, quiet=0.25)
    t.check(spread(lefts(t)) > 290, "a shortcut works while it is open")
    t.check(popover_open(t, x), "and leaves it open")
    t.key("Escape")
    t.settle(timeout=2, quiet=0.25)
    t.check(not popover_open(t, x), "Escape closes it")
    t.check(frame_diff(plain, around(t, 300, 190)) > 100, "and the object stays chosen")
    x, _ = open_popover(t, STROKE_SELECTED, "align")
    t.click(400, 20)                # the header bar
    t.settle(timeout=2, quiet=0.25)
    t.check(not popover_open(t, x), "a press elsewhere closes it")


@scenario("arrange.chosen_double_click", "selection")
def chosen_double_click(t: T) -> None:
    """A double click on one of several selected shapes writes its label; none is chosen afterwards."""
    t.start()
    draw_shape(t, "r", [(150, 100), (290, 180)])
    draw_shape(t, "r", [(400, 250), (540, 330)])
    t.key("Escape")
    t.select_tool("rect")
    select_all(t)
    relocate(t)
    t.click(*t.pt(220, 125), count=2, gap=0.08)
    t.settle(timeout=2, quiet=0.25)
    t.type("Box")
    t.settle(timeout=2, quiet=0.25)
    t.snap("label")
    t.key("Escape")
    t.key("Escape")
    t.save()
    labels = [s.label for s in t.doc().shapes]
    t.check("Box" in labels, "the label was opened and written", f"{labels}")


def small_things() -> list[StrokeSpec]:
    dot: StrokeSpec = {"pts": [(420, 60), (421, 61)], "color": "#e01b24ff", "width": 3.0}
    corner: StrokeSpec = {"pts": [(1, 1), (40, 1), (40, 20), (1, 20), (1, 1)], "color": "#1a5fb4ff", "width": 1.0}
    end: StrokeSpec = {"pts": [(740, 470), (799, 470), (799, 479), (740, 479)], "color": "#26a269ff", "width": 1.0}
    return [corner, dot, end]


@scenario("arrange.chosen_gallery", "selection")
def chosen_gallery(t: T) -> None:
    """Pictures of the frame and the pin: a shape, handwriting, with the popover, tiny, at the edges, turned."""
    words: list[StrokeSpec] = [square(470 + 18 * i, 340 + 5 * (i % 3), "#1a5fb4ff", 12) for i in range(9)]
    for theme in ("light", "dark"):
        t.start(strokes=words, settings=forced(theme))
        draw_shape(t, "r", [(80, 180), (200, 250)])
        draw_shape(t, "r", [(260, 280), (400, 350)])
        draw_shape(t, "a", [(202, 220), (258, 310)])
        t.key("Escape")
        t.select_tool("rect")
        select_all(t)
        relocate(t)
        tap(t, 330, 300)
        t.snap(f"{theme}-shape")
        tap(t, 476, 341)
        t.snap(f"{theme}-handwriting")
        open_popover(t, MIXED, "align")
        t.park_pointer()
        t.snap(f"{theme}-popover")
        t.key("Escape")
        t.kill_app()
        t.start(strokes=small_things(), settings=forced(theme))
        select_all(t)               # it covers the page, which could not be found again
        places = {"corner": (1, 1), "tiny": (420, 60), "end": (740, 470)}
        plain = {name: around(t, *at) for name, at in places.items()}
        for name, at in places.items():
            t.key("n", ["alt"])
            t.settle(timeout=2, quiet=0.25)
            t.snap(f"{theme}-{name}")
            t.check(frame_diff(plain[name], around(t, *at)) > 100, f"{theme}: {name} has its frame and pin")
        t.kill_app()


@scenario("arrange.chosen_turned", "selection")
def chosen_turned(t: T) -> None:
    """The frame and the pin turn with the selection, during the drag of the rotate handle and after it."""
    for theme in ("light", "dark"):
        t.start(strokes=SQUARES, settings=forced(theme))
        select_all(t)
        relocate(t)
        tap(t, 330, 190)
        before = t.frame()
        x, y = t.pt(330, 98)        # above the middle of the selection's upper edge
        t.move(x, y - 26)
        t.down()
        for i in range(1, 21):
            t.move(x + 6 * i, y - 26 + i)
            time.sleep(0.01)
        t.settle(timeout=2, quiet=0.25)
        t.snap(f"{theme}-during")
        t.up()
        t.park_pointer()
        t.settle(timeout=2, quiet=0.25)
        t.snap(f"{theme}-turned")
        t.check(frame_diff(before, t.frame()) > 2000, f"{theme}: the selection was turned")
        t.kill_app()


@scenario("arrange.chosen_on_pages", "selection")
def chosen_on_pages(t: T) -> None:
    """The frame and the pin on a white and on a dark page, in light, dark and high contrast, and zoomed."""
    for theme in ("light", "dark"):
        for contrast in (False, True):
            for page, ink in (("#ffffff", "#000000ff"), ("#1e1e22", "#e8e8e8ff")):
                name = f"{theme}{'-contrast' if contrast else ''}-{'white' if page == '#ffffff' else 'dark'}-page"
                doc = t.fixture(f"{name}.xopp", width=800, height=480, bg=f"solid:{page}ff:plain",
                                strokes=[{**s, "color": ink} for s in SQUARES])
                t.launch(doc, settings=forced(theme), extra_env={"ADW_DEBUG_HIGH_CONTRAST": "1"} if contrast else None)
                t.select_tool("rect")
                select_all(t)
                before = t.frame()
                for _ in range(2):
                    t.key("n", ["alt"])
                t.settle(timeout=2, quiet=0.25)
                t.snap(name)
                t.check(frame_diff(before, t.frame()) > 150, f"{name}: the frame and the pin are there")
                if theme == "light" and not contrast and page == "#ffffff":
                    for key, times, zoom in (("ctrl+minus", 5, "out"), ("ctrl+equal", 12, "in")):
                        for _ in range(times):
                            t.combo(key)
                        t.settle(timeout=3, quiet=0.4)
                        t.snap(f"zoomed-{zoom}")
                t.kill_app()
