"""PDF page operations and layers: insert, rotate, reorder by drag, export, embedded storage and old files.

Every fixture PDF page has its own size and fill colour (and a black mark in its top left corner), so what is on screen,
in the saved document and in an exported PDF can be told apart page by page.
"""
import gzip
import subprocess
import time
import zipfile
from collections.abc import Sequence
from pathlib import Path
from typing import NamedTuple

import numpy as np

from e2elib import (CANVAS_Y0, CANVAS_Y1, AppSettings, Frame, Point, Rect, T, bbox_of_mask, frame_diff, make_pdf,
                    parse_ppm, scenario,
)


class Page(NamedTuple):
    width: int
    height: int
    rgb: tuple[int, int, int]


# Small enough that six of them fit on the canvas at 100%
VIOLET = Page(300, 70, (120, 60, 200))
GREEN = Page(280, 80, (40, 160, 60))
ORANGE = Page(260, 60, (230, 140, 20))
TEAL = Page(240, 90, (20, 150, 170))
MAGENTA = Page(270, 75, (200, 40, 160))
BROWN = Page(250, 85, (150, 90, 30))
MARK = (10, 10, 30, 20)    # x, y, width, height of the black mark, from the top left corner

# The Hand tool: no style bar over the top of the canvas, and a drag on the page does not draw
VIEW: AppSettings = {"tools.current": "hand"}
SIDEBAR: AppSettings = {"tools.current": "hand", "showSidebar": "true"}

# Where things are at 1280x720, calibrated from screenshots
SIDEBAR_AREA: Rect = (0, 90, 180, 650)
LAYERS_TAB: Point = (50, 71)
INSERT_AREA: Rect = (256, 215, 1074, 685)     # the thumbnails of the Insert PDF Pages dialog
INSERT_NONE: Point = (712, 157)
INSERT_ENTRY: Point = (467, 157)
INSERT_OK: Point = (1000, 107)
EXPORT_AREA: Rect = (630, 190, 1145, 690)     # the thumbnails of the export dialog
EXPORT_NONE: Point = (1018, 147)
EXPORT_OK: Point = (1097, 97)


# ------------------------------------------------------------------------------------------------------------ files ---
def color_pdf(path: Path, pages: Sequence[Page]) -> Path:
    """A minimal PDF: page i is filled with its colour and has the black mark in its top left corner."""
    objs = [b"<< /Type /Catalog /Pages 2 0 R >>",
            f"<< /Type /Pages /Kids [{' '.join(f'{3 + 2 * i} 0 R' for i in range(len(pages)))}] "
            f"/Count {len(pages)} >>".encode()]
    for i, p in enumerate(pages):
        r, g, b = (c / 255 for c in p.rgb)
        x, y, w, h = MARK
        stream = f"{r:.4f} {g:.4f} {b:.4f} rg 0 0 {p.width} {p.height} re f 0 0 0 rg {x} {p.height - y - h} {w} {h} re f"
        objs.append(f"<< /Type /Page /Parent 2 0 R /MediaBox [0 0 {p.width} {p.height}] /Resources << >> "
                    f"/Contents {4 + 2 * i} 0 R >>".encode())
        objs.append(f"<< /Length {len(stream)} >>\nstream\n{stream}\nendstream".encode())
    out = bytearray(b"%PDF-1.4\n")
    offsets: list[int] = []
    for i, o in enumerate(objs):
        offsets.append(len(out))
        out += f"{i + 1} 0 obj\n".encode() + o + b"\nendobj\n"
    xref = len(out)
    out += f"xref\n0 {len(objs) + 1}\n0000000000 65535 f \n".encode()
    out += "".join(f"{o:010d} 00000 n \n" for o in offsets).encode()
    out += f"trailer\n<< /Size {len(objs) + 1} /Root 1 0 R >>\nstartxref\n{xref}\n%%EOF\n".encode()
    path.write_bytes(bytes(out))
    return path


def pdf_pages(path: Path) -> list[Page]:
    """Size and colour of every page of a PDF, as poppler renders it."""
    prefix = path.parent / (path.name + "-page")
    for old in path.parent.glob(prefix.name + "*"):
        old.unlink()
    subprocess.run(["pdftoppm", "-r", "72", str(path), str(prefix)], check=True, timeout=30)
    res: list[Page] = []
    for ppm in sorted(path.parent.glob(prefix.name + "*.ppm"), key=lambda p: int(p.stem.rsplit("-", 1)[1])):
        img = parse_ppm(ppm.read_bytes())
        h, w = img.shape[:2]
        r, g, b = (int(v) for v in img[h - 5, w - 5])
        res.append(Page(w, h, (r, g, b)))
    return res


def same_pages(got: Sequence[Page], want: Sequence[Page]) -> bool:
    return len(got) == len(want) and all(
        abs(g.width - w.width) <= 1 and abs(g.height - w.height) <= 1
        and sum(abs(a - b) for a, b in zip(g.rgb, w.rgb)) < 12 for g, w in zip(got, want))


def embedded_pdf(t: T, doc: Path) -> list[Page]:
    """The pages of the PDF stored inside a ZIP .xopp; empty if the file embeds none."""
    if not zipfile.is_zipfile(doc):
        return []
    with zipfile.ZipFile(doc) as z:
        if "attachments/bg.pdf" not in z.namelist():
            return []
        out = t.work / "embedded.pdf"
        out.write_bytes(z.read("attachments/bg.pdf"))
    return pdf_pages(out)


def linked_doc(t: T, pages: Sequence[Page], name: str = "doc.xopp", pdf_name: str = "doc.pdf",
               content: Sequence[str] = ()) -> Path:
    """A gzip document that links a PDF with these pages. content[i] is the XML of the layers of page i."""
    pdf = color_pdf(t.work / pdf_name, pages)
    ns = ["<?xml version='1.0' standalone='no'?>", '<xournal creator="xopp-e2e" fileversion="4">']
    for i, p in enumerate(pages):
        source = f' domain="absolute" filename="{pdf}"' if i == 0 else ""
        layers = content[i] if i < len(content) else "<layer/>"
        ns.append(f'<page width="{p.width}" height="{p.height}"><background type="pdf"{source} pageno="{i + 1}"/>'
                  f"{layers}</page>")
    ns.append("</xournal>")
    path = t.work / name
    with gzip.open(path, "wb") as f:
        f.write("\n".join(ns).encode())
    return path


def saved_sizes(t: T) -> list[tuple[int, int]]:
    return [(round(p["width"]), round(p["height"])) for p in t.doc().pages]


def sizes(pages: Sequence[Page]) -> list[tuple[int, int]]:
    return [(p.width, p.height) for p in pages]


# ----------------------------------------------------------------------------------------------------------- screen ---
def color_mask(img: Frame, rgb: tuple[int, int, int], area: Rect) -> Rect | None:
    """Bounding box (screen coordinates) of the pixels of a colour within an area."""
    x0, y0, x1, y1 = area
    d = np.abs(img[y0:y1, x0:x1].astype(int) - np.array(rgb)).sum(axis=2)
    mask = d < 20
    if mask.sum() < 60:
        return None
    box = bbox_of_mask(mask)
    assert box is not None
    return box[0] + x0, box[1] + y0, box[2] + x0, box[3] + y0


def centre(box: Rect) -> Point:
    return (box[0] + box[2]) // 2, (box[1] + box[3]) // 2


def canvas_area(t: T, sidebar: bool = False) -> Rect:
    # short of the right edge: the overlay scrollbar there fades in and out
    return (180 if sidebar else 56, CANVAS_Y0, 1268, CANVAS_Y1)


def find(t: T, page: Page, area: Rect, timeout: float = 6) -> Rect:
    """Where a page (or its thumbnail) is within an area; fails the scenario if it does not show up."""
    t.wait_for(lambda: color_mask(t.frame(), page.rgb, area), timeout, what="page colour on screen")
    box = color_mask(t.settle(timeout=3), page.rgb, area)
    assert box is not None, f"no page of colour {page.rgb} in {area}"
    return box


def shown_order(img: Frame, pages: Sequence[Page], area: Rect) -> list[Page]:
    """Which of these pages are in the area, in reading order (the sidebar may show two thumbnails in a row)."""
    found = sorted(((centre(box)[1], centre(box)[0], p) for p in pages if (box := color_mask(img, p.rgb, area))))
    rows: list[list[tuple[int, int, Page]]] = []
    for item in found:
        if rows and item[0] - rows[-1][0][0] < 25:
            rows[-1].append(item)
        else:
            rows.append([item])
    return [p for r in rows for _, _, p in sorted(r, key=lambda item: item[1])]


def check_rendered(t: T, pages: Sequence[Page], msg: str, sidebar: bool = False) -> None:
    """These pages, and only these of all the fixture pages, are on the canvas in this order and at 100% size."""
    everything = (VIOLET, GREEN, ORANGE, TEAL, MAGENTA, BROWN)
    area = canvas_area(t, sidebar)
    t.wait_for(lambda: shown_order(t.frame(), everything, area) == list(pages), 8, what=msg)
    img = t.settle(timeout=3)
    order = shown_order(img, everything, area)
    t.check(order == list(pages), f"{msg}: order on screen", str([p.rgb for p in order]))
    for p in pages:
        box = color_mask(img, p.rgb, area)
        got = (box[2] - box[0] + 1, box[3] - box[1] + 1) if box else (0, 0)
        t.check(abs(got[0] - p.width) <= 2 and abs(got[1] - p.height) <= 2, f"{msg}: size of page {p.rgb}", str(got))


def reopen(t: T, path: Path, settings: AppSettings = VIEW) -> None:
    t.kill_app()
    t.launch(path, settings=settings)
    t.park_pointer()


def click_with(t: T, at: Point, mod: str) -> None:
    t.mod_down(mod)
    t.click(*at)
    t.mod_up(mod)
    t.settle(timeout=2, quiet=0.2)


def click(t: T, at: Point) -> None:
    t.click(*at)
    t.settle(timeout=2, quiet=0.3)


def drag_to(t: T, start: Point, end: Point, hold: float = 0.3) -> None:
    """Drag and drop with the pointer: past the drag threshold first, then on to the target in small steps."""
    t.move(*start)
    time.sleep(0.1)
    t.down()
    time.sleep(0.1)
    steps = 20
    for i in range(1, steps + 1):
        t.move(start[0] + (end[0] - start[0]) * i / steps, start[1] + (end[1] - start[1]) * i / steps)
        time.sleep(0.02)
    t.move(end[0], end[1] + 1)
    t.move(*end)
    time.sleep(hold)
    t.up()
    t.settle(timeout=4, quiet=0.4)


def open_insert_dialog(t: T, pdf: Path) -> None:
    t.command("insert pdf pages", settle=False)
    t.choose_file(pdf, save=False)


# ----------------------------------------------------------------------------------------------------------- insert ---
@scenario("pdfops.insert_pages_by_click_and_range", "pdf")
def insert_pages(t: T) -> None:
    """Pages picked in the Insert PDF Pages dialog by click, Shift+click and by the range entry go after the current
    page, can be undone and redone, and are embedded: the files they came from are not needed any more."""
    base = [VIOLET, GREEN]
    other = [ORANGE, TEAL, MAGENTA, BROWN]
    path = linked_doc(t, base)
    other_pdf = color_pdf(t.work / "other.pdf", other)
    t.launch(path, settings=VIEW)
    t.park_pointer()
    check_rendered(t, base, "the fixture")
    t.combo("ctrl+Home")                          # the current page follows what is visible: make it the first
    t.settle()

    open_insert_dialog(t, other_pdf)
    click(t, INSERT_NONE)
    click(t, centre(find(t, ORANGE, INSERT_AREA)))
    click_with(t, centre(find(t, MAGENTA, INSERT_AREA)), "shift")      # 1-3
    click(t, centre(find(t, TEAL, INSERT_AREA)))                       # without 2
    t.snap("picked-by-click")
    click(t, INSERT_OK)
    want = [VIOLET, ORANGE, MAGENTA, GREEN]
    check_rendered(t, want, "pages 1 and 3 inserted after the current page")

    t.combo("ctrl+z")
    t.settle()
    check_rendered(t, base, "one undo takes both pages out")
    t.combo("ctrl+y")
    t.settle()
    check_rendered(t, want, "redo brings them back")

    t.combo("ctrl+Home")
    t.settle()
    open_insert_dialog(t, other_pdf)
    click(t, INSERT_ENTRY)
    t.type_path("2, 4")
    t.settle(timeout=2, quiet=0.3)
    t.snap("picked-by-range")
    click(t, INSERT_OK)
    want = [VIOLET, TEAL, BROWN, ORANGE, MAGENTA, GREEN]
    check_rendered(t, want, "the range 2, 4 inserted after page 1")

    t.check(t.save(), "saved")
    t.check(saved_sizes(t) == sizes(want), "saved page sizes", str(saved_sizes(t)))
    got = embedded_pdf(t, path)
    nrs = [int(p["bg"].get("pageno", "0")) for p in t.doc().pages]
    shown = [got[n - 1] for n in nrs if 0 < n <= len(got)]
    t.check(len(got) == len(want) and same_pages(shown, want), "each page shows its page of the embedded PDF",
            f"pageno={nrs} embedded={got}")

    other_pdf.unlink()
    (t.work / "doc.pdf").unlink()
    reopen(t, path)
    check_rendered(t, want, "reopened without the source files")


# ----------------------------------------------------------------------------------------------------------- rotate ---
WHITE = (255, 255, 255)
BLACK = (0, 0, 0)
STROKE = ((60.0, 60.0), (120.0, 60.0))


def rel_box(img: Frame, rgb: tuple[int, int, int], page: Rect) -> tuple[int, int, int, int]:
    box = color_mask(img, rgb, (page[0], page[1], page[2] + 1, page[3] + 1))
    if box is None:
        return (0, 0, 0, 0)
    return box[0] - page[0], box[1] - page[1], box[2] - page[0], box[3] - page[1]


def near_box(a: Sequence[float], b: Sequence[float], tol: float = 3) -> bool:
    return all(abs(x - y) <= tol for x, y in zip(a, b))


def check_rotation(t: T, msg: str, size: tuple[int, int], mark: Sequence[float], stroke: Sequence[float]) -> None:
    """The page on screen has this size, with the mark of the background and the stroke at these places."""
    page = Page(size[0], size[1], ROTATED.rgb)

    def fits() -> bool:
        box = color_mask(t.frame(), page.rgb, canvas_area(t))
        return box is not None and abs(box[2] - box[0] + 1 - size[0]) <= 2

    t.wait_for(fits, 8, what=msg)
    img = t.settle(timeout=3)
    box = color_mask(img, page.rgb, canvas_area(t))
    assert box is not None
    got = (box[2] - box[0] + 1, box[3] - box[1] + 1)
    t.check(abs(got[0] - size[0]) <= 2 and abs(got[1] - size[1]) <= 2, f"{msg}: page size", str(got))
    m, s = rel_box(img, BLACK, box), rel_box(img, WHITE, box)
    t.check(near_box(m, mark), f"{msg}: the background mark is rotated", f"{m} want {mark}")
    t.check(near_box(s, stroke), f"{msg}: the stroke stays on its spot of the background", f"{s} want {stroke}")


ROTATED = Page(300, 200, (20, 150, 170))


@scenario("pdfops.rotate_page_with_stroke", "pdf")
def rotate_page(t: T) -> None:
    """Rotating a PDF page turns background and annotations together; undo, save and reopen keep them together."""
    (x0, y0), (x1, y1) = STROKE
    layer = f'<layer><stroke tool="pen" color="#ffffffff" width="8">{x0} {y0} {x1} {y1}</stroke></layer>'
    path = linked_doc(t, [ROTATED], content=[layer])
    t.launch(path, settings=VIEW)
    t.park_pointer()
    w, h = ROTATED.width, ROTATED.height
    mx, my, mw, mh = MARK
    upright = ((mx, my, mx + mw, my + mh), (x0 - 4, y0 - 4, x1 + 4, y1 + 4))
    # (x, y) -> (h - y, x) clockwise; then (x, y) -> (h - x, w - y) for the half turn of the h x w page
    cw = ((h - my - mh, mx, h - my, mx + mw), (h - y0 - 4, x0 - 4, h - y0 + 4, x1 + 4))
    ccw = ((my, w - mx - mw, my + mh, w - mx), (y0 - 4, w - x1 - 4, y0 + 4, w - x0 + 4))
    check_rotation(t, "upright", (w, h), *upright)

    t.command("rotate 90 clockwise")
    check_rotation(t, "clockwise", (h, w), *cw)
    t.command("rotate 180")
    check_rotation(t, "clockwise and a half turn", (h, w), *ccw)
    t.combo("ctrl+z")
    t.settle()
    check_rotation(t, "undo of the half turn", (h, w), *cw)
    t.combo("ctrl+z")
    t.settle()
    check_rotation(t, "undo of the quarter turn", (w, h), *upright)
    t.combo("ctrl+y")
    t.settle()
    check_rotation(t, "redo", (h, w), *cw)

    t.check(t.save(), "saved")
    t.check(saved_sizes(t) == [(h, w)], "saved page size", str(saved_sizes(t)))
    pts = t.doc().strokes[0].pts
    want = [(h - y0, x0), (h - y1, x1)]
    t.check(len(pts) == 2 and all(near_box(p, q, 0.1) for p, q in zip(pts, want)), "saved stroke points", str(pts))
    got = embedded_pdf(t, path)
    t.check(same_pages(got, [Page(h, w, ROTATED.rgb)]), "the embedded PDF page is rotated", str(got))
    (t.work / "doc.pdf").unlink()
    reopen(t, path)
    check_rotation(t, "reopened", (h, w), *cw)


# ----------------------------------------------------------------------------------------------------- sidebar drag ---
def thumbs(t: T, pages: Sequence[Page]) -> list[Page]:
    t.wait_for(lambda: len(shown_order(t.frame(), pages, SIDEBAR_AREA)) == len(pages), 8, what="thumbnails")
    return shown_order(t.settle(timeout=3), pages, SIDEBAR_AREA)


CURRENT_THUMB = (4, 97, 190)     # the accent, around the thumbnail of the current page
CURRENT_PAGE = (255, 0, 0)       # the frame of the current page on the canvas


def framed(img: Frame, pages: Sequence[Page], area: Rect, frame: tuple[int, int, int]) -> list[Page]:
    """Which of these pages in the area have a frame of this colour around them."""
    res: list[Page] = []
    for p in pages:
        if box := color_mask(img, p.rgb, area):
            if color_mask(img, frame, (box[0] - 4, box[1] - 4, box[2] + 5, box[3] + 5)):
                res.append(p)
    return res


def check_current(t: T, pages: Sequence[Page], want: Page, msg: str) -> None:
    img = t.settle(timeout=3)
    canvas = framed(img, pages, canvas_area(t, sidebar=True), CURRENT_PAGE)
    t.check(canvas == [want], f"{msg}: current page on the canvas", str([p.rgb for p in canvas]))
    sidebar = framed(img, pages, SIDEBAR_AREA, CURRENT_THUMB)
    t.check(sidebar == canvas, f"{msg}: the sidebar marks the same page", str([p.rgb for p in sidebar]))


def check_order(t: T, want: Sequence[Page], msg: str) -> None:
    t.wait_for(lambda: shown_order(t.frame(), want, SIDEBAR_AREA) == list(want), 5, what=msg)
    order = shown_order(t.settle(timeout=3), want, SIDEBAR_AREA)
    t.check(order == list(want), f"{msg}: thumbnails", str([p.rgb for p in order]))
    t.check(t.save(), f"{msg}: saved")
    t.check(saved_sizes(t) == sizes(want), f"{msg}: saved page order", str(saved_sizes(t)))


@scenario("pdfops.drag_pages_in_sidebar", "pdf")
def drag_pages(t: T) -> None:
    """A page, and a selection of pages, dragged in the Pages sidebar with the pointer; also below the last page."""
    pages = [VIOLET, GREEN, ORANGE, TEAL]
    path = linked_doc(t, pages)
    t.launch(path, settings=SIDEBAR)
    t.park_pointer()
    t.check(thumbs(t, pages) == pages, "thumbnails of the fixture")

    click(t, centre(find(t, GREEN, SIDEBAR_AREA)))
    check_current(t, pages, GREEN, "page 2 clicked")
    third = find(t, ORANGE, SIDEBAR_AREA)        # two columns: right of its centre is behind it
    drag_to(t, centre(find(t, VIOLET, SIDEBAR_AREA)), (third[2] - 3, centre(third)[1]))
    t.snap("dragged")
    check_current(t, pages, GREEN, "page 1 dragged behind page 3")
    check_order(t, [GREEN, ORANGE, VIOLET, TEAL], "page 1 dragged behind page 3")
    t.combo("ctrl+z")
    check_order(t, pages, "undo")
    check_current(t, pages, GREEN, "undo")
    t.combo("ctrl+y")
    check_order(t, [GREEN, ORANGE, VIOLET, TEAL], "redo")
    check_current(t, pages, GREEN, "redo")
    t.combo("ctrl+z")
    check_order(t, pages, "undo again")

    # Select pages 2 and 3, then drag them into the empty space below the last page
    click(t, centre(find(t, GREEN, SIDEBAR_AREA)))
    click_with(t, centre(find(t, ORANGE, SIDEBAR_AREA)), "ctrl")
    t.snap("two-selected")
    last = find(t, TEAL, SIDEBAR_AREA)
    below = (centre(last)[0], 560)
    t.check(below[1] > last[3] + 30, "the target is below the last thumbnail", str(last))
    drag_to(t, centre(find(t, GREEN, SIDEBAR_AREA)), below)
    check_order(t, [VIOLET, TEAL, GREEN, ORANGE], "two pages dragged below the last one")
    t.combo("ctrl+z")
    check_order(t, pages, "one undo restores both")
    check_rendered(t, pages, "the canvas follows", sidebar=True)


# ------------------------------------------------------------------------------------------------------------ layers ---
def show_layers(t: T) -> None:
    click(t, LAYERS_TAB)
    t.park_pointer()                              # or the tab's tooltip stays over the top row
    t.settle(timeout=3, quiet=0.5)

def layer_doc(t: T, names: Sequence[str]) -> Path:
    """One plain page with a layer per name, bottom first; each has a stroke at its own height."""
    layers = "".join(f'<layer name="{n}"><stroke tool="pen" color="#000000ff" width="2">100 {60 + 20 * i} 200 '
                     f"{60 + 20 * i}</stroke></layer>" for i, n in enumerate(names))
    xml = ('<?xml version="1.0"?><xournal creator="xopp-e2e" fileversion="4"><page width="600" height="500">'
           f'<background type="solid" color="#ffffffff" style="plain"/>{layers}</page></xournal>')
    path = t.work / "layers.xopp"
    with gzip.open(path, "wb") as f:
        f.write(xml.encode())
    return path


def layer_names(t: T) -> list[str]:
    return [layer["name"] or "" for layer in t.doc().pages[0]["layers"]]


ROW_X = 90
ROW_Y0, ROW_DY = 113, 42


def row(i: int) -> Point:
    """The i-th row of the layer list, from the top."""
    return ROW_X, ROW_Y0 + ROW_DY * i


BACKGROUND_ROW: Point = (90, 630)
HIDE_BACKGROUND: Point = (77, 653)            # first entry of its context menu


def check_layers(t: T, want: Sequence[str], msg: str) -> None:
    t.check(t.save(), f"{msg}: saved")
    t.check(layer_names(t) == list(want), f"{msg}: layers, bottom first", str(layer_names(t)))


@scenario("pdfops.drag_layers_and_background_menu", "pdf")
def drag_layers(t: T) -> None:
    """Layers dragged to the top and to the bottom; the menu of the Background row acts on the background only."""
    path = layer_doc(t, ["A", "B", "C"])
    t.launch(path, settings=SIDEBAR)
    t.park_pointer()
    show_layers(t)
    t.snap("layers")

    drag_to(t, row(2), (ROW_X, ROW_Y0 - 20))      # A, the bottom row, to the top
    check_layers(t, ["B", "C", "A"], "bottom layer dragged to the top")
    drag_to(t, row(0), (ROW_X, 560))              # and back into the empty space below the list
    check_layers(t, ["A", "B", "C"], "top layer dragged below the last row")
    t.combo("ctrl+z")
    check_layers(t, ["B", "C", "A"], "undo")
    t.combo("ctrl+z")
    check_layers(t, ["A", "B", "C"], "second undo")

    click(t, row(1))                              # B is the active layer
    t.page_w = 600
    t.find_page()                                 # while its background is there to be found
    before = t.settle()
    t.click(*BACKGROUND_ROW, btn="right")
    menu = t.settle(timeout=3, quiet=0.4)
    t.snap("background-menu", menu)
    t.check(int((np.abs(menu.astype(int) - before.astype(int)).sum(axis=2) > 24).sum()) > 3000, "a menu opens")
    click(t, HIDE_BACKGROUND)
    t.key("p")
    t.settle()
    t.draw([(300, 300), (400, 300)])
    t.check(t.save(), "saved")
    counts = [len(layer["strokes"]) for layer in t.doc().pages[0]["layers"]]
    t.check(counts == [1, 2, 1], "the stroke drawn next went on B: the active layer did not change", str(counts))
    eye = t.frame()
    t.snap("background-hidden", eye)
    hidden = int((np.abs(eye[615:645, 144:174].astype(int) - before[615:645, 144:174].astype(int)).sum(axis=2) > 40).sum())
    t.check(hidden > 20, "the eye of the background row shows it hidden", str(hidden))


# ------------------------------------------------------------------------------------------------------------ resize ---
LETTER = (612, 792)
A3 = (842, 1191)


def choose_a3(t: T) -> None:
    """In the dialog Resize and Rotate Page: its paper size row has the focus, and A3 is the first entry."""
    t.key("space")
    t.settle(timeout=2, quiet=0.3)
    t.key("Home")
    t.key("Return")
    t.settle(timeout=3, quiet=0.4)


@scenario("pdfops.resize_page", "pdf")
def resize_page(t: T) -> None:
    """A PDF page gets a larger paper, with margins above and below: its text can still be selected, undo brings back
    the old page, and saving, loading and exporting keep the new one."""
    pdf = t.work / "text.pdf"
    make_pdf(pdf, pages=1, texts=["Highlight me please"])
    t.start(width=LETTER[0], height=LETTER[1], pdf=pdf)
    t.settle(timeout=8)

    _, shown, img = t.open_window("resize")
    t.check(shown, "the dialog opens from the command palette")
    t.snap("dialog", img)
    choose_a3(t)
    t.snap("a3")
    t.key("Return")
    t.settle(timeout=6, quiet=0.6)
    t.check(t.save(), "the notebook is saved")
    t.check(saved_sizes(t) == [A3], "the page is A3, as upright as it was", str(saved_sizes(t)))
    got = embedded_pdf(t, t.doc_path)
    t.check([(p.width, p.height) for p in got] == [A3], "and so is the PDF page in the notebook", str(got))

    t.combo("ctrl+z")
    t.settle(timeout=5, quiet=0.5)
    t.check(t.save(), "the notebook is saved again")
    t.check(saved_sizes(t) == [LETTER], "one undo brings back the page", str(saved_sizes(t)))
    t.combo("ctrl+shift+z")
    t.settle(timeout=5, quiet=0.5)
    t.check(t.save(), "and saved once more")
    t.check(saved_sizes(t) == [A3], "redo makes it large again", str(saved_sizes(t)))

    t.combo("ctrl+q")
    t.wait_exit(8)
    t.launch(t.doc_path, settings={"tools.current": "selectPdfTextLinear"})
    t.settle(timeout=8, quiet=0.6)
    t.snap("loaded")
    t.page_w = A3[0]
    t.find_page()
    before = t.frame()
    line = text_line(t, before)
    t.drag([(line[0] + 4, centre(line)[1]), (line[2] - 4, centre(line)[1])], step=6)
    after = t.settle(timeout=3, quiet=0.5)
    t.snap("text-selected", after)
    t.check(frame_diff(before[line[1]:line[3], line[0]:line[2]], after[line[1]:line[3], line[0]:line[2]]) > 300, "a drag selects the text of the page")

    out = t.work / "resized.pdf"
    open_export_dialog(t, "export as pdf")
    t.choose_file(out)
    t.check(t.wait_for(lambda: out.exists() and out.stat().st_size > 100, 15), "the PDF is written")
    t.check([(p.width, p.height) for p in pdf_pages(out)] == [A3], "the exported page has the new size")
    text = subprocess.run(["pdftotext", str(out), "-"], check=True, timeout=30, capture_output=True, text=True).stdout
    t.check("Highlight me please" in text, "its text is still text", repr(text))


def text_line(t: T, img: Frame) -> Rect:
    """The bounding box of what is dark on the page"""
    assert t.page_rect is not None
    x0, y0, x1, y1 = t.page_rect
    dark = img[y0 + 60:y1 - 60, x0 + 5:x1 - 5].max(axis=2) < 110
    box = bbox_of_mask(dark)
    assert box is not None, "no text on the page"
    return box[0] + x0 + 5, box[1] + y0 + 60, box[2] + x0 + 5, box[3] + y0 + 60


# ------------------------------------------------------------------------------------------------------------ export ---
def export(t: T, out: Path, format_downs: int = 0) -> None:
    """With the export dialog open: pick the format (rows below PDF), press Export and name the file."""
    if format_downs:
        click(t, (404, 171))                      # the format row
        for _ in range(format_downs):
            t.key("Down")
        t.key("Return")
        t.settle(timeout=2, quiet=0.3)
        t.snap("format")
    t.settle()
    t.click(*EXPORT_OK)
    t.choose_file(out)


def open_export_dialog(t: T, command: str) -> None:
    t.open_window(command)


@scenario("pdfops.export_picked_pages", "pdf")
def export_pages(t: T) -> None:
    """Export as... with pages picked on the thumbnails, and Export Selected Pages from the sidebar selection."""
    pages = [VIOLET, GREEN, ORANGE, TEAL]
    t.launch(linked_doc(t, pages), settings=SIDEBAR)
    t.park_pointer()
    thumbs(t, pages)

    open_export_dialog(t, "export as...")
    click(t, EXPORT_NONE)
    click(t, centre(find(t, GREEN, EXPORT_AREA)))
    click(t, centre(find(t, TEAL, EXPORT_AREA)))
    t.snap("picked")
    out = t.work / "picked.pdf"
    export(t, out)
    t.check(t.wait_for(lambda: out.exists() and out.stat().st_size > 100, 15), "the PDF is written")
    got = pdf_pages(out)
    t.check(same_pages(got, [GREEN, TEAL]), "exactly the two clicked pages are exported", str(got))

    click(t, centre(find(t, VIOLET, SIDEBAR_AREA)))
    click_with(t, centre(find(t, ORANGE, SIDEBAR_AREA)), "ctrl")
    open_export_dialog(t, "export selected pages")
    t.snap("selected")
    out = t.work / "selected.pdf"
    export(t, out)
    t.check(t.wait_for(lambda: out.exists() and out.stat().st_size > 100, 15), "the PDF is written")
    got = pdf_pages(out)
    t.check(same_pages(got, [VIOLET, ORANGE]), "the pages selected in the sidebar are exported", str(got))


def export_old_format(t: T, downs: int, name: str) -> None:
    pages = [VIOLET, GREEN, ORANGE]
    path = linked_doc(t, pages)
    t.launch(path, settings=VIEW)
    t.park_pointer()
    t.check(t.save(), "saved as a document with an embedded PDF")
    t.check(same_pages(embedded_pdf(t, path), pages), "it embeds the PDF")
    (t.work / "doc.pdf").unlink()

    open_export_dialog(t, "export as...")
    out = t.work / name
    export(t, out, format_downs=downs)
    t.check(t.wait_for(lambda: out.exists() and out.stat().st_size > 50, 15), f"{name} is written")
    t.check(out.read_bytes()[:2] == b"\x1f\x8b", "it is a gzip file")
    sidecar = Path(str(out) + ".bg.pdf")
    t.check(sidecar.exists(), "with the PDF next to it", str(sorted(p.name for p in t.work.iterdir())))
    got = pdf_pages(sidecar) if sidecar.exists() else []
    t.check(same_pages(got, pages), "which has the pages", str(got))
    path.unlink()
    reopen(t, out)
    check_rendered(t, pages, f"{name} reopens with its background")


@scenario("pdfops.export_legacy_xopp", "pdf")
def export_legacy_xopp(t: T) -> None:
    export_old_format(t, 4, "legacy.xopp")


@scenario("pdfops.export_xoj", "pdf")
def export_xoj(t: T) -> None:
    export_old_format(t, 3, "old.xoj")


# ----------------------------------------------------------------------------------------------------------- pruning ---
@scenario("pdfops.deleted_page_is_pruned_and_undo_restores_it", "pdf")
def prune(t: T) -> None:
    """Saving leaves the PDF page of a deleted page out of the file; undo after saving brings it back, rendered."""
    base = [VIOLET, GREEN]
    path = linked_doc(t, base)
    other = color_pdf(t.work / "other.pdf", [ORANGE, TEAL])
    t.launch(path, settings=VIEW)
    t.park_pointer()
    check_rendered(t, base, "the fixture")
    t.combo("ctrl+Home")
    t.settle()
    open_insert_dialog(t, other)
    click(t, INSERT_OK)                            # all pages are preselected
    all_pages = [VIOLET, ORANGE, TEAL, GREEN]
    check_rendered(t, all_pages, "inserted")
    t.check(t.save(), "saved")
    t.check(len(embedded_pdf(t, path)) == 4, "four pages embedded")

    click(t, centre(find(t, ORANGE, canvas_area(t))))      # makes it the current page
    t.command("delete page")
    rest = [VIOLET, TEAL, GREEN]
    check_rendered(t, rest, "deleted")
    t.check(t.save(), "saved")
    got = embedded_pdf(t, path)
    t.check(len(got) == 3 and all(any(same_pages([g], [w]) for g in got) for w in rest),
            "attachments/bg.pdf has only the pages in use", str(got))

    t.combo("ctrl+z")
    t.settle()
    check_rendered(t, all_pages, "undo after saving brings the page back")
    t.check(t.save(), "saved")
    got = embedded_pdf(t, path)
    t.check(len(got) == 4 and any(same_pages([g], [ORANGE]) for g in got), "and it is embedded again", str(got))
    reopen(t, path)
    check_rendered(t, all_pages, "reopened")


# ---------------------------------------------------------------------------------------------- images and autosave ---
def dirty(t: T) -> None:
    """Changes the document without leaving a trace in it, so that it can be saved."""
    t.command("new page after")
    t.combo("ctrl+z")
    t.settle()


def image_doc(t: T, name: str = "image.xopp") -> Path:
    """A notebook with an attached image background: a gzip file and its sidecar image."""
    pdf = color_pdf(t.work / "picture.pdf", [MAGENTA])
    subprocess.run(["pdftoppm", "-r", "72", "-png", "-singlefile", str(pdf), str(t.work / f"{name}.bg_1")],
                   check=True, timeout=30)
    pdf.unlink()
    xml = ('<?xml version="1.0"?><xournal creator="xopp-e2e" fileversion="4">'
           f'<page width="{MAGENTA.width}" height="{MAGENTA.height}">'
           '<background type="pixmap" domain="attach" filename="bg_1.png"/><layer/></page></xournal>')
    path = t.work / name
    with gzip.open(path, "wb") as f:
        f.write(xml.encode())
    return path


@scenario("pdfops.attached_image_background", "pdf")
def attached_image(t: T) -> None:
    """An attached image background is saved with the document and renders after reopening."""
    path = image_doc(t)
    t.launch(path, settings=VIEW)
    t.park_pointer()
    check_rendered(t, [MAGENTA], "the fixture")
    sidecar = Path(str(path) + ".bg_1.png")
    dirty(t)
    t.check(t.save(), "saved")
    bg = t.doc().pages[0]["bg"]
    t.check(bg.get("type") == "pixmap" and bg.get("domain") == "attach", "saved as attached", str(bg))
    # The fixture's PNG comes from another encoder: the new bytes get a name of their own, then the old file goes
    written = Path(f"{path}.{bg.get('filename')}")
    t.check(written != sidecar and written.exists() and not sidecar.exists(),
            "the attached image is written again, without overwriting", str(sorted(p.name for p in t.work.iterdir())))
    reopen(t, path)
    check_rendered(t, [MAGENTA], "reopened")


@scenario("pdfops.autosave_of_embedded_pdf_is_recoverable", "pdf")
def autosave(t: T) -> None:
    """The autosave of a document with an embedded PDF opens with its background and the unsaved stroke."""
    pages = [VIOLET, GREEN]
    path = linked_doc(t, pages)
    t.launch(path, settings=VIEW)
    t.park_pointer()
    t.check(t.save(), "saved with the PDF embedded")
    (t.work / "doc.pdf").unlink()
    reopen(t, path, {"tools.current": "pen", "autosaveEnabled": "true", "autosaveTimeout": "1"})
    box = find(t, VIOLET, canvas_area(t))
    t.drag([(box[0] + 60, box[1] + 60), (box[0] + 160, box[1] + 60)])
    autosaved = t.work / ".doc.autosave.xopp"
    # The interval is one minute, the shortest there is
    t.check(t.wait_for(lambda: autosaved.exists() and autosaved.stat().st_size > 100, 75, 0.5), "autosaved")
    time.sleep(1.0)
    assert t.app is not None
    t.app.kill()
    t.app.wait()
    path.unlink()
    got = embedded_pdf(t, autosaved)
    t.check(same_pages(got, pages), "the autosave embeds the PDF", str(got))
    recovered = t.work / "recovered.xopp"
    autosaved.rename(recovered)
    reopen(t, recovered)
    check_rendered_with_stroke(t, pages)


def check_rendered_with_stroke(t: T, pages: Sequence[Page]) -> None:
    order = shown_order(t.settle(timeout=4), pages, canvas_area(t))
    t.check(order == list(pages), "the recovered document renders the PDF", str([p.rgb for p in order]))
    t.check(len(t.doc().strokes) == 1, "and has the stroke drawn before the crash", str(len(t.doc().strokes)))


# --------------------------------------------------------------------------------------------------------- old files ---
def check_saved_embedded(t: T, path: Path, pages: int, msg: str) -> None:
    dirty(t)
    t.check(t.save(), f"{msg}: saved")
    got = embedded_pdf(t, path)
    t.check(len(got) == pages, f"{msg}: saved with the PDF embedded", str(got))


@scenario("pdfops.old_linked_and_sidecar_files", "pdf")
def old_files(t: T) -> None:
    """A linked PDF and a .xopp.bg.pdf sidecar open and are saved with the PDF embedded."""
    pages = [VIOLET, GREEN]
    linked = linked_doc(t, pages, name="linked.xopp", pdf_name="linked.pdf")
    color_pdf(t.work / "side.xopp.bg.pdf", pages)
    side = t.work / "side.xopp"
    with gzip.open(linked, "rb") as f:
        xml = f.read().decode()
    with gzip.open(side, "wb") as f:
        f.write(xml.replace(f'domain="absolute" filename="{t.work / "linked.pdf"}"',
                            'domain="attach" filename="bg.pdf"').encode())
    for path, source in ((linked, t.work / "linked.pdf"), (side, t.work / "side.xopp.bg.pdf")):
        t.kill_app()
        t.launch(path, settings=VIEW)
        t.park_pointer()
        check_rendered(t, pages, f"{path.name} opens")
        check_saved_embedded(t, path, 2, path.name)
        source.unlink()
        reopen(t, path)
        check_rendered(t, pages, f"{path.name} reopens without its old PDF")


FIXTURES = Path(__file__).resolve().parents[1] / "files" / "packaged_xopp"


@scenario("pdfops.packaged_fixtures", "pdf")
def packaged(t: T) -> None:
    """The old packaged fixtures with PDF and image backgrounds open, save and keep their background."""
    for name, extra in (("pdfBackground/new.xopp", ""), ("pdfBackground/old.xopp", "old.xopp.bg.pdf"),
                        ("imgBackground/new.xopp", ""), ("imgBackground/old.xopp", "old.xopp.bg_1.png")):
        kind = name.split("/")[0]
        folder = t.work / name.replace("/", "-")
        folder.mkdir()
        path = folder / Path(name).name
        path.write_bytes((FIXTURES / name).read_bytes())
        if extra:
            (folder / extra).write_bytes((FIXTURES / kind / extra).read_bytes())
        t.kill_app()
        t.launch(path, settings=VIEW)
        t.park_pointer()
        opened = t.settle(timeout=5, quiet=0.6)
        t.snap(f"{name}-opened", opened)
        if kind == "pdfBackground":
            check_saved_embedded(t, path, 2, name)
        else:
            dirty(t)
            t.check(t.save(), f"{name}: saved")
            image = Path(f"{path}.{t.doc().pages[0]['bg'].get('filename')}")
            t.check(image.exists(), f"{name}: the image is saved next to the document",
                    str(sorted(p.name for p in folder.iterdir())))
        if kind == "pdfBackground" and extra:
            (folder / extra).unlink()
        reopen(t, path)
        again = t.settle(timeout=5, quiet=0.6)
        t.snap(f"{name}-reopened", again)
        area = canvas_area(t)
        a, b = opened[area[1]:area[3], area[0]:area[2]], again[area[1]:area[3], area[0]:area[2]]
        changed = int((np.abs(a.astype(int) - b.astype(int)).sum(axis=2) > 40).sum())
        ink = int((np.abs(a.astype(int) - np.array((255, 255, 255))).sum(axis=2) > 40).sum())
        t.check(ink > 1000 and changed < 500, f"{name}: the same page is rendered after saving",
                f"non-white={ink} changed={changed}")


# -------------------------------------------------------------------------------------------------------- autoscroll ---
def hold_at_bottom(t: T, start: Point, done: Point, until: Rect, page: Page) -> None:
    """Drags from start to the lower edge of the sidebar, waits until the page scrolls into `until`, then drops behind
    it."""
    t.move(*start)
    time.sleep(0.1)
    t.down()
    time.sleep(0.1)
    for i in range(1, 21):
        t.move(start[0] + (done[0] - start[0]) * i / 20, start[1] + (done[1] - start[1]) * i / 20)
        time.sleep(0.02)
    t.check(t.wait_for(lambda: color_mask(t.frame(), page.rgb, until), 8), "the list scrolls while dragging")
    time.sleep(0.8)                               # to its end
    t.snap("scrolled")
    box = color_mask(t.frame(), page.rgb, until)
    assert box is not None
    t.move(box[2] - 3, centre(box)[1])            # two columns: right of its centre is behind it
    time.sleep(0.3)
    t.up()
    t.settle(timeout=4, quiet=0.4)


@scenario("pdfops.autoscroll_pages_while_dragging", "pdf")
def autoscroll_pages(t: T) -> None:
    """Holding a dragged page at the lower edge scrolls the Pages sidebar; it can be dropped at the end."""
    filler = [Page(200, 300, GREEN.rgb)] * 24
    pages = [Page(200, 300, VIOLET.rgb), *filler, Page(200, 300, ORANGE.rgb)]
    path = linked_doc(t, pages)
    t.launch(path, settings=SIDEBAR)
    t.park_pointer()
    first = find(t, VIOLET, SIDEBAR_AREA)
    t.check(color_mask(t.frame(), ORANGE.rgb, SIDEBAR_AREA) is None, "the last page is out of view")
    hold_at_bottom(t, centre(first), (centre(first)[0], 640), SIDEBAR_AREA, ORANGE)
    t.check(t.save(), "saved")
    nrs = [int(p["bg"]["pageno"]) for p in t.doc().pages]
    got = embedded_pdf(t, path)
    order = [got[n - 1].rgb for n in nrs]
    t.check(order[-1] == VIOLET.rgb and order[0] == GREEN.rgb and len(order) == len(pages), "the first page is now the last",
            str(order))


@scenario("pdfops.autoscroll_layers_while_dragging", "pdf")
def autoscroll_layers(t: T) -> None:
    """Holding a dragged layer at the lower edge scrolls the Layers sidebar; it can be dropped at the bottom."""
    names = [f"L{i}" for i in range(1, 16)]
    t.launch(layer_doc(t, names), settings=SIDEBAR)
    t.park_pointer()
    show_layers(t)
    before = t.settle()
    area = (0, 96, 180, 580)
    t.move(*row(0))
    time.sleep(0.1)
    t.down()
    time.sleep(0.1)
    for i in range(1, 21):
        t.move(ROW_X, ROW_Y0 + (575 - ROW_Y0) * i / 20)
        time.sleep(0.02)
    time.sleep(2.0)                               # to its end
    t.move(ROW_X, 600)                            # below the bottom row
    time.sleep(0.3)
    held = t.frame()
    t.snap("scrolled", held)
    x0, y0, x1, y1 = area
    changed = int((np.abs(before[y0:y1, x0:x1].astype(int) - held[y0:y1, x0:x1].astype(int)).sum(axis=2) > 40).sum())
    t.check(changed > 1500, "the list scrolls while dragging", str(changed))
    t.up()
    t.settle(timeout=4, quiet=0.4)
    check_layers(t, ["L15", *names[:-1]], "the top layer is dropped below the bottom one")
