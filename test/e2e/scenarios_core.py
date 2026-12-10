"""Application level scenarios: launch, decorations, files, dialogs, pages, layers, zoom, sidebar, PDF, images."""
import re
import time
from pathlib import Path

from e2elib import *  # noqa: F401,F403
from e2elib import scenario, make_pdf, write_solid_png, HEADER_H

BOX = {"pts": [(250, 150), (350, 150), (350, 230), (250, 230), (250, 150)], "color": "#000000ff", "width": 2.0}


def dialog_visible(t, before, min_px=20000):
    """A modal dialog / popover shows up as a large pixel change."""
    return frame_diff(before, t.frame()) > min_px


def wait_dialog(t, before, timeout=6, min_px=20000):
    return t.wait_for(lambda: dialog_visible(t, before, min_px), timeout, 0.15)


# --------------------------------------------------------------------------------------------------------------
@scenario("app.launch_blank", "app")
def launch_blank(t):
    t.start()
    img = t.frame()
    t.snap("blank")
    t.check(t.alive(), "application stays alive after the window is mapped")
    t.check(t.page_rect is not None, "a white page is visible in the canvas", str(t.page_rect))
    if t.page_rect:
        w = t.page_rect[2] - t.page_rect[0] + 1
        h = t.page_rect[3] - t.page_rect[1] + 1
        t.check(abs(w - 800) <= 2 and abs(h - 480) <= 2, "fixture page 800x480pt renders at 1:1 (zoom 100%)", f"{w}x{h}")
    bar = region(img, 0, 0, 1280, 100 + HEADER_H)
    t.check(int((bar.sum(axis=2) < 600).sum()) > 400, "menubar + toolbars rendered (dark glyph pixels present)", "")
    status = region(img, 0, 655, 1280, 720)
    t.check(int((status.sum(axis=2) < 600).sum()) > 100, "bottom bar (page / layer / zoom) rendered", "")


@scenario("app.no_client_side_decorations", "app")
def no_csd(t):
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
    bg = img[300, 5]  # sample inside the window; compositor bg is black (0,0,0)
    corners = [img[0, 0], img[0, 1279], img[719, 0], img[719, 1279]]
    t.check(all(int(c.sum()) > 60 for c in corners), "window corners are opaque (no rounded CSD corners)",
            str([tuple(int(v) for v in c) for c in corners]))
    first = region(img, 0, 0, 1280, 4)
    t.check(int(first.mean()) > 150, "top rows are menubar content, not a CSD headerbar/shadow", str(int(first.mean())))
    t.check("headerBar" not in log, "no 'Could not find UI Widget headerBar' warning at startup",
            "app.log mentions headerBar" if "headerBar" in log else "")


@scenario("app.window_fills_output", "app")
def window_fills(t):
    t.launch(None)
    t.park_pointer()
    img = t.settle()
    t.snap("fill")
    black_rows = int((img.sum(axis=(1, 2)) == 0).sum())
    t.check(black_rows == 0, "window covers the whole 1280x720 output (no black strips)", f"black rows={black_rows}")


@scenario("app.toolbar_fits_window", "app")
def toolbar_fits(t):
    """libadwaita warns when the toolbar's minimum width exceeds the window (colour palette gets clipped)."""
    t.launch(None)
    t.settle()
    log = (t.work / "app.log").read_text(errors="replace")
    t.check("exceeds AdwBreakpointBin width" not in log, "toolbar minimum width fits the window",
            "Adwaita warns: AdwToolbarView exceeds AdwBreakpointBin width (requested 1452 px, 1280 available)"
            if "exceeds AdwBreakpointBin" in log else "")
    img = t.frame()
    last = region(img, 1262, 70, 1280, 98)
    t.check(int(last.mean()) > 240, "toolbar palette is not clipped at the right window edge", f"mean={int(last.mean())}")


# --------------------------------------------------------------------------------------------------------------
@scenario("file.save_reopen_roundtrip", "file")
def save_reopen(t):
    t.start(strokes=[BOX])
    t.tool("pen")
    t.drag([t.pt(450, 150), t.pt(550, 200), t.pt(650, 150)])
    before_shot = t.snap("before-save")
    t.check(t.save(), "toolbar Save writes the file")
    d1 = t.doc()
    t.park_pointer()
    t.settle()
    pr = t.page_rect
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
def save_as_dialog(t):
    t.launch(None)
    t.park_pointer()
    t.settle()
    t.tool("pen")
    t.drag([(500, 300), (650, 350), (700, 300)])
    before = t.frame()
    t.menu("File", "Save As")
    shown = wait_dialog(t, before)
    t.snap("save-as-dialog")
    t.check(bool(shown), "File > Save As opens the file chooser")
    target = t.work / "saved-as.xopp"
    t.type_path(target)
    t.settle(timeout=2, quiet=0.2)
    t.key("Return")
    ok = t.wait_for(lambda: target.exists() and target.stat().st_size > 50, 10)
    t.check(bool(ok), "typing a path and Enter writes the .xopp", str(target))
    if ok:
        t.doc_path = target
        d = t.doc()
        t.check(len(d.strokes) == 1, "saved file contains the drawn stroke", f"{len(d.strokes)}")
    t.snap("after-save-as")


@scenario("file.open_dialog", "file")
def open_dialog(t):
    f = t.fixture("to-open.xopp", width=800, height=480, strokes=[BOX])
    t.launch(None)
    t.park_pointer()
    t.settle()
    before = t.frame()
    t.tb("open")
    t.check(bool(wait_dialog(t, before)), "toolbar Open button shows a file chooser")
    t.snap("open-dialog")
    t.type_path(f)
    t.settle(timeout=2, quiet=0.2)
    t.key("Return")
    t.settle(timeout=4)
    time.sleep(0.6)
    img = t.settle()
    t.snap("opened")
    # the box outline is black on white: look for dark pixels on the page region
    dark = int(((img[..., 0] < 60) & (img[..., 1] < 60) & (img[..., 2] < 60))[130:650, 300:1000].sum())
    t.check(dark > 150, "opened document is rendered (black stroke pixels on canvas)", f"dark px={dark}")


@scenario("file.quit_discard", "file")
def quit_discard(t):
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
def quit_cancel(t):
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
def quit_save(t):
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


# --------------------------------------------------------------------------------------------------------------
@scenario("dialog.settings_opens", "dialogs")
def settings_dialog(t):
    t.start()
    before = t.frame()
    t.menu("Edit", "Preferences")
    shown = wait_dialog(t, before, min_px=30000)
    t.snap("preferences")
    t.check(bool(shown), "Edit > Preferences opens the settings window")
    img = t.frame()
    t.check(t.alive(), "application alive with settings open")
    t.key("Escape")
    t.settle(timeout=3)
    t.snap("closed")


@scenario("dialog.toolbar_customize_opens", "dialogs")
def toolbar_customize(t):
    t.start()
    before = t.frame()
    t.menu_open("Edit")
    t.click(110, 602 + HEADER_H)  # Toolbars (submenu)
    t.settle(timeout=2, quiet=0.15)
    t.snap("toolbars-submenu")
    t.check(frame_diff(before, t.frame()) > 20000, "Edit > Toolbars opens the toolbar-layout submenu")
    before2 = t.frame()
    t.click(363, 693 + HEADER_H)  # Customize
    shown = wait_dialog(t, before2, timeout=6, min_px=15000)
    t.snap("customize-dialog")
    t.check(bool(shown), "Edit > Toolbars > Customize opens the customize dialog")
    t.check(t.alive(), "application alive with the customize dialog open")
    t.key("Escape")
    t.settle(timeout=3)


@scenario("toolbar.switch_layout", "dialogs")
def toolbar_switch(t):
    t.start()
    before = t.frame()
    t.menu_open("Edit")
    t.click(110, 602 + HEADER_H)
    t.settle(timeout=2, quiet=0.15)
    t.click(370, 424 + HEADER_H)  # "Xournal++" layout
    t.settle(timeout=3)
    after = t.settle()
    t.snap("xournalpp-layout")
    t.check(frame_diff(before[:106], after[:106]) > 3000, "selecting another toolbar layout re-renders the toolbars")
    # switch to the empty toolbar
    t.menu_open("Edit")
    t.click(110, 602 + HEADER_H)
    t.settle(timeout=2, quiet=0.15)
    t.click(370, 616 + HEADER_H)  # "Empty Toolbar"
    t.settle(timeout=3)
    empty = t.settle()
    t.snap("empty-toolbar")
    row = region(empty, 0, 30, 1280, 100)
    t.check(int((row.sum(axis=2) < 300).sum()) < 100, "Empty Toolbar layout removes all toolbar buttons")
    t.check(t.alive(), "application still alive")


@scenario("dialog.about_help_menu", "dialogs")
def help_menu(t):
    t.start()
    before = t.frame()
    t.menu_open("Help")
    t.snap("help-menu")
    t.check(frame_diff(before, t.frame()) > 3000, "Help menu opens")


@scenario("ui.sidebar_page_previews", "ui")
def sidebar(t):
    t.start(pages=3, strokes=[dict(BOX, page=0), dict(BOX, page=1, color="#ff0000ff"), dict(BOX, page=2)])
    before = t.frame()
    t.menu("View", "Sidebar")
    t.settle(timeout=4)
    time.sleep(0.8)
    img = t.settle()
    t.snap("sidebar")
    t.check(frame_diff(before, img) > 20000, "View > Show Sidebar reveals the sidebar")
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


def _side_toolbar_scenario(t, sidebar_right: bool):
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
    # the left toolbar column (x < 42) shows colour swatches all the way down to the bottom edge region
    col = region(img, 0, 80, 40, 700)
    t.check(int((col.sum(axis=2) < 600).sum()) > 400, "side toolbar is on the left edge of the window")
    white = lambda r: int(((r[..., 0] > 253) & (r[..., 1] > 253) & (r[..., 2] > 253)).sum())
    t.check(white(region(img, 0, 110, 44, 650)) < 150, "nothing but the toolbar is left of x=44 (no sidebar swap)")
    near = region(img, 44, 110, 120, 650)  # just right of the left toolbar
    if sidebar_right:
        t.check(white(near) < 200, "canvas, not the sidebar, is next to the left toolbar", f"white={white(near)}")
        tabs = region(img, 1100, 75 + HEADER_H, 1280, 110 + HEADER_H)
        t.check(int((tabs.sum(axis=2) < 500).sum()) > 60, "sidebar tab row is on the right edge")
        bottom = region(img, 1100, 670, 1280, 716)
    else:
        t.check(white(near) > 3000, "sidebar (page thumbnail) is next to the left toolbar", f"white={white(near)}")
        bottom = region(img, 44, 670, 222, 716)
    t.check(int((bottom.sum(axis=2) < 600).sum()) > 30,
            "sidebar bottom action buttons are inside the window (not clipped)")


@scenario("ui.side_toolbar_left_sidebar_left", "ui")
def side_toolbar_sidebar_left(t):
    _side_toolbar_scenario(t, False)


@scenario("ui.side_toolbar_left_sidebar_right", "ui")
def side_toolbar_sidebar_right(t):
    _side_toolbar_scenario(t, True)


# --------------------------------------------------------------------------------------------------------------
@scenario("pages.add_delete_navigate", "pages")
def pages(t):
    t.start()
    t.tb("new_page")
    t.settle()
    t.snap("page-added")
    t.tb("first")
    t.settle()
    t.drag([t.pt(300, 200), t.pt(500, 220)])      # stroke on page 1 (after navigating to first page)
    t.tb("last")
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
    t.tb("del_page")
    t.settle(timeout=3)
    t.snap("after-delete-click")
    # a confirmation is not expected; page count drops to 1
    t.save()
    d = t.doc()
    t.check(len(d.pages) == 1, "Delete Page removes the current page", f"pages={len(d.pages)}")


@scenario("layers.add_draw_save", "pages")
def layers(t):
    t.start()
    t.drag([t.pt(300, 150), t.pt(400, 150)])
    t.menu("Journal", "Layer Above")
    t.settle()
    t.snap("layer-added")
    t.color("red")
    t.drag([t.pt(300, 250), t.pt(400, 250)])
    t.save()
    d = t.doc()
    layers_n = len(d.pages[0]["layers"])
    t.check(layers_n == 2, "Journal > Add layer creates a second layer", f"layers={layers_n}")
    if layers_n == 2:
        l0, l1 = d.pages[0]["layers"]
        t.check(len(l0["strokes"]) == 1 and len(l1["strokes"]) == 1, "each layer holds its own stroke",
                f"{len(l0['strokes'])}/{len(l1['strokes'])}")
    before = t.frame()
    t.tb("layer_dd")
    t.settle(timeout=2)
    t.snap("layer-dropdown")
    t.check(frame_diff(before, t.frame()) > 3000, "layer dropdown opens in the bottom bar")


# --------------------------------------------------------------------------------------------------------------
def page_geom(t):
    r = t.find_page()
    return None if r is None else (r[2] - r[0] + 1, r[3] - r[1] + 1)


@scenario("view.zoom_buttons_and_ctrl_wheel", "view")
def zoom(t):
    t.start()
    base = page_geom(t)
    t.tb("zoom_out")
    t.settle()
    out = page_geom(t)
    t.snap("zoom-out")
    t.check(out and base and out[0] < base[0], "toolbar Zoom Out shrinks the page", f"{base} -> {out}")
    t.tb("zoom100")
    t.settle()
    t.check(page_geom(t) and abs(page_geom(t)[0] - 800) <= 3, "Normal Size (100%) restores 1:1", str(page_geom(t)))
    # ctrl + wheel zoom
    t.move(700, 380)
    t.mod_down("ctrl")
    t.scroll(dy=-3)
    t.mod_up("ctrl")
    t.settle()
    big = page_geom(t)
    t.snap("ctrl-wheel-in")
    t.check(big and big[0] > 800, "Ctrl+wheel up zooms in", f"{big}")
    t.mod_down("ctrl")
    t.scroll(dy=6)
    t.mod_up("ctrl")
    t.settle()
    small = page_geom(t)
    t.check(small and big and small[0] < big[0], "Ctrl+wheel down zooms out", f"{big} -> {small}")
    t.tb("zoom_fit")
    t.settle()
    fit = page_geom(t)
    t.snap("zoom-fit")
    t.check(fit is not None, "Zoom to fit keeps the page visible", str(fit))


@scenario("view.scroll_and_hand_pan", "view")
def scroll_pan(t):
    # tall page: 800 x 1400 pt => needs vertical scrolling at 100%
    t.page_w = 800
    p = t.fixture("tall.xopp", width=800, height=1400, strokes=[dict(BOX)])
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
    t.check(len(t.doc().strokes) == 1, "panning with the hand tool draws nothing", f"{len(t.doc().strokes)}")


# --------------------------------------------------------------------------------------------------------------
@scenario("pdf.open_annotate_save", "pdf")
def pdf_annotate(t):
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
    t.menu("File", "Save As")
    time.sleep(0.8)
    t.type_path(target)
    t.key("Return")
    ok = t.wait_for(lambda: target.exists() and target.stat().st_size > 50, 10)
    t.check(bool(ok), "annotated PDF project saved as .xopp")
    if ok:
        t.doc_path = target
        d = t.doc()
        t.check(len(d.pages) == 2, "document has the 2 PDF pages", f"{len(d.pages)}")
        t.check(len(d.strokes) == 1, "annotation stroke saved", f"{len(d.strokes)}")
        t.check(d.pages[0]["bg"].get("type") == "pdf", "page 1 background is the PDF", str(d.pages[0]["bg"]))


@scenario("pdf.export_pdf", "pdf")
def pdf_export(t):
    t.start(strokes=[BOX])
    out = t.work / "exported.pdf"
    before = t.frame()
    t.menu("File", "Export as PDF")
    shown = wait_dialog(t, before)
    t.snap("export-dialog")
    t.check(bool(shown), "File > Export as PDF opens a file chooser")
    t.type_path(out)
    t.key("Return")
    t.settle(timeout=3)
    ok = t.wait_for(lambda: out.exists() and out.stat().st_size > 100, 15)
    t.snap("after-export")
    t.check(bool(ok), "PDF file is written", str(out))
    if ok:
        data = out.read_bytes()
        t.check(data.startswith(b"%PDF"), "output starts with %PDF")
        import shutil, subprocess
        if shutil.which("pdfinfo"):
            info = subprocess.run(["pdfinfo", str(out)], capture_output=True, text=True).stdout
            m = re.search(r"Pages:\s+(\d+)", info)
            t.check(bool(m) and int(m.group(1)) == 1, "pdfinfo reports 1 page", info.replace("\n", " | ")[:160])
        if shutil.which("pdftoppm"):
            ppm = t.work / "page"
            subprocess.run(["pdftoppm", "-r", "72", "-f", "1", "-l", "1", str(out), str(ppm)], check=False)
            import glob
            files = sorted(glob.glob(str(ppm) + "*"))
            if files:
                pimg = parse_ppm(Path(files[0]).read_bytes())
                dark = int(((pimg[..., 0] < 80) & (pimg[..., 1] < 80) & (pimg[..., 2] < 80)).sum())
                t.check(dark > 150, "exported PDF page contains the black box outline when rasterised", f"dark px={dark}")


@scenario("image.insert", "pdf")
def insert_image(t):
    png = t.work / "pic.png"
    write_solid_png(png, 120, 80, rgb=(250, 30, 30))
    t.start()
    t.tool("image")
    before = t.frame()
    t.click(*t.pt(300, 200))
    shown = wait_dialog(t, before)
    t.snap("image-dialog")
    t.check(bool(shown), "Image tool + click opens the file chooser")
    t.type_path(png)
    t.settle(timeout=2, quiet=0.2)
    t.key("Return")
    t.settle(timeout=4)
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
def new_document(t):
    t.start()
    t.drag([t.pt(300, 200), t.pt(500, 260)])
    before = t.frame()
    t.tb("new")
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
