"""Keyboard-first chrome: header bar, primary menu (Ctrl+Shift+M), Ctrl+K command palette, Ctrl+? shortcut sheet.

Every behaviour is driven through real key presses; D-Bus action introspection only reads state.
"""
import time

from e2elib import *  # noqa: F401,F403
from e2elib import scenario, FRESH_CHROME, LEGACY_CHROME

HEADER = (0, 0, 1280, 52)


def changed(a, b, box, thresh=24):
    x0, y0, x1, y1 = box
    return frame_diff(region(a, x0, y0, x1, y1), region(b, x0, y0, x1, y1), thresh)


def popover_open(t, before, min_px=15000):
    """A popover under the header bar shows as a large change below it."""
    return changed(before, t.frame(), (0, 52, 1280, 720)) > min_px


# --------------------------------------------------------------------------------------------------------------
@scenario("ux.header_bar_replaces_menubar", "ux")
def header_bar(t):
    t.start(settings=FRESH_CHROME)
    img = t.settle()
    t.snap("header")
    log = (t.work / "app.log").read_text(errors="replace")
    t.check("Could not find UI Widget" not in log, "all header bar widgets exist in main.ui")
    head = region(img, *HEADER)
    t.check(int((head.sum(axis=2) < 450).sum()) > 150, "header bar draws its buttons and the document title")
    corners = [img[0, 0], img[0, 1279]]
    t.check(all(int(c.sum()) > 60 for c in corners), "server-side decorations kept: no rounded CSD corners",
            str([tuple(int(v) for v in c) for c in corners]))
    # The classic menubar is off: running "Show Menubar" from the palette pushes the toolbars down.
    before = t.frame()
    run_palette(t, "show menubar")
    shown = changed(before, t.frame(), (0, 52, 1280, 140))
    t.check(shown > 3000, "Show Menubar brings the classic bar back", f"changed px={shown}")
    t.snap("menubar-back")
    run_palette(t, "show menubar")
    back = changed(before, t.frame(), (0, 52, 1280, 140))
    t.check(back * 4 < shown, "and hides it again", f"changed px={back} vs {shown}")


@scenario("ux.menubar_migration", "ux")
def menubar_migration(t):
    """An old config with the menubar on is migrated once to the header bar layout."""
    t.start(settings={**FRESH_CHROME, "menubarVisible": "true",
                      "defaultViewModeAttributes": "showMenubar,showToolbar"})
    img = t.settle()
    ref = T_ref = None
    cfg = (t.xdg / "config" / "xournalpp" / "settings.xml")
    t.combo("ctrl+q")
    t.wait_exit(8)
    text = cfg.read_text(errors="replace")
    t.check('name="headerBarMigrated" value="true"' in text, "migration flag is saved")
    t.check('name="menubarVisible" value="false"' in text, "menubar switched off by the migration")
    t.check("showMenubar" not in text.split('defaultViewModeAttributes')[1][:80], "default view mode drops the menubar")


def run_palette(t, query):
    before = t.settle()
    t.combo("ctrl+k")
    t.wait_for(lambda: popover_open(t, before, 8000), 4, what="command palette")
    t.type(query)
    t.settle(timeout=2, quiet=0.2)
    t.key("Return")
    return t.settle()


@scenario("ux.ctrl_shift_m_opens_primary_menu", "ux")
def main_menu_key(t):
    t.start(settings=FRESH_CHROME)
    before = t.settle()
    t.combo("ctrl+shift+m")
    ok = t.wait_for(lambda: popover_open(t, before, 8000), 4, what="primary menu")
    t.snap("primary-menu")
    t.check(bool(ok), "Ctrl+Shift+M opens the primary menu")
    t.key("Escape")
    t.settle()
    t.key("Escape")
    t.settle()
    t.check(changed(before, t.frame(), (0, 52, 1280, 720)) < 4000, "Esc closes the primary menu")


@scenario("ux.command_palette_runs_command", "ux")
def palette_run(t):
    t.start(pages=2, settings=FRESH_CHROME)
    before = t.settle()
    t.combo("ctrl+k")
    ok = t.wait_for(lambda: popover_open(t, before), 4, what="command palette")
    t.check(bool(ok), "Ctrl+K opens the command palette")
    t.snap("palette-open")
    t.type("pair pages")
    t.settle(timeout=2, quiet=0.2)
    t.snap("palette-filtered")
    t.key("Return")
    paired = t.settle()
    t.snap("paired")
    t.check(changed(before, paired, (0, 140, 1280, 640)) > 20000, "Enter runs the top match (Pair Pages)")
    # Fuzzy subsequence query: "shw tlbr" -> "Show Toolbars" hides the header bar and the tool strip.
    run_palette(t, "shw tlbr")
    t.snap("chrome-hidden")
    t.check(changed(paired, t.frame(), (0, 0, 1280, 52)) > 8000, "subsequence query runs Show Toolbars (chrome hidden)")
    # The palette still works when the chrome is hidden: the header bar comes back to anchor it.
    hidden = t.frame()
    t.combo("ctrl+k")
    ok = t.wait_for(lambda: changed(hidden, t.frame(), (0, 0, 1280, 300)) > 8000, 4, what="palette with chrome hidden")
    t.check(bool(ok), "Ctrl+K works while the toolbars are hidden")
    t.snap("palette-chrome-hidden")
    t.key("Escape")
    t.settle()
    t.combo("ctrl+period")
    t.settle()
    # Empty query now lists the commands just run first (Show Toolbars, Pair Pages).
    before = t.settle()
    t.combo("ctrl+k")
    t.wait_for(lambda: popover_open(t, before), 4, what="command palette")
    t.snap("palette-recent-first")
    t.key("Escape")
    t.settle()


@scenario("ux.command_palette_escape_keeps_canvas_focus", "ux")
def palette_escape(t):
    t.start(pages=3, settings=FRESH_CHROME)
    before = t.settle()
    t.combo("ctrl+k")
    t.wait_for(lambda: popover_open(t, before), 4, what="command palette")
    t.type("zzzzqqq")
    t.settle(timeout=2, quiet=0.2)
    t.snap("palette-empty-state")
    t.key("Escape")
    t.settle()
    t.check(changed(before, t.frame(), (0, 52, 1280, 720)) < 4000, "Esc closes the palette and restores the view")
    # Keyboard focus went back to the canvas: Ctrl+End jumps to the last page.
    t.combo("ctrl+End")
    t.settle()
    t.check(changed(before, t.frame(), (0, 52, 1280, 650)) > 4000, "canvas has keyboard focus after closing")


@scenario("ux.shortcut_sheet", "ux")
def shortcut_sheet(t):
    t.start(settings=FRESH_CHROME)
    before = t.settle()
    t.combo("ctrl+question")
    ok = t.wait_for(lambda: popover_open(t, before, 40000), 4, what="shortcut sheet")
    t.check(bool(ok), "Ctrl+? opens the keyboard shortcut sheet")
    t.snap("sheet")
    full = t.frame()
    t.type("export")
    t.settle(timeout=2, quiet=0.2)
    t.snap("sheet-filtered")
    t.check(changed(full, t.frame(), (0, 52, 1280, 720)) > 10000, "typing filters the sheet")
    t.key("Escape")
    t.settle()
    t.key("Escape")
    t.settle()
    t.check(changed(before, t.frame(), (0, 52, 1280, 720)) < 4000, "Esc closes the sheet")


@scenario("ux.palette_ctrl_np_moves_selection", "ux")
def palette_ctrl_np(t):
    t.start(pages=1, settings=FRESH_CHROME)
    before = t.settle()
    t.combo("ctrl+k")
    t.wait_for(lambda: popover_open(t, before), 4, what="command palette")
    t.settle(timeout=2, quiet=0.2)
    top = t.frame()
    t.snap("np-top")
    # One press is one step (also with a non-Latin layout active: XOPP_INJECT_LAYOUT=us,th XOPP_INJECT_GROUP=1).
    t.combo("ctrl+n")
    t.settle(timeout=2, quiet=0.2)
    t.snap("np-down1")
    t.check(changed(top, t.frame(), (0, 52, 1280, 720)) > 300, "a single Ctrl+N moves the selection")
    t.combo("ctrl+n")
    t.settle(timeout=2, quiet=0.2)
    down = t.frame()
    t.snap("np-down2")
    t.check(changed(top, down, (0, 52, 1280, 720)) > 300, "Ctrl+N moves the palette selection down")
    t.check(changed(top, down, (0, 52, 1280, 720)) < 40000, "Ctrl+N stays in the palette (no new document)")
    t.combo("ctrl+p")
    t.combo("ctrl+p")
    t.settle(timeout=2, quiet=0.2)
    t.snap("np-up2")
    t.check(changed(top, t.frame(), (0, 52, 1280, 720)) < 300, "Ctrl+P moves the selection back up (no print dialog)")
    t.combo("ctrl+j")
    t.settle(timeout=2, quiet=0.2)
    t.check(changed(top, t.frame(), (0, 52, 1280, 720)) > 300, "Ctrl+J moves down")
    t.combo("ctrl+k")
    t.settle(timeout=2, quiet=0.2)
    t.snap("np-ctrlk")
    t.check(changed(top, t.frame(), (0, 52, 1280, 720)) < 300, "Ctrl+K moves up and keeps the palette open")
    t.key("Escape")
    t.settle()


@scenario("ux.typing_hides_pointer", "ux")
def typing_hides_pointer(t):
    """While typing in a text box the mouse pointer stays hidden until the mouse really moves."""
    import numpy as np
    t.start()
    t.tool("text")
    t.click(*t.pt(150, 120))
    t.settle(timeout=2, quiet=0.15)
    t.type("a")
    px, py = t.pt(450, 330)
    t.move(px, py)
    t.settle(timeout=2, quiet=0.2)

    def dark_at_pointer(img):
        box = region(img, int(px) - 14, int(py) - 14, int(px) + 14, int(py) + 14)
        return int((box[..., :3].max(axis=-1) < 160).sum())

    visible = dark_at_pointer(t.frame())
    t.check(visible > 5, "pointer is drawn over the page before typing", f"dark={visible}")
    seen = []
    for ch in "hello world":
        t.type(ch)
        for _ in range(3):
            time.sleep(0.06)
            seen.append(dark_at_pointer(t.fresh_frame() if hasattr(t, "fresh_frame") else t.frame()))
    t.snap("typing")
    shown = sum(1 for d in seen if d > 5)
    t.check(shown == 0, "pointer stays hidden while typing", f"visible in {shown}/{len(seen)} frames: {seen}")
    t.move(px + 40, py + 20)
    t.settle(timeout=1, quiet=0.1)
    t.move(px, py)
    t.settle(timeout=2, quiet=0.2)
    t.snap("moved")
    back = dark_at_pointer(t.frame())
    t.check(back > 5, "moving the mouse brings it back", f"dark={back}")
    t.key("Escape")
    t.settle()


@scenario("ux.sidebar_hidden_at_startup", "ux")
def sidebar_hidden_at_startup(t):
    """A sidebar hidden in the last session stays hidden on the next start."""
    settings = dict(FRESH_CHROME)
    # Start narrow (below the 720sp collapse breakpoint): the compositor then grows the window to the output,
    # which un-collapses the split view -- that must not bring the hidden sidebar back.
    settings.update({"showSidebar": "false", "defaultViewModeAttributes": "showToolbar", "maximized": "false",
                     "mainWndWidth": "600", "mainWndHeight": "400"})
    t.start(settings=settings)
    img = t.settle()
    time.sleep(1.0)
    img = t.settle()
    t.snap("startup")
    white = lambda r: int(((r[..., 0] > 253) & (r[..., 1] > 253) & (r[..., 2] > 253)).sum())
    # The page thumbnail of the sidebar would be a white card at the left edge.
    t.check(white(region(img, 60, 100, 180, 260)) < 500, "page sidebar is not shown at startup",
            f"white={white(region(img, 60, 100, 180, 260))}")


@scenario("ux.text_keys_beat_window_keys", "ux")
def text_keys_beat_window_keys(t):
    """While editing text, Ctrl+. / Ctrl+, are superscript / subscript, not Toolbars / Preferences."""
    t.start()
    t.tool("text")
    t.click(*t.pt(250, 200))
    t.settle(timeout=2, quiet=0.15)
    t.type("x")
    before = t.settle()
    t.snap("editing")
    t.combo("ctrl+period")
    t.type("2")
    t.settle(timeout=2, quiet=0.2)
    t.snap("superscript")
    after = t.frame()
    # The superscript button lights up (x ~920); the left part of both toolbar rows must stay put.
    t.check(changed(before, after, (0, 40, 700, 140)) < 3000, "Ctrl+. while typing does not hide the toolbars")
    t.combo("ctrl+comma")
    t.settle(timeout=2, quiet=0.3)
    t.snap("subscript")
    t.check(changed(after, t.frame(), (0, 0, 1280, 720)) < 30000, "Ctrl+, while typing does not open Preferences")
    t.key("Escape")
    t.settle()
