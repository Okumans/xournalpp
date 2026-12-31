"""Picking the pages to print from their thumbnails, in the tab "Pages" of GTK's print dialog. And what a print and the
exports show of a hidden background."""
import subprocess
from pathlib import Path

from e2elib import Point, Rect, T, count_color, parse_ppm, region, scenario

from scenarios_pdfops import (BACKGROUND_ROW, GREEN, HIDE_BACKGROUND, ORANGE, SIDEBAR, SIDEBAR_AREA, TEAL, VIOLET, Page,
                              centre, click, click_with, export, find, linked_doc, open_export_dialog, pdf_pages, same_pages,
                              show_layers, thumbs)
from scenarios_print import (ACCENT, PRINT_BTN, REVERSE_CHECK, choose_print_to_file, dialog_open, dialog_up, out_pdf)

PAGES = [VIOLET, GREEN, ORANGE, TEAL]

# At 1280x720, calibrated from screenshots
GENERAL_TAB: Point = (342, 197)
PAGES_TAB: Point = (535, 197)
PICK_NONE: Point = (908, 243)
THUMBNAILS: Rect = (300, 275, 1030, 630)


def open_dialog(t: T, command: str) -> None:
    t.open_window(command)
    t.check(bool(t.wait_for(lambda: dialog_open(t), 6)), f'"{command}" opens the print dialog')


def print_it(t: T) -> list[Page]:
    out = out_pdf(t)
    out.unlink(missing_ok=True)
    click(t, PRINT_BTN)
    t.check(t.wait_for(lambda: out.exists() and out.stat().st_size > 100, 15), "the PDF is written")
    t.settle(timeout=3)
    return pdf_pages(out)


def selected(t: T, page: Page) -> bool:
    """The thumbnail has the accent frame."""
    x0, y0, x1, y1 = find(t, page, THUMBNAILS)
    return count_color(region(t.frame(), x0 - 5, y0 - 5, x1 + 5, y1 + 5), ACCENT, tol=60) > 100


@scenario("print.pick_pages", "print")
def pick_pages(t: T) -> None:
    """Pages picked on the thumbnails are printed, together with Reverse of the tab General."""
    t.launch(linked_doc(t, PAGES), settings=SIDEBAR)
    t.park_pointer()
    thumbs(t, PAGES)

    open_dialog(t, "print")
    choose_print_to_file(t)
    click(t, REVERSE_CHECK)
    click(t, PAGES_TAB)
    t.snap("pages-tab")
    t.check(all(selected(t, p) for p in PAGES), "all pages are selected at first")
    click(t, PICK_NONE)
    t.check(not dialog_up(t), "without a page, there is nothing to print")
    click(t, centre(find(t, GREEN, THUMBNAILS)))
    click(t, centre(find(t, TEAL, THUMBNAILS)))
    t.snap("picked")
    t.check([selected(t, p) for p in PAGES] == [False, True, False, True], "the clicked pages are selected")
    click(t, GENERAL_TAB)
    t.snap("general-tab")
    got = print_it(t)
    t.check(same_pages(got, [TEAL, GREEN]), "exactly the two clicked pages are printed, in reverse order", str(got))


@scenario("print.selected_pages", "print")
def selected_pages(t: T) -> None:
    """Print Selected Pages starts with the pages selected in the sidebar."""
    t.launch(linked_doc(t, PAGES), settings=SIDEBAR)
    t.park_pointer()
    thumbs(t, PAGES)
    click(t, centre(find(t, VIOLET, SIDEBAR_AREA)))
    click_with(t, centre(find(t, ORANGE, SIDEBAR_AREA)), "ctrl")

    open_dialog(t, "print selected pages")
    choose_print_to_file(t)
    t.snap("general-tab")
    click(t, PAGES_TAB)
    t.snap("pages-tab")
    t.check([selected(t, p) for p in PAGES] == [True, False, True, False], "the pages of the sidebar are selected")
    got = print_it(t)
    t.check(same_pages(got, [VIOLET, ORANGE]), "the pages selected in the sidebar are printed", str(got))


def png_pixel(t: T, png: Path) -> tuple[int, int, int]:
    """A pixel near the bottom right corner, over white."""
    ppm = t.work / "pixel.ppm"
    subprocess.run(["convert", str(png), "-background", "white", "-flatten", str(ppm)], check=True, timeout=30)
    img = parse_ppm(ppm.read_bytes())
    r, g, b = (int(v) for v in img[img.shape[0] - 5, img.shape[1] - 5])
    return r, g, b


@scenario("export.hidden_background", "print")
def hidden_background(t: T) -> None:
    """The canvas shows a checkerboard for a hidden background; an export and a print show nothing of it."""
    stroke = '<layer><stroke tool="pen" color="#000000ff" width="6">30 40 200 40</stroke></layer>'
    t.launch(linked_doc(t, [VIOLET, GREEN], content=["<layer/>", stroke]), settings=SIDEBAR)
    t.park_pointer()
    show_layers(t)
    t.click(*BACKGROUND_ROW, btn="right")
    t.settle(timeout=3, quiet=0.4)
    click(t, HIDE_BACKGROUND)                     # of page 2, the current one: more of it is on screen
    t.snap("canvas-hidden")

    white = Page(GREEN.width, GREEN.height, (255, 255, 255))
    out = t.work / "hidden.pdf"
    open_export_dialog(t, "export as pdf")
    t.choose_file(out)
    t.check(t.wait_for(lambda: out.exists() and out.stat().st_size > 100, 15), "the PDF is written")
    got = pdf_pages(out)
    t.check(same_pages(got, [VIOLET, white]), "PDF: the hidden page is white, the other one is kept", str(got))
    t.check(subprocess.run(["qpdf", "--check", str(out)], capture_output=True, timeout=30).returncode == 0,
            "qpdf finds nothing wrong")

    open_export_dialog(t, "export as...")
    out = t.work / "hidden.png"
    export(t, out, format_downs=1)
    second = t.work / "hidden-2.png"
    t.check(t.wait_for(lambda: second.exists() and second.stat().st_size > 100, 15), "the images are written",
            str(sorted(p.name for p in t.work.iterdir())))
    if second.exists():
        t.check(png_pixel(t, second) == (255, 255, 255), "PNG: the hidden page is white", str(png_pixel(t, second)))

    open_dialog(t, "print")
    choose_print_to_file(t)
    got = print_it(t)
    t.check(same_pages(got, [VIOLET, white]), "print: nothing but paper for the hidden background", str(got))
