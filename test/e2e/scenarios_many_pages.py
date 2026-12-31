"""The page previews of a document with many pages: only the ones in sight are widgets, all of them can be reached.

Every page is filled with a colour of its own, so what the canvas and the previews show can be told apart.
"""
import time

import numpy as np

from e2elib import Frame, T, scenario
from scenarios_pdfops import SIDEBAR, SIDEBAR_AREA, Page, linked_doc

COUNT = 60
CANVAS = (400, 200, 900, 600)


def color_of(index: int) -> tuple[int, int, int]:
    return 50 + index % 4 * 60, 50 + index // 4 % 4 * 60, 50 + index // 16 * 60


def pages_in(img: Frame, area: tuple[int, int, int, int], pixels: int) -> list[int]:
    """The numbers (from 1) of the pages which fill at least so many pixels of the area."""
    x0, y0, x1, y1 = area
    part = img[y0:y1, x0:x1].astype(int)
    return [i + 1 for i in range(COUNT)
            if int((np.abs(part - np.array(color_of(i))).sum(axis=2) < 9).sum()) >= pixels]


def on_canvas(t: T) -> list[int]:
    return pages_in(t.frame(), CANVAS, 20000)


def in_list(t: T) -> list[int]:
    return pages_in(t.frame(), SIDEBAR_AREA, 1500)


def click_page(t: T, number: int) -> None:
    x0, y0, x1, y1 = SIDEBAR_AREA
    diff = np.abs(t.frame()[y0:y1, x0:x1].astype(int) - np.array(color_of(number - 1))).sum(axis=2)
    ys, xs = (diff < 9).nonzero()
    t.click(x0 + float(xs.mean()), y0 + float(ys.mean()))


def open_many(t: T) -> None:
    t.launch(linked_doc(t, [Page(500, 700, color_of(i)) for i in range(COUNT)]), settings=SIDEBAR)
    t.check(t.wait_for(lambda: 1 in in_list(t) and 1 in on_canvas(t)), "page 1 is on the canvas and in the sidebar")


@scenario("pages.many_previews_keyboard", "ui")
def many_previews_keyboard(t: T) -> None:
    open_many(t)
    click_page(t, 2)
    t.check(t.wait_for(lambda: on_canvas(t) == [2]), "a click on a preview shows its page", str(on_canvas(t)))
    t.key("End")
    t.check(t.wait_for(lambda: COUNT in in_list(t)), "End goes to the last preview", str(in_list(t)))
    t.snap("end")
    t.check(on_canvas(t) == [2], "the canvas stays where it is until a page is chosen", str(on_canvas(t)))
    t.key("Return")
    t.check(t.wait_for(lambda: COUNT in on_canvas(t)), "Enter shows the last page", str(on_canvas(t)))
    t.key("Home")  # The canvas has the focus now
    t.check(t.wait_for(lambda: 1 in on_canvas(t) and 1 in in_list(t)), "the list follows the canvas to the first page",
            str(in_list(t)))
    click_page(t, 1)
    for _ in range(9):
        t.key("Down")
    t.check(t.wait_for(lambda: 10 in in_list(t)), "the arrow keys scroll the list along", str(in_list(t)))
    t.key("Return")
    t.check(t.wait_for(lambda: on_canvas(t) == [10]), "nine times Down from page 1 is page 10", str(on_canvas(t)))
    click_page(t, 10)
    before = t.settle()
    furthest = max(pages_in(before, SIDEBAR_AREA, 1500))
    t.key("Page_Down")
    t.key("Page_Down")
    t.check(t.wait_for(lambda: max(in_list(t)) > furthest), "Page Down goes on in the list", str(in_list(t)))
    t.snap("page-down")


@scenario("pages.many_previews_scroll", "ui")
def many_previews_scroll(t: T) -> None:
    open_many(t)
    seen = set(in_list(t))
    t.move(90, 400)
    for _ in range(40):
        for _ in range(4):
            t.scroll(1)
            time.sleep(0.02)
        t.settle(timeout=3)
        seen.update(in_list(t))
        if COUNT in seen:
            break
    t.snap("last-pages")
    t.check(seen == set(range(1, COUNT + 1)), "every page comes by with its picture while the list is scrolled",
            f"missing {sorted(set(range(1, COUNT + 1)) - seen)}")
    t.check(1 in on_canvas(t), "the canvas does not scroll along", str(on_canvas(t)))
    click_page(t, COUNT)
    t.check(t.wait_for(lambda: COUNT in on_canvas(t)), "a click shows the last page", str(on_canvas(t)))
    t.key("BackSpace")
    t.check(t.wait_for(lambda: COUNT not in in_list(t) and COUNT - 1 in in_list(t)),
            "Backspace takes the page out of the list", str(in_list(t)))
    t.snap("deleted")
    t.combo("ctrl+z")
    t.check(t.wait_for(lambda: COUNT in in_list(t)), "undo brings it back", str(in_list(t)))
    t.combo("ctrl+Home")
    t.check(t.wait_for(lambda: 1 in on_canvas(t) or 1 in in_list(t)), "Ctrl+Home goes back to the first page",
            f"{on_canvas(t)} {in_list(t)}")
    t.check(t.alive(), "the program still runs")
