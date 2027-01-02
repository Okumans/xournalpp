"""Application level scenarios: launch, decorations, files, dialogs, pages, layers, zoom, sidebar, PDF, images."""
import os
import re
import time
from collections.abc import Callable
from pathlib import Path

import shutil
import subprocess
from glob import glob

import numpy as np

from e2elib import (HEADER_BOTTOM, STATUS, STATUS_TOP, AppSettings, Frame, StrokeSpec, T, count_color, frame_diff,
                    make_pdf, parse_ppm, read_xopp, region, scenario, write_solid_png, xopp_xml)

BOX: StrokeSpec = {"pts": [(250, 150), (350, 150), (350, 230), (250, 230), (250, 150)], "color": "#000000ff",
                   "width": 2.0}


def dialog_visible(t: T, before: Frame, min_px: int = 20000) -> bool:
    """A modal dialog / popover shows up as a large pixel change."""
    return frame_diff(before, t.frame()) > min_px


def wait_dialog(t: T, before: Frame, timeout: float = 6, min_px: int = 20000) -> bool:
    return t.wait_for(lambda: dialog_visible(t, before, min_px), timeout, 0.15)


# --------------------------------------------------------------------------------------------------------------
@scenario("app.launch_blank", "app")
def launch_blank(t: T) -> None:
    t.start()
    img = t.frame()
    t.snap("blank")
    t.check(t.alive(), "application stays alive after the window is mapped")
    t.check(t.page_rect is not None, "a white page is visible in the canvas", str(t.page_rect))
    if t.page_rect:
        w = t.page_rect[2] - t.page_rect[0] + 1
        h = t.page_rect[3] - t.page_rect[1] + 1
        # The header bar + status line leave a canvas slightly under 480px tall: the page may be clipped vertically.
        t.check(abs(w - 800) <= 2 and 460 <= h <= 482, "fixture page 800x480pt renders at 1:1 (zoom 100%)", f"{w}x{h}")
    bar = region(img, 0, 0, 1280, HEADER_BOTTOM)
    t.check(int((bar.sum(axis=2) < 600).sum()) > 400, "header bar + tool strip rendered (dark glyph pixels present)", "")
    log = (t.work / "app.log").read_text(errors="replace")
    t.check("Could not find UI Widget" not in log, "all header bar widgets exist in main.ui")
    status = region(img, 0, STATUS_TOP, 1280, 720)
    t.check(int((status.sum(axis=2) < 600).sum()) > 100, "status line rendered below the canvas")


@scenario("app.no_client_side_decorations", "app")
def no_csd(t: T) -> None:
    """The compositor (cage -d) offers server-side decorations; the app must not paint its own titlebar/frame."""
    t.launch(None, extra_env={"WAYLAND_DEBUG": "1"})
    t.park_pointer()
    img = t.settle()
    t.snap("topleft")
    log = (t.work / "app.log").read_text(errors="replace")
    set_modes = re.findall(r"zxdg_toplevel_decoration_v1@\d+\.set_mode\((\d)\)", log)
    cfgs = re.findall(r"zxdg_toplevel_decoration_v1@\d+\.configure\((\d)\)", log)
    t.note(f"decoration set_mode requests={set_modes} configure events={cfgs}")
    t.check("1" not in set_modes, "app never requests client-side decoration mode", str(set_modes))
    # CSD windows have rounded/transparent corners -> compositor background shows through at (0,0) and (W-1,0)
    corners = [img[0, 0], img[0, 1279], img[719, 0], img[719, 1279]]
    t.check(all(int(c.sum()) > 60 for c in corners), "window corners are opaque (no rounded CSD corners)",
            str([tuple(int(v) for v in c) for c in corners]))
    first = region(img, 0, 0, 1280, 4)
    t.check(int(first.mean()) > 150, "top rows are header bar content, not a CSD headerbar/shadow", str(int(first.mean())))
    t.check("headerBar" not in log, "no 'Could not find UI Widget headerBar' warning at startup",
            "app.log mentions headerBar" if "headerBar" in log else "")


@scenario("app.window_fills_output", "app")
def window_fills(t: T) -> None:
    t.launch(None)
    t.park_pointer()
    img = t.settle()
    t.snap("fill")
    black_rows = int((img.sum(axis=(1, 2)) == 0).sum())
    t.check(black_rows == 0, "window covers the whole 1280x720 output (no black strips)", f"black rows={black_rows}")


@scenario("app.toolbar_fits_window", "app")
def toolbar_fits(t: T) -> None:
    """libadwaita warns when the toolbar's minimum width exceeds the window (header end buttons get clipped)."""
    t.launch(None)
    t.settle()
    log = (t.work / "app.log").read_text(errors="replace")
    t.check("exceeds AdwBreakpointBin width" not in log, "toolbar minimum width fits the window",
            "Adwaita warns: AdwToolbarView exceeds AdwBreakpointBin width (requested 1452 px, 1280 available)"
            if "exceeds AdwBreakpointBin" in log else "")
    img = t.frame()
    end = region(img, 1240, 8, 1280, 46)
    t.check(int((end.sum(axis=2) < 450).sum()) > 20, "header bar main menu button is not clipped at the right window edge",
            f"dark px={int((end.sum(axis=2) < 450).sum())}")


# --------------------------------------------------------------------------------------------------------------
@scenario("file.save_reopen_roundtrip", "file")
def save_reopen(t: T) -> None:
    t.start(strokes=[BOX])
    t.tool("pen")
    t.drag([t.pt(450, 150), t.pt(550, 200), t.pt(650, 150)])
    t.snap("before-save")
    t.check(t.save(), "Ctrl+S writes the file")
    d1 = t.doc()
    t.park_pointer()
    t.settle()
    pr = t.page()
    # Skip the left strip: the crash-recovery prompt shown after kill_app overlaps the page edge there.
    page_img = region(t.frame(), pr[0] + 80, pr[1], pr[2] + 1, pr[3] + 1).copy()
    t.kill_app()
    t.launch(t.doc_path)
    t.park_pointer()
    t.settle()
    t.find_page()
    t.snap("reopened")
    d2 = t.doc()
    t.check(len(d2.strokes) == len(d1.strokes) == 2, "reopened file still has both strokes", f"{len(d2.strokes)}")
    # Same window layout on both launches.
    img2 = region(t.frame(), pr[0] + 80, pr[1], pr[2] + 1, pr[3] + 1)
    diff = frame_diff(page_img, img2)
    t.check(diff < 200, "page renders identically after reopening the saved file", f"differing px={diff} rect={pr}")


@scenario("file.new_doc_save_as_dialog", "file")
def save_as_dialog(t: T) -> None:
    t.launch(None)
    t.park_pointer()
    t.settle()
    t.tool("pen")
    t.drag([(500, 300), (650, 350), (700, 300)])
    before = t.frame()
    t.command("save as", settle=False)
    shown = wait_dialog(t, before)
    t.snap("save-as-dialog")
    t.check(bool(shown), "the Save As command opens the file chooser")
    target = t.work / "saved-as.xopp"
    t.choose_file(target)
    ok = t.wait_for(lambda: target.exists() and target.stat().st_size > 50, 10)
    t.check(bool(ok), "typing a path and Enter writes the .xopp", str(target))
    if ok:
        t.doc_path = target
        d = t.doc()
        t.check(len(d.strokes) == 1, "saved file contains the drawn stroke", f"{len(d.strokes)}")
    t.snap("after-save-as")


@scenario("file.picture_is_not_overwritten", "file")
def picture_is_not_overwritten(t: T) -> None:
    """A picture opened as a document is only its background: Ctrl+S asks for a name instead of replacing it."""
    picture = t.work / "photo.png"
    write_solid_png(picture, 600, 400)
    original = picture.read_bytes()
    t.launch(picture)
    t.park_pointer()
    t.settle()
    t.tool("pen")
    t.drag([(600, 350), (700, 380)])
    t.combo("ctrl+s")
    t.check(t.wait_for(t.file_chooser_open, 20), "Ctrl+S asks for a name")
    t.snap("name")
    t.check(picture.read_bytes() == original, "the picture is as it was while the name is asked")
    target = t.work / "photo.xopp"
    t.choose_file(target)
    t.check(t.wait_for(lambda: len(read_xopp(target).strokes) == 1, 10), "the notebook has the stroke")
    t.check("photo.png" in xopp_xml(target).decode(), "the notebook names the picture")
    t.check(picture.read_bytes() == original, "the picture is as it was after saving")

    t.kill_app()
    t.launch(target)
    t.park_pointer()
    img = t.settle()
    t.snap("reopened")
    t.check(count_color(img, (0, 0, 255)) > 10000, "the reopened notebook shows the picture")


@scenario("file.external_change_asks_before_overwrite", "file")
def external_change_asks_before_overwrite(t: T) -> None:
    """When another program changes the notebook on disk, Ctrl+S asks before overwriting and Escape cancels."""
    doc = t.fixture("lecture-notes.xopp", width=800, height=480, strokes=[BOX])
    t.launch(doc)
    t.park_pointer()
    t.settle()
    t.tool("pen")
    t.drag([(450, 200), (580, 260)])
    t.settle(quiet=0.2)

    # Another program writes a newer version of the file on disk
    other = t.fixture("external-version.xopp", width=800, height=480, strokes=[BOX, BOX])
    external_bytes = other.read_bytes()
    doc.write_bytes(external_bytes)
    st = doc.stat()
    os.utime(doc, (st.st_atime + 60, st.st_mtime + 60))

    t.park_pointer()
    before = t.frame()
    t.combo("ctrl+s")
    t.check(wait_dialog(t, before), "Ctrl+S asks when the file was changed by another program")
    t.settle(quiet=0.4)
    t.snap("external-change-dialog")

    dialog_frame = t.frame()
    t.key("Escape")
    t.check(t.wait_for(lambda: frame_diff(dialog_frame, t.frame()) > 20000, 6), "Escape cancels the dialog")
    t.check(doc.read_bytes() == external_bytes, "Cancel leaves the external version untouched")


@scenario("file.open_dialog", "file")
def open_dialog(t: T) -> None:
    f = t.fixture("to-open.xopp", width=800, height=480, strokes=[BOX])
    t.launch(None)
    t.park_pointer()
    t.settle()
    before = t.frame()
    t.combo("ctrl+o")
    t.check(bool(wait_dialog(t, before)), "Ctrl+O shows a file chooser")
    t.snap("open-dialog")
    t.choose_file(f, save=False)
    time.sleep(0.6)
    img = t.settle()
    t.snap("opened")
    # the box outline is black on white: look for dark pixels on the page region
    dark = int(((img[..., 0] < 60) & (img[..., 1] < 60) & (img[..., 2] < 60))[130:650, 300:1000].sum())
    t.check(dark > 150, "opened document is rendered (black stroke pixels on canvas)", f"dark px={dark}")


@scenario("file.quit_discard", "file")
def quit_discard(t: T) -> None:
    t.start()
    t.tool("pen")
    t.drag([t.pt(300, 200), t.pt(500, 260)])
    before = t.frame()
    t.combo("ctrl+q")
    shown = wait_dialog(t, before, min_px=8000)
    t.snap("quit-dialog")
    t.check(bool(shown), "Ctrl+Q with unsaved changes shows the save/discard dialog")
    size_before = t.doc_path.stat().st_size
    t.click(661, 416)  # "Discard"
    t.check(t.wait_exit(8), "choosing Discard quits the application")
    t.check(t.doc_path.stat().st_size == size_before, "document on disk is untouched by Discard")


@scenario("file.quit_cancel", "file")
def quit_cancel(t: T) -> None:
    t.start()
    t.drag([t.pt(300, 200), t.pt(500, 260)])
    before = t.frame()
    t.combo("ctrl+q")
    wait_dialog(t, before, min_px=8000)
    t.click(661, 360)  # Cancel
    dismissed = t.wait_for(lambda: frame_diff(before, t.frame()) < 14000, timeout=3)
    t.check(t.alive(), "Cancel keeps the application running")
    t.snap("after-cancel")
    t.check(bool(dismissed), "the dialog is dismissed after Cancel")


@scenario("file.quit_save", "file")
def quit_save(t: T) -> None:
    t.start()
    t.drag([t.pt(300, 200), t.pt(500, 260)])
    before = t.frame()
    t.combo("ctrl+q")
    wait_dialog(t, before, min_px=8000)
    mt = t.doc_path.stat().st_mtime_ns
    # dialog's third button: "Save" (file already has a path)
    t.click(661, 472)
    ok = t.wait_exit(8)
    t.check(ok, "Save in the quit dialog saves and quits")
    t.check(t.doc_path.stat().st_mtime_ns != mt and len(t.doc().strokes) == 1, "stroke was saved before exit")


def select_and_move(t: T) -> None:
    """Draw a stroke, select it and drag it 100 points down: the selection stays."""
    t.start()
    t.tool("pen")
    t.drag([t.pt(300, 200), t.pt(500, 200)])
    t.combo("ctrl+a")
    t.settle()
    t.drag([t.pt(400, 200), t.pt(400, 300)])


@scenario("file.quit_save_with_selection", "file")
def quit_save_with_selection(t: T) -> None:
    select_and_move(t)
    before = t.frame()
    t.combo("ctrl+q")
    wait_dialog(t, before, min_px=8000)
    t.click(661, 472)  # "Save"
    t.check(t.wait_exit(8) and t.app is not None and t.app.returncode == 0, "Save quits cleanly with a selection")
    strokes = t.doc().strokes
    t.check(len(strokes) == 1 and abs(strokes[0].bbox[1] - 300) < 15, "the moved stroke is saved",
            str([s.bbox for s in strokes]))


@scenario("file.quit_discard_with_selection", "file")
def quit_discard_with_selection(t: T) -> None:
    select_and_move(t)
    before = t.frame()
    t.combo("ctrl+q")
    wait_dialog(t, before, min_px=8000)
    t.click(661, 416)  # "Discard"
    t.check(t.wait_exit(8) and t.app is not None and t.app.returncode == 0, "Discard quits cleanly with a selection")


# --------------------------------------------------------------------------------------------------------------
@scenario("dialog.settings_opens", "dialogs")
def settings_dialog(t: T) -> None:
    t.start()
    before = t.frame()
    t.command("preferences", settle=False)
    shown = wait_dialog(t, before, min_px=30000)
    t.snap("preferences")
    t.check(bool(shown), "the Preferences command opens the settings window")
    t.check(t.alive(), "application alive with settings open")
    t.key("Escape")
    t.settle(timeout=3)
    t.snap("closed")


@scenario("toolbar.switch_layout", "dialogs")
def toolbar_switch(t: T) -> None:
    """Layouts are picked by name from the command palette (they also live in View > Toolbars)."""
    t.start()
    before = t.frame()
    pick_layout(t, "toolbars more tools")
    after = t.settle()
    t.snap("more-tools-layout")
    t.check(frame_diff(before[:HEADER_BOTTOM], after[:HEADER_BOTTOM]) > 3000,
            "selecting another toolbar layout re-renders the toolbars")
    t.check(glyph_px(after) > glyph_px(before) * 1.15, "Keyboard (more tools) adds buttons to the tool strip",
            f"{glyph_px(before)} -> {glyph_px(after)}")
    pick_layout(t, "toolbars minimal")
    minimal = t.settle()
    t.snap("minimal-layout")
    t.check(glyph_px(minimal) < glyph_px(before) * 0.7, "the Minimal layout has fewer tool strip buttons",
            f"{glyph_px(before)} -> {glyph_px(minimal)}")
    t.check(t.alive(), "application still alive")


def glyph_px(img: Frame) -> int:
    """Dark glyph pixels of the header bar (the tool strip's icons)."""
    return int((region(img, 0, 0, 1280, HEADER_BOTTOM).sum(axis=2) < 450).sum())


def pick_layout(t: T, query: str) -> None:
    t.search_palette(query)
    t.snap("palette-" + query.replace(" ", "-").replace("+", "p"))
    t.key("Return")
    t.park_pointer()
    t.settle(timeout=3)


@scenario("dialog.about_help_menu", "dialogs")
def help_menu(t: T) -> None:
    """The primary menu (Ctrl+Shift+M) is driven with its mnemonics: H opens the Help submenu."""
    t.start()
    t.combo("ctrl+shift+m")
    menu = t.settle(timeout=2, quiet=0.2)
    t.snap("main-menu")
    t.key("h")
    help_open = t.settle(timeout=2, quiet=0.2)
    t.snap("help-menu")
    t.check(frame_diff(menu, help_open) > 3000, "Help menu opens")
    t.key("Escape")
    t.key("Escape")


@scenario("ui.sidebar_page_previews", "ui")
def sidebar(t: T) -> None:
    t.start(pages=3, strokes=[{**BOX, "page": 0}, {**BOX, "page": 1, "color": "#ff0000ff"}, {**BOX, "page": 2}])
    before = t.frame()
    t.command("show sidebar")
    t.settle(timeout=4)
    time.sleep(0.8)
    img = t.settle()
    t.snap("sidebar")
    t.check(frame_diff(before, img) > 20000, "the Show Sidebar command reveals the sidebar")
    # thumbnails: white rectangles in the left ~250px region below the tab row
    left = img[110:650, 0:260]
    white = (left[..., 0] > 245) & (left[..., 1] > 245) & (left[..., 2] > 245)
    t.check(int(white.sum()) > 5000, "sidebar shows white page-preview thumbnails", f"white px={int(white.sum())}")
    red = count_color(left, (255, 0, 0), tol=120)
    t.check(red > 5, "the red stroke of page 2 is visible in its preview thumbnail", f"red px={red}")


# Vertical side toolbars are taller than the window: they must scroll instead of stretching the window, and they sit
# OUTSIDE the sidebar ([tbLeft | sidebar | canvas] and [tbLeft | canvas | sidebar]), as in the GTK3 layout.
SIDE_TOOLBAR_INI = (
    "[SideTest]\n"
    "name=SideTest\n"
    "toolbarTop1=SAVE,NEW,OPEN,SEPARATOR,PEN,HIGHLIGHTER,ERASER\n"
    "toolbarLeft1=COLOR(1),COLOR(2),COLOR(3),COLOR(4),COLOR(5),COLOR(6),COLOR(7),COLOR(8),COLOR(9),COLOR(10),SEPARATOR,"
    "COLOR_SELECT,ZOOM_FIT,SEPARATOR,DRAW_CIRCLE,DRAW_RECTANGLE,DRAW_ARROW,DRAW_COORDINATE_SYSTEM,GRID_SNAPPING,"
    "SEPARATOR,PEN,HIGHLIGHTER,ERASER,TEXT,IMAGE\n"
)


def _side_toolbar_scenario(t: T, sidebar_right: bool) -> None:
    cfg = t.xdg / "config" / "xournalpp"
    cfg.mkdir(parents=True, exist_ok=True)
    (cfg / "toolbar.ini").write_text(SIDE_TOOLBAR_INI)
    t.start(settings={"showSidebar": "true", "sidebarOnRight": "true" if sidebar_right else "false",
                      "selectedToolbar": "SideTest", "maximized": "false"})
    img = t.settle()
    t.snap("sidebar-right" if sidebar_right else "sidebar-left")
    log = (t.work / "app.log").read_text(errors="replace")
    t.check("Adwaita-WARNING" not in log and "exceeds AdwBreakpointBin" not in log,
            "no Adwaita size warning with a tall vertical toolbar")
    t.check(img.shape[0] == 720, "window still fits the 720px output", str(img.shape))
    # The first left toolbar floats over the canvas as a card: at the window edge when the page sidebar is on the
    # right, just right of the page sidebar when it is on the left.
    def white(r: Frame) -> int:
        return int(((r[..., 0] > 253) & (r[..., 1] > 253) & (r[..., 2] > 253)).sum())

    card_x = 10 if sidebar_right else 190
    col = region(img, card_x, 120, card_x + 40, 680)
    t.check(int((col.sum(axis=2) < 600).sum()) > 400, "floating color card sits beside the canvas edge",
            f"x={card_x}")
    t.check(white(col) > 3000, "the card has its own light background over the grey canvas", f"white={white(col)}")
    if sidebar_right:
        t.check(white(region(img, 160, 170, 320, 620)) > 3000, "canvas (page) is right of the card, not the sidebar")
        tabs = region(img, 1100, HEADER_BOTTOM + 42, 1280, HEADER_BOTTOM + 42 + 35)
        t.check(int((tabs.sum(axis=2) < 500).sum()) > 60, "sidebar tab row is on the right edge")
        bottom = region(img, 1100, 670, 1280, 716)
    else:
        t.check(white(region(img, 8, 100, 130, 170)) > 3000, "sidebar (page thumbnail) is left of the card",
                f"white={white(region(img, 8, 100, 130, 170))}")
        bottom = region(img, 0, 650, 178, 690)
    t.check(int((bottom.sum(axis=2) < 600).sum()) > 30,
            "sidebar bottom action buttons are inside the window (not clipped)")


@scenario("ui.side_toolbar_left_sidebar_left", "ui")
def side_toolbar_sidebar_left(t: T) -> None:
    _side_toolbar_scenario(t, False)


@scenario("ui.side_toolbar_left_sidebar_right", "ui")
def side_toolbar_sidebar_right(t: T) -> None:
    _side_toolbar_scenario(t, True)


def _sidebar_width(img: Frame, right: bool) -> int:
    """Width of the sidebar on screen: how far its background goes, below the page cards."""
    row = img[640].astype(int)
    if right:
        row = row[::-1]
    other = np.abs(row - row[2]).sum(axis=1) > 6
    edges = other[2:].nonzero()[0]
    return (int(edges[0]) if edges.size else 0) + 2


def _sidebar_resize_scenario(t: T, right: bool) -> None:
    settings: AppSettings = {"showSidebar": "true", "sidebarOnRight": "true" if right else "false"}
    t.start(settings=settings, pages=2)

    def x(width: float) -> float:
        """The middle of the resize handle of a sidebar that is `width` wide"""
        return 1280 - width + 4 if right else width - 4

    def drag(start: float, end: float, result: int) -> None:
        t.move(x(start), 500)
        t.settle(timeout=2, quiet=0.2)
        t.down()
        for i in range(1, 21):
            t.move(x(start + (end - start) * i / 20), 500 + i)
            time.sleep(0.02)
        t.snap("dragging")
        t.up()
        t.move(640, 40)
        t.settle(timeout=3, quiet=0.4, until=has_width(result))

    def has_width(expected: int) -> Callable[[Frame], bool]:
        return lambda f: abs(_sidebar_width(f, right) - expected) <= 1

    def width() -> int:
        return _sidebar_width(t.frame(), right)

    t.move(700, 400)
    for _ in range(4):
        t.scroll(1)
    t.move(640, 40)
    # The gap between the two pages, seen in a column that both show; it is below 600 before the page is scrolled
    column = (slice(120, 650), 700)
    before = t.settle(until=lambda f: bool((f[120:300, 700].min(axis=1) < 200).any()))
    t.snap("scrolled")
    t.check(abs(width() - 180) <= 1, "the sidebar starts with the default width", str(width()))

    drag(180, 330, 330)
    t.snap("dragged")
    t.check(abs(width() - 330) <= 1, "the edge follows the pointer", str(width()))
    t.check(int(np.abs(before[column].astype(int) - t.frame()[column].astype(int)).sum(axis=1).astype(bool).sum()) < 5,
            "the canvas is still scrolled to the same place")

    drag(330, 1100, 640)
    t.check(abs(width() - 640) <= 1, "half of the window is left for the canvas", str(width()))
    drag(640, 40, 180)
    t.check(abs(width() - 180) <= 1, "the sidebar keeps its minimum width", str(width()))

    drag(180, 270, 270)
    t.combo("ctrl+q")
    t.check(t.wait_exit(), "the app closes")
    t.launch(t.doc_path, keep_settings=True)
    t.move(640, 40)
    t.settle(until=has_width(270))
    t.snap("restarted")
    t.check(abs(width() - 270) <= 1, "the width is kept across a restart", str(width()))

    t.click(x(270), 500, count=2)
    t.move(640, 40)
    t.settle(timeout=3, quiet=0.4, until=has_width(180))
    t.check(abs(width() - 180) <= 1, "a double click restores the default width", str(width()))


@scenario("ui.sidebar_resize_left", "ui")
def sidebar_resize_left(t: T) -> None:
    _sidebar_resize_scenario(t, False)


@scenario("ui.sidebar_resize_right", "ui")
def sidebar_resize_right(t: T) -> None:
    _sidebar_resize_scenario(t, True)


# --------------------------------------------------------------------------------------------------------------
@scenario("pages.add_delete_navigate", "pages")
def pages(t: T) -> None:
    t.start()
    t.command("new page after")
    t.settle()
    t.snap("page-added")
    t.command("first page")
    t.settle()
    t.drag([t.pt(300, 200), t.pt(500, 220)])      # stroke on page 1 (after navigating to first page)
    t.command("last page")
    t.settle()
    t.snap("last-page")
    # now on page 2: draw a red stroke
    t.page_rect = None
    t.find_page()
    t.color("red")
    t.drag([t.pt(300, 300), t.pt(500, 320)])
    t.save()
    d = t.doc()
    t.check(len(d.pages) == 2, "Insert Page adds a second page", f"pages={len(d.pages)}")
    if len(d.pages) == 2:
        p0 = [s for s in d.strokes if s.page == 0]
        p1 = [s for s in d.strokes if s.page == 1]
        t.check(len(p0) == 1 and len(p1) == 1, "one stroke on each page (First/Last navigation hit the right page)",
                f"p0={len(p0)} p1={len(p1)}")
    # delete the last page
    t.command("delete page")
    t.settle(timeout=3)
    t.snap("after-delete-click")
    # a confirmation is not expected; page count drops to 1
    t.save()
    d = t.doc()
    t.check(len(d.pages) == 1, "Delete Page removes the current page", f"pages={len(d.pages)}")


@scenario("layers.add_draw_save", "pages")
def layers(t: T) -> None:
    t.start()
    t.drag([t.pt(300, 150), t.pt(400, 150)])
    t.command("add a layer above")
    t.settle()
    t.snap("layer-added")
    t.color("red")
    t.drag([t.pt(300, 250), t.pt(400, 250)])
    t.save()
    d = t.doc()
    layers_n = len(d.pages[0]["layers"])
    t.check(layers_n == 2, "Journal > Add a layer above creates a second layer", f"layers={layers_n}")
    if layers_n == 2:
        l0, l1 = d.pages[0]["layers"]
        t.check(len(l0["strokes"]) == 1 and len(l1["strokes"]) == 1, "each layer holds its own stroke",
                f"{len(l0['strokes'])}/{len(l1['strokes'])}")
    before = t.frame()
    t.click(*STATUS["layer"])
    t.settle(timeout=2)
    t.snap("layer-dropdown")
    t.check(frame_diff(before, t.frame()) > 3000, "clicking the layer in the status line opens the layer chooser")


# --------------------------------------------------------------------------------------------------------------
def page_geom(t: T) -> tuple[int, int] | None:
    r = t.find_page()
    return None if r is None else (r[2] - r[0] + 1, r[3] - r[1] + 1)


@scenario("view.zoom_buttons_and_ctrl_wheel", "view")
def zoom(t: T) -> None:
    t.start()
    base = page_geom(t)
    t.command("zoom out")
    t.settle()
    out = page_geom(t)
    t.snap("zoom-out")
    t.check(out and base and out[0] < base[0], "Zoom Out shrinks the page", f"{base} -> {out}")
    t.command("normal size")
    t.settle()
    now = page_geom(t)
    t.check(now and abs(now[0] - 800) <= 3, "Normal Size (100%) restores 1:1", str(now))
    # ctrl + wheel zoom
    t.move(700, 380)
    t.mod_down("ctrl")
    t.scroll(dy=-3)
    t.mod_up("ctrl")
    # the zoomed page is rendered a moment later: the screen is still until then
    t.wait_for(lambda: (g := page_geom(t)) is not None and g[0] > 800, 4, what="zoomed in")
    t.settle()
    big = page_geom(t)
    t.snap("ctrl-wheel-in")
    t.check(big and big[0] > 800, "Ctrl+wheel up zooms in", f"{big}")
    t.mod_down("ctrl")
    t.scroll(dy=6)
    t.mod_up("ctrl")
    t.wait_for(lambda: big is not None and (g := page_geom(t)) is not None and g[0] < big[0], 4, what="zoomed out")
    t.settle()
    small = page_geom(t)
    t.check(small and big and small[0] < big[0], "Ctrl+wheel down zooms out", f"{big} -> {small}")
    t.command("zoom to fit")
    t.settle()
    fit = page_geom(t)
    t.snap("zoom-fit")
    t.check(fit is not None, "Zoom to fit keeps the page visible", str(fit))


@scenario("view.scroll_and_hand_pan", "view")
def scroll_pan(t: T) -> None:
    # tall page: 800 x 1400 pt => needs vertical scrolling at 100%
    t.page_w = 800
    lower_box: StrokeSpec = {"pts": [(250, 520), (450, 520), (450, 620), (250, 620), (250, 520)], "color": "#000000ff",
                             "width": 2.0}
    bottom_box: StrokeSpec = {"pts": [(250, 860), (450, 860), (450, 960), (250, 960), (250, 860)], "color": "#000000ff",
                              "width": 2.0}
    p = t.fixture("tall.xopp", width=800, height=1400, strokes=[BOX, lower_box, bottom_box])
    t.launch(p)
    t.park_pointer()
    t.settle()
    first = t.frame()
    t.move(700, 380)
    t.scroll(dy=4)
    time.sleep(0.5)
    scrolled = t.settle()
    t.snap("scrolled")
    t.check(frame_diff(first, scrolled) > 5000, "mouse wheel scrolls the document")
    # hand tool: drag the page upwards by 150px
    t.tool("hand")
    before = t.settle()
    t.drag([(700, 500), (700, 350)], step=5)
    after = t.settle()
    t.snap("hand-panned")
    t.check(frame_diff(before, after) > 5000, "Hand tool drag pans the page")
    t.save()
    t.check(len(t.doc().strokes) == 3, "panning with the hand tool draws nothing", f"{len(t.doc().strokes)}")


# --------------------------------------------------------------------------------------------------------------
@scenario("pdf.open_annotate_save", "pdf")
def pdf_annotate(t: T) -> None:
    pdf = t.work / "sample.pdf"
    make_pdf(pdf, pages=2)
    t.launch(pdf)
    t.park_pointer()
    img = t.settle(timeout=8)
    time.sleep(1.0)
    img = t.settle(timeout=8)
    t.snap("pdf-loaded")
    red = count_color(img[110:650, :], (230, 51, 51), tol=60)
    t.check(red > 2000, "PDF background is rendered (red rectangle of page 1 visible)", f"red px={red}")
    dark = int(((img[..., 0] < 80) & (img[..., 1] < 80) & (img[..., 2] < 80))[110:650, 300:1000].sum())
    t.check(dark > 300, "PDF text glyphs are rendered", f"dark px={dark}")
    # annotate: draw with the pen over the PDF
    t.tool("pen")
    t.color("black")
    t.drag([(520, 300), (600, 360), (680, 300)])
    t.snap("annotated")
    target = t.work / "annotated.xopp"
    before = t.frame()
    t.command("save as", settle=False)
    wait_dialog(t, before)
    t.choose_file(target)
    ok = t.wait_for(lambda: target.exists() and target.stat().st_size > 50, 10)
    t.check(bool(ok), "annotated PDF project saved as .xopp")
    if ok:
        t.doc_path = target
        d = t.doc()
        t.check(len(d.pages) == 2, "document has the 2 PDF pages", f"{len(d.pages)}")
        t.check(len(d.strokes) == 1, "annotation stroke saved", f"{len(d.strokes)}")
        t.check(d.pages[0]["bg"].get("type") == "pdf", "page 1 background is the PDF", str(d.pages[0]["bg"]))


@scenario("pdf.export_pdf", "pdf")
def pdf_export(t: T) -> None:
    t.start(strokes=[BOX])
    out = t.work / "exported.pdf"
    before = t.frame()
    t.command("export as pdf", settle=False)
    shown = wait_dialog(t, before)
    t.snap("export-dialog")
    t.check(bool(shown), "the Export as PDF command opens a file chooser")
    t.choose_file(out)
    ok = t.wait_for(lambda: out.exists() and out.stat().st_size > 100, 15)
    t.snap("after-export")
    t.check(bool(ok), "PDF file is written", str(out))
    if ok:
        data = out.read_bytes()
        t.check(data.startswith(b"%PDF"), "output starts with %PDF")
        if shutil.which("pdfinfo"):
            info = subprocess.run(["pdfinfo", str(out)], capture_output=True, text=True).stdout
            m = re.search(r"Pages:\s+(\d+)", info)
            t.check(bool(m) and int(m.group(1)) == 1, "pdfinfo reports 1 page", info.replace("\n", " | ")[:160])
        if shutil.which("pdftoppm"):
            ppm = t.work / "page"
            subprocess.run(["pdftoppm", "-r", "72", "-f", "1", "-l", "1", str(out), str(ppm)], check=False)
            files = sorted(glob(str(ppm) + "*"))
            if files:
                pimg = parse_ppm(Path(files[0]).read_bytes())
                dark = int(((pimg[..., 0] < 80) & (pimg[..., 1] < 80) & (pimg[..., 2] < 80)).sum())
                t.check(dark > 150, "exported PDF page contains the black box outline when rasterised", f"dark px={dark}")


@scenario("image.insert", "pdf")
def insert_image(t: T) -> None:
    png = t.work / "pic.png"
    write_solid_png(png, 120, 80, rgb=(250, 30, 30))
    t.start()
    t.tool("image")
    before = t.frame()
    t.click(*t.pt(300, 200))
    shown = wait_dialog(t, before)
    t.snap("image-dialog")
    t.check(bool(shown), "Image tool + click opens the file chooser")
    t.choose_file(png, save=False)
    time.sleep(0.8)
    img = t.settle()
    t.snap("image-inserted")
    sub = img[110:650, 300:1000].astype(int)
    reddish = int(((sub[..., 0] > 150) & (sub[..., 1] < 110) & (sub[..., 2] < 130)).sum())
    bluish = int(((sub[..., 2] > 180) & (sub[..., 0] < 90)).sum())
    t.check(reddish > 1500 and bluish > 500, "the inserted image (red + blue quadrant) is visible on the canvas",
            f"reddish={reddish} bluish={bluish}")
    t.save()
    d = t.doc()
    t.check(len(d.images) == 1, "image element saved in the .xopp", f"{len(d.images)}")
    if d.images:
        t.check(d.images[0].w > 20 and d.images[0].h > 20, "image has a sensible size", f"{d.images[0].w}x{d.images[0].h}")


@scenario("file.new_document_discard", "file")
def new_document(t: T) -> None:
    t.start()
    t.drag([t.pt(300, 200), t.pt(500, 260)])
    before = t.frame()
    t.combo("ctrl+n")
    shown = wait_dialog(t, before, min_px=8000)
    t.snap("new-dialog")
    t.check(bool(shown), "New with unsaved changes asks to save / discard")
    t.click(661, 416)  # Discard
    t.settle(timeout=4)
    time.sleep(0.8)
    img = t.settle()
    t.snap("new-document")
    t.check(t.alive(), "application stays alive after replacing the document")
    sub = img[130:640, 300:1100].astype(int)
    stroke = int(((sub[..., 2] > 150) & (sub[..., 0] < 100) & (sub[..., 1] < 100)).sum())
    t.check(stroke < 30, "the previous stroke is gone from the new empty document", f"stroke-coloured px={stroke}")


def press_drag_scroll_release(t: T, start: tuple[float, float], end: tuple[float, float], notches: int) -> None:
    """Drag from start to end (page points of the first page), turn the wheel while the button is held, release."""
    x0, y0 = t.pt(*start)
    x1, y1 = t.pt(*end)
    t.move(x0, y0)
    time.sleep(0.05)
    t.down()
    for i in range(1, 11):
        t.move(x0 + (x1 - x0) * i / 10, y0 + (y1 - y0) * i / 10)
        time.sleep(0.01)
    for _ in range(notches):
        t.scroll(dy=1)
        time.sleep(0.05)
    t.settle(timeout=2, quiet=0.2)
    t.up()
    t.park_pointer()
    t.settle(timeout=2, quiet=0.25)


@scenario("layers.select_after_scrolling_on", "pages")
def select_after_scrolling_on(t: T) -> None:
    """The wheel turns while a selection rectangle is drawn, so that another page, with fewer layers, is the current one
    at the release: the selection and its layer stay with the page the rectangle is on."""
    t.start(pages=2)
    t.command("add a layer above")
    t.command("add a layer above")
    t.settle()
    t.drag([t.pt(300, 250), t.pt(400, 250)])      # on the third layer of page 1
    t.select_tool("rect")
    press_drag_scroll_release(t, (250, 200), (450, 300), 8)
    t.snap("selected")
    t.check(t.alive(), "still running after the release")
    t.key("Delete")
    t.settle()
    t.check(t.alive(), "and after Delete")
    t.tool("pen")
    t.drag([(600, 500), (700, 500)])              # on page 2, which has one layer
    t.settle()
    t.check(t.alive(), "drawing on the other page does not crash")
    t.save()
    d = t.doc()
    counts = [[len(layer["strokes"]) for layer in page["layers"]] for page in d.pages]
    t.check(counts == [[0, 0, 0], [1]], "the stroke on page 1 was deleted and page 2 got one", f"{counts}")
