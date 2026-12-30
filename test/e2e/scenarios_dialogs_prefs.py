"""Preferences window (AdwPreferencesWindow, Ctrl+K "Preferences").

Settings are applied when the window is closed (Escape / close button) and only if something was changed. The page
bar at the bottom of the window switches between the pages; Ctrl+F opens the built-in search.
"""
import os
import re
import shutil
import time
from pathlib import Path

from e2elib import (Frame, T, frame_diff, region, scenario)

PAGE_NAMES = ["files", "input", "mouse", "stylus", "touch", "view", "zoom", "drawing", "tools", "audio", "latex",
              "language", "palette"]
# Page bar of the 900px wide window at 1280x720: one 67px tab per page, from x=262
PAGE_BAR_Y = 682


def page_x(name: str) -> int:
    return 262 + int(PAGE_NAMES.index(name) * 67.2)


def settings_file(t: T) -> Path:
    return t.xdg / "config" / "xournalpp" / "settings.xml"


def prop(t: T, name: str) -> str | None:
    """Value of <property name="..." value="..."/> in the saved settings.xml (None if absent)."""
    m = re.search(r'<property name="%s" value="([^"]*)"' % re.escape(name), settings_file(t).read_text(errors="replace"))
    return m.group(1) if m else None


INTERVAL_ROW = (378, 270, 952, 320)     # of the Autosave group, on the page the window opens with


def open_prefs(t: T) -> tuple[Frame, bool, Frame]:
    """Open the window through the command palette (Ctrl+K) and wait until it is up."""
    return t.open_window("preferences")


def close_prefs(t: T, before: Frame) -> Frame:
    t.key("Escape")
    t.wait_for(lambda: frame_diff(before, t.frame()) < 4000, 4, 0.2)
    return t.settle(timeout=3)


def search_preferences(t: T, words: str) -> tuple[Frame, Frame]:
    """In the open window: Ctrl+F and the words. Returns the page from before and the results. On a busy machine the
    screen can stand still for a second before the results come up, so wait for them and not for a quiet screen."""
    page = t.settle(timeout=3).copy()
    t.combo("ctrl+f")
    t.wait_for(lambda: frame_diff(page, t.frame()) > 1500, 10, what="search field")
    t.type(words)
    t.wait_for(lambda: frame_diff(page, t.frame()) > 20000, 10, what="search results")
    return page, t.settle(timeout=3, quiet=0.5).copy()


def open_result(t: T, results: Frame, above: int = 0) -> Frame:
    """Jump to the setting which has this many results above it, and return its page."""
    t.key("Return")     # from the search field into the list
    time.sleep(0.4)
    for _ in range(above):
        t.key("Down")
    t.key("Return")
    t.wait_for(lambda: frame_diff(results, t.frame()) > 20000, 10, what="page of the result")
    return t.settle(timeout=3, quiet=0.8)


def goto(t: T, name: str) -> Frame:
    t.click(page_x(name), PAGE_BAR_Y)
    time.sleep(0.9)
    return t.settle(timeout=2, quiet=0.3)


# -------------------------------------------------------------------------------------------------------------
@scenario("dialogs.prefs_keyboard_edit_applies_on_close", "dialogs")
def prefs_keyboard_edit(t: T) -> None:
    """A switch and a spin value are changed with the keyboard only; Escape closes the window and applies them."""
    t.start()
    before, shown, img = open_prefs(t)
    t.snap("opened")
    t.check(shown, "Preferences opens from the command palette")
    t.check(prop(t, "autosaveEnabled") == "false", "autosave is off to begin with", str(prop(t, "autosaveEnabled")))

    # The first setting of the first page has the keyboard focus: Enter flips the Autosave switch
    t.key("Return")
    # A switch flipped by keyboard is active only when its animation ends, and only then does the interval row below
    # stop being greyed out. A Tab before that skips the row
    row = region(img, *INTERVAL_ROW)
    t.wait_for(lambda: frame_diff(row, region(t.frame(), *INTERVAL_ROW)) > 200, what="the interval row becoming usable")
    after_switch = t.settle(timeout=2)
    t.check(frame_diff(img, after_switch) > 300, "Enter on the focused Autosave row flips the switch")
    # Tab goes to the (now enabled) interval, Up raises it by two minutes
    t.key("Tab")
    t.key("Up")
    t.key("Up")
    t.wait_for(lambda: frame_diff(after_switch, t.frame()) > 100, what="the interval changing")
    img2 = t.settle(timeout=2)
    t.snap("edited")
    t.check(frame_diff(after_switch, img2) > 100, "the interval changes with the Up key")
    t.check(prop(t, "autosaveEnabled") == "false", "nothing is written while the window is open")

    after = close_prefs(t, before)
    t.snap("closed")
    t.check(frame_diff(before, after) < 4000, "Escape closes the window")
    t.check(t.alive(), "application alive after closing")
    t.wait_for(lambda: prop(t, "autosaveTimeout") == "5", what="settings written")
    t.check(prop(t, "autosaveEnabled") == "true", "autosave switch saved", str(prop(t, "autosaveEnabled")))
    t.check(prop(t, "autosaveTimeout") == "5", "autosave interval saved (3 + 2)", str(prop(t, "autosaveTimeout")))


@scenario("dialogs.prefs_escape_without_changes", "dialogs")
def prefs_escape_untouched(t: T) -> None:
    """Closing Preferences without touching anything leaves the settings file alone."""
    t.start()
    mt = settings_file(t).stat().st_mtime_ns
    before, shown, _ = open_prefs(t)
    t.check(shown, "Preferences opens")
    for name in ("view", "zoom", "stylus"):
        goto(t, name)       # looking around is not changing
    close_prefs(t, before)
    t.check(t.alive(), "application alive after closing")
    t.check(settings_file(t).stat().st_mtime_ns == mt, "settings.xml is not rewritten when nothing changed")


@scenario("dialogs.prefs_search_finds_setting", "dialogs")
def prefs_search(t: T) -> None:
    """Ctrl+F searches all pages; picking a result jumps to the setting, which is then toggled with Enter."""
    t.start()
    before, shown, _ = open_prefs(t)
    t.check(shown, "Preferences opens")
    t.check(prop(t, "pressureSensitivity") in (None, "true"), "pressure sensitivity starts enabled",
            str(prop(t, "pressureSensitivity")))
    start_value = prop(t, "pressureGuessing")
    files, results = search_preferences(t, "pressure inf")
    t.snap("search-results")
    t.check(frame_diff(files, results) > 20000, "search shows a result list instead of the Files page")
    page = open_result(t, results)      # the only one
    t.snap("search-jump")
    t.check(frame_diff(results, page) > 20000, "picking the result jumps to the setting's page")
    t.key("Return")
    t.settle(timeout=2)
    t.snap("search-toggled")
    close_prefs(t, before)
    t.check(prop(t, "pressureGuessing") != start_value,
            "pressure inference found by search was toggled and saved", f"{start_value} -> {prop(t, 'pressureGuessing')}")


@scenario("dialogs.prefs_palette_page_lists_palettes", "dialogs")
def prefs_palette(t: T) -> None:
    """The Palette page lists the palettes; a different one is chosen with the keyboard and saved."""
    t.start()
    pal_dir = t.xdg / "config" / "xournalpp" / "palettes"
    pal_dir.mkdir(parents=True, exist_ok=True)
    src = Path(__file__).resolve().parents[2] / "palettes"
    for f in sorted(src.glob("*.gpl")):
        shutil.copy(f, pal_dir / f.name)
    before, shown, _ = open_prefs(t)
    t.check(shown, "Preferences opens")
    goto(t, "palette")
    t.snap("palette-page")
    rows = region(t.frame(), 377, 200, 952, 400)
    t.check(int((rows.sum(axis=2) < 600).sum()) > 400, "palette names and swatches are drawn on the page")
    t.key("Tab")      # into the list
    t.key("Down")
    t.key("Return")
    t.settle(timeout=2)
    t.snap("palette-chosen")
    close_prefs(t, before)
    chosen = prop(t, "colorPalette")
    t.check(chosen is not None and chosen.endswith(".gpl"), "the chosen palette is saved", str(chosen))


# -------------------------------------------------------------------------------------------------------------
@scenario("dialogs.prefs_pages_render", "dialogs")
def prefs_pages(t: T) -> None:
    """Every page opens and draws its settings (screenshots of each page for the gallery)."""
    t.start()
    before, shown, _ = open_prefs(t)
    t.check(shown, "Preferences opens")
    for name in PAGE_NAMES:
        page = goto(t, name)
        t.snap(name)
        body = region(page, 380, 120, 950, 650)
        t.check(int((body.sum(axis=2) < 600).sum()) > 300, f"page '{name}' draws its content")
    close_prefs(t, before)
    t.check(t.alive(), "application alive after visiting all pages")


# Exploratory helper (not part of the regular suite: needs PREFS_EXPLORE=1): scrolls through chosen pages
if os.environ.get("PREFS_EXPLORE"):
    @scenario("dialogs.prefs_explore", "dialogs")
    def prefs_explore(t: T) -> None:
        t.start()
        open_prefs(t)
        only = os.environ.get("PREFS_PAGES", "").split(",")
        for name in PAGE_NAMES:
            if only != [""] and name not in only:
                continue
            goto(t, name)
            t.move(664, 400)
            for n in range(14):
                prev = t.frame()
                t.snap(f"{name}-{n}")
                for _ in range(3):
                    t.scroll(dy=3)
                    time.sleep(0.05)
                time.sleep(0.4)
                if frame_diff(prev, t.settle(timeout=2, quiet=0.3)) < 200:
                    break
        t.check(True, "explored")


def switch_in_preferences(t: T, title: str) -> Frame:
    """Flip the switch found by searching for `title`, close the window, and return what is on screen then."""
    before, shown, _ = open_prefs(t)
    t.check(shown, "Preferences opens")
    open_result(t, search_preferences(t, title)[1])
    t.key("Return")  # flip it
    t.settle(timeout=2)
    close_prefs(t, before)
    time.sleep(1.5)  # the miniatures are rendered in the background
    return t.settle().copy()


def check_shown_without_restart(t: T, title: str, key: str) -> None:
    """A changed look is on screen at once: it is the same as after a restart, which draws everything anew."""
    t.start(strokes=[{"pts": [(100, 100), (600, 300)], "width": 12}], settings={"showSidebar": "true"})
    time.sleep(1.5)
    start = t.settle().copy()
    live = switch_in_preferences(t, title)
    t.snap("live")
    t.check(frame_diff(start, live) > 300, "the change is visible")
    t.check(prop(t, key) is not None, "the change is saved", f"{key}={prop(t, key)}")
    t.kill_app()
    t.launch(t.doc_path, keep_settings=True)
    t.park_pointer()
    time.sleep(1.5)
    fresh = t.settle().copy()
    t.snap("after-restart")
    for name, box in (("sidebar", (0, 56, 190, 690)), ("canvas", (200, 100, 1270, 660))):
        stale = frame_diff(region(live, *box), region(fresh, *box))
        t.check(stale < 300, f"the {name} shows the new value without a restart", f"{stale} px differ")


@scenario("dialogs.prefs_page_shadow_shows_at_once", "dialogs")
def prefs_shadow(t: T) -> None:
    check_shown_without_restart(t, "shadow", "showPageShadow")


@scenario("dialogs.prefs_recolor_canvas_shows_at_once", "dialogs")
def prefs_recolor_canvas(t: T) -> None:
    check_shown_without_restart(t, "recolor the drawing", "recolor.enabled")


@scenario("dialogs.prefs_recolor_sidebar_shows_at_once", "dialogs")
def prefs_recolor_sidebar(t: T) -> None:
    check_shown_without_restart(t, "recolor sidebar", "recolor.sidebar")
