"""Canvas interaction colors follow the system accent (CanvasColors.h roles) and fall back to the preset's colors.

Each scenario boots the application on a private bus; with an accent a stand-in portal (accent_portal.py) reports a
purple system accent, without it the fixed colors of the theme preset apply (the look before roles followed the accent).
"""
import contextlib
import subprocess
import time
from collections.abc import Generator
from pathlib import Path
from typing import cast

from e2elib import AppSettings, T, count_color, make_pdf, scenario

PURPLE = (0x91, 0x41, 0xAC)          # libadwaita's "purple" accent
DARK_PAGE = (0x2E, 0x34, 0x40)
DARK_BETWEEN = 0xFF1B1B1E
DARK_FIXED_SELECTION = (0x72, 0x9F, 0xCF)
LIGHT_FIXED_SELECTION = (0x72, 0x9F, 0xCF)
DESTRUCTIVE_DARK = (0xE0, 0x1B, 0x24)
BOX = [(260, 160), (460, 160), (460, 300), (260, 300), (260, 160)]
PDF_TEXTS = ["alpha beta alpha", "second page", "THE LAST PAGE OF IT ALL"]
LINK_RECT = (72, 500, 272, 620)
LINK_SPOT = (172, 232)               # centre of the link rectangle (page coordinates, top-left origin)


def shade(rgb: tuple[int, int, int], percent: int) -> tuple[int, int, int]:
    """Util::shade: toward black for negative percents, toward white for positive ones."""
    def one(c: int) -> int:
        return round(c * (100 + percent) / 100) if percent < 0 else round(c + (255 - c) * percent / 100)
    return one(rgb[0]), one(rgb[1]), one(rgb[2])


def blend(rgb: tuple[int, int, int], alpha: float, bg: tuple[int, int, int]) -> tuple[int, int, int]:
    """The color of `rgb` drawn with `alpha` over an opaque background (the translucent fills of the roles)."""
    return (round(rgb[0] * alpha + bg[0] * (1 - alpha)), round(rgb[1] * alpha + bg[1] * (1 - alpha)),
            round(rgb[2] * alpha + bg[2] * (1 - alpha)))


WHITE = (255, 255, 255)


def app_settings(**props: str) -> AppSettings:
    return cast(AppSettings, props)


def accent_file(t: T, rgb: tuple[int, int, int]) -> Path:
    f = t.work / "accent.txt"
    f.write_text(" ".join(str(c / 255) for c in rgb))
    return f


@contextlib.contextmanager
def system_accent(t: T, rgb: tuple[int, int, int] | None) -> Generator[Path]:
    """Run the stand-in portal reporting `rgb` as the system accent (None: no portal, so no accent support)."""
    state = accent_file(t, rgb or PURPLE)
    if rgb is None:
        yield state
        return
    log = t.work / "portal.log"
    portal = subprocess.Popen(["python3", "-I", str(Path(__file__).with_name("accent_portal.py")), str(log), str(state)],
                              env=t.sess.base_env, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, text=True)
    try:
        t.check(bool(t.wait_for(lambda: log.exists() and "ready" in log.read_text(), 8)), "the accent portal is up")
        yield state
    finally:
        portal.terminate()
        portal.wait(timeout=5)


def locate_dark_page(t: T, width: float) -> None:
    img = t.frame()
    mask = (abs(img[..., 0].astype(int) - DARK_PAGE[0]) < 3) & (abs(img[..., 1].astype(int) - DARK_PAGE[1]) < 3) \
        & (abs(img[..., 2].astype(int) - DARK_PAGE[2]) < 3)
    cols, rows = mask.sum(axis=0), mask.sum(axis=1)
    xs, ys = (cols >= 0.5 * cols.max()).nonzero()[0], (rows >= 0.5 * rows.max()).nonzero()[0]
    t.page_w = width
    t.page_rect = (int(xs.min()), int(ys.min()), int(xs.max()), int(ys.max()))


def start_dark(t: T) -> None:
    """A dark page with light strokes and the Dark theme preset."""
    strokes = [{"pts": BOX, "color": "#eceff4ff", "width": 2.0},
               {"pts": [(520, 400), (640, 400), (640, 480)], "color": "#bf616aff", "width": 2.0}]
    doc = t.fixture(width=800, height=560, bg="solid:#2e3440ff:plain", strokes=strokes)  # type: ignore[arg-type]
    t.launch(doc, settings=app_settings(themePresetName="dark", themeVariant="forceDark",
                                        backgroundColor=str(DARK_BETWEEN),
                                        selectionActionColor=str(0xFFE01B24)))
    t.park_pointer()
    t.settle()
    locate_dark_page(t, 800)


def start_light_pdf(t: T) -> None:
    pdf = t.work / "links.pdf"
    make_pdf(pdf, pages=3, texts=PDF_TEXTS, links=[(0, LINK_RECT, 2)])
    t.start(width=612, height=792, pages=3, pdf=pdf,
            settings=app_settings(themePresetName="light", themeVariant="forceLight"))
    time.sleep(0.8)
    t.settle(timeout=8)
    t.find_page()


def expected_dark(accent: bool, base: tuple[int, int, int]) -> tuple[int, int, int]:
    return shade(PURPLE, -20) if accent else base


def selection_checks(t: T, accent: bool) -> None:
    """The selection box, its handles and the rubber band use the selection role; the handles the action role."""
    sel = expected_dark(accent, DARK_FIXED_SELECTION)
    fill = blend(sel, 0.3, DARK_PAGE)  # the roles draw their filling translucent
    t.select_tool("rect")
    # rubber band while dragging (button still down)
    x0, y0 = t.pt(220, 120)
    x1, y1 = t.pt(520, 340)
    t.move(x0, y0)
    time.sleep(0.05)
    t.down()
    for i in range(1, 25):
        t.move(x0 + (x1 - x0) * i / 24, y0 + (y1 - y0) * i / 24)
        time.sleep(0.01)
    time.sleep(0.15)
    band = t.settle(timeout=2, quiet=0.2)
    t.snap("rubber-band", band)
    t.check(count_color(band, fill, tol=6) > 5000, "the rubber band is drawn in the selection color",
            f"{count_color(band, fill, tol=6)} px of {fill}")
    t.up()
    t.settle(timeout=2, quiet=0.2)
    t.park_pointer()
    box = t.settle(timeout=2, quiet=0.3)
    t.snap("selection-box", box)
    t.check(count_color(box, fill, tol=6) > 5000, "the selection box follows the selection color",
            f"{count_color(box, fill, tol=6)} px of {fill}")
    t.check(count_color(box, DESTRUCTIVE_DARK, tol=10) > 30, "the rotation handle uses the destructive color",
            f"{count_color(box, DESTRUCTIVE_DARK, tol=10)} px")
    if accent:
        old = blend(DARK_FIXED_SELECTION, 0.3, DARK_PAGE)
        t.check(count_color(box, old, tol=6) < 500, "the fixed fallback is not drawn when the accent applies")


def link_and_search_checks(t: T, accent: bool) -> None:
    sel = PURPLE if accent else LIGHT_FIXED_SELECTION
    link = blend(sel, 0.14, WHITE)
    hit = blend(sel, 0.3, WHITE)
    t.key("g")
    t.park_pointer()
    t.settle(timeout=2, quiet=0.3)
    x, y = t.pt(*LINK_SPOT)
    t.move(x, y)
    time.sleep(0.3)
    hover = t.settle(timeout=2, quiet=0.3)
    t.snap("pdf-link-hover", hover)
    t.check(count_color(hover, link, tol=4) > 500, "the hovered PDF link is tinted in the link color",
            f"{count_color(hover, link, tol=4)} px of {link}")
    t.park_pointer()
    t.key("slash")
    t.settle(timeout=3)
    t.type("alpha")
    t.key("Return")
    time.sleep(0.4)
    t.click(618, 667)  # the "next result" button of the search bar focuses a hit
    time.sleep(0.4)
    t.park_pointer()
    found = t.settle(timeout=3, quiet=0.3)
    t.snap("search-hit", found)
    t.check(count_color(found, hit, tol=6) > 200, "a search hit is tinted with the search hit color",
            f"{count_color(found, hit, tol=6)} px of {hit}")
    active = blend((0x7C, 0xFC, 0x00), 0.3, WHITE)
    t.check(count_color(found, active, tol=6) > 200, "the focused hit keeps its own color",
            f"{count_color(found, active, tol=6)} px of {active}")


@scenario("canvas.roles_fallback_without_accent", "canvas")
def roles_fallback(t: T) -> None:
    """No system accent (no portal): the preset's fixed colors, exactly the look before the roles existed."""
    with system_accent(t, None):
        start_dark(t)
        selection_checks(t, accent=False)
    t.quit_discard()
    with system_accent(t, None):
        start_light_pdf(t)
        link_and_search_checks(t, accent=False)


@scenario("canvas.roles_follow_accent", "canvas")
def roles_follow_accent(t: T) -> None:
    """With a system accent: Dark uses it 20% darker, Light uses it as is, for every role that follows the accent."""
    with system_accent(t, PURPLE):
        start_dark(t)
        selection_checks(t, accent=True)
    t.quit_discard()
    with system_accent(t, PURPLE):
        start_light_pdf(t)
        link_and_search_checks(t, accent=True)


@scenario("canvas.roles_follow_accent_change", "canvas")
def roles_accent_change(t: T) -> None:
    """Picking another accent while a selection is shown re-colors it without a restart."""
    teal = (0x21, 0x90, 0xA4)
    with system_accent(t, PURPLE) as state:
        start_dark(t)
        t.select_tool("rect")
        t.drag([t.pt(220, 120), t.pt(520, 340)], step=6)
        t.park_pointer()
        before = t.settle(timeout=2, quiet=0.3)
        t.check(count_color(before, shade(PURPLE, -20), tol=14) > 300, "the selection starts in the purple accent")
        state.write_text(" ".join(str(c / 255) for c in teal))
        time.sleep(1.5)
        after = t.settle(timeout=3, quiet=0.3)
        t.snap("accent-changed", after)
        t.check(count_color(after, shade(teal, -20), tol=14) > 300, "the open selection follows the new accent",
                f"{count_color(after, shade(teal, -20), tol=14)} px")
        t.check(count_color(after, shade(PURPLE, -20), tol=14) < 60, "the old accent is gone")
