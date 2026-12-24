"""Theme presets (Preferences > View > Theme preset): one choice sets the canvas look, user presets are kept as files."""
import shutil
import time
from pathlib import Path

from e2elib import Frame, Rect, T, count_color, frame_diff, region, scenario
from scenarios_dialogs_prefs import close_prefs, goto, open_prefs, prop

# The cards, three per line: each has a picture and, below it, the name
CARD_CUSTOM = (477, 280)
CARD_DARK = (665, 280)
CARD_LIGHT = (852, 280)
CARD_USER = (477, 423)             # the first one of the second line
CARD_LINE = 144                    # what a further line moves everything below by
PALETTE_ROW = (560, 260)           # the first palette of the Palette page
SAVE_BUTTON = (656, 403)
DELETE_BUTTON = (897, 403 + CARD_LINE)
FOLLOW_SWITCH = (915, 471)
FOLLOW_DARK_COMBO = (900, 591)

DARK_BETWEEN = 0xFF1B1B1E
LIGHT_BETWEEN = 0xFFEBEBED
CANVAS_BG_PROBE = (1150, 400)      # right of the page, inside the canvas
FOLLOW_DARK_LIST = (930, 360, 1015, 520)   # the names in the list of FOLLOW_DARK_COMBO
NAME_DIALOG_BUTTONS = (600, 430, 790, 470)


# New pages come from the template (not copied from the current page), so the default page color is visible
# ("&#10;" is a newline inside an XML attribute)
TEMPLATE_NEW_PAGES = ("xoj/template&#10;copyLastPageSize=false&#10;copyLastPageSettings=false&#10;"
                      "size=595.275591x841.889764&#10;backgroundType=plain&#10;backgroundColor=#ffffff&#10;")


def themes_dir(t: T) -> Path:
    return t.xdg / "config" / "xournalpp" / "themes"


def rgb(color: int) -> tuple[int, int, int]:
    return color >> 16 & 0xFF, color >> 8 & 0xFF, color & 0xFF


def pixel(img: Frame, x: int, y: int) -> tuple[int, int, int]:
    px = img[y, x]
    return int(px[0]), int(px[1]), int(px[2])


def install_palettes(t: T) -> None:
    """The test tree has no installed share/ directory: put the shipped palettes among the user palettes."""
    pal_dir = t.xdg / "config" / "xournalpp" / "palettes"
    pal_dir.mkdir(parents=True, exist_ok=True)
    for f in sorted((Path(__file__).resolve().parents[2] / "palettes").glob("*.gpl")):
        shutil.copy(f, pal_dir / f.name)


def open_view(t: T) -> Frame:
    before, shown, _ = open_prefs(t)
    t.check(shown, "Preferences opens")
    goto(t, "view")
    return before


def name_of(card: tuple[int, int]) -> Rect:
    """Where the name of a card is, with the check mark of the chosen one"""
    return card[0] - 80, card[1] + 56, card[0] + 80, card[1] + 76


def picture_of(card: tuple[int, int]) -> Rect:
    return card[0] - 84, card[1] - 50, card[0] + 84, card[1] + 50


def shows_between(img: Frame, card: tuple[int, int], color: int) -> bool:
    """Whether the picture has this color between the pages (next to its left edge, where the shadow hardly reaches)"""
    shown = pixel(img, card[0] - 82, card[1] + 38)
    return all(abs(a - b) <= 4 for a, b in zip(shown, rgb(color)))


def choose(t: T, card: tuple[int, int]) -> None:
    t.click_changes(card, name_of(card), 20)


@scenario("dialogs.theme_presets_apply", "dialogs")
def presets_apply(t: T) -> None:
    """Choosing Dark fills in the colors, the palette and the variant; Light brings back the stock look."""
    t.start(settings={"pageTemplate": TEMPLATE_NEW_PAGES})
    install_palettes(t)
    before = open_view(t)
    t.snap("light-prefs")
    choose(t, CARD_DARK)
    t.snap("dark-prefs")
    close_prefs(t, before)
    t.snap("dark-canvas")
    t.check(prop(t, "themePresetName") == "dark", "the chosen preset is remembered", str(prop(t, "themePresetName")))
    t.check(prop(t, "themeVariant") == "forceDark", "Dark forces the dark variant", str(prop(t, "themeVariant")))
    t.check(prop(t, "backgroundColor") == str(DARK_BETWEEN), "the between-page color is applied",
            str(prop(t, "backgroundColor")))
    palette = prop(t, "colorPalette") or ""
    t.check(palette.endswith("xournalpp-dark.gpl"), "the dark palette is selected", palette)
    t.check(prop(t, "selectionBorderColor") == str(0xFF99C1F1), "the page border falls back without a system accent",
            str(prop(t, "selectionBorderColor")))
    between = pixel(t.frame(), *CANVAS_BG_PROBE)
    t.check(between[0] < 50 and between[2] < 50, "the canvas background is dark", str(between))
    t.command("new page after")
    t.snap("dark-new-page")
    page = count_color(t.frame(), (0x33, 0x33, 0x33), tol=6)
    t.check(page > 60000, "a new page uses the preset's page color", str(page))
    before = open_view(t)
    t.snap("dark-prefs-reopened")
    close_prefs(t, before)

    before = open_view(t)
    choose(t, CARD_LIGHT)
    t.snap("light-prefs-chosen")
    close_prefs(t, before)
    t.snap("light-canvas")
    t.command("new page after")
    t.snap("light-new-page")
    t.check(prop(t, "themePresetName") == "light", "Light is remembered", str(prop(t, "themePresetName")))
    t.check(prop(t, "themeVariant") == "forceLight", "Light forces the light variant", str(prop(t, "themeVariant")))
    t.check((prop(t, "colorPalette") or "").endswith("xournal.gpl"), "the default palette is back",
            str(prop(t, "colorPalette")))
    between = pixel(t.frame(), *CANVAS_BG_PROBE)
    t.check(between[0] > 180, "the canvas background is light again", str(between))
    t.check(prop(t, "backgroundColor") == str(LIGHT_BETWEEN), "Light brings back its between-page color",
            str(prop(t, "backgroundColor")))


@scenario("dialogs.theme_presets_user_presets", "dialogs")
def presets_user(t: T) -> None:
    """A user preset is saved under the config dir, selectable after reopening, and deleted again."""
    t.start()
    install_palettes(t)
    before = open_view(t)
    choose(t, CARD_DARK)
    t.click_changes(SAVE_BUTTON, NAME_DIALOG_BUTTONS, 1000)
    t.type("Night shift")
    t.snap("name-dialog")
    t.key("Return")
    t.wait_for(lambda: any(themes_dir(t).glob("*.ini")), 10, what="preset file")
    t.settle(timeout=2)
    t.snap("saved")
    files = sorted(themes_dir(t).glob("*.ini")) if themes_dir(t).exists() else []
    t.check(len(files) == 1, "one preset file is written", str(files))
    if files:
        text = files[0].read_text()
        t.check("name=Night shift" in text and "pageColor=#333333" in text, "the file holds the name and colors", text)
    close_prefs(t, before)

    before = open_view(t)
    t.snap("user-preset")
    img = t.frame()
    t.check(shows_between(img, CARD_USER, DARK_BETWEEN), "the user preset has a card with its colors")
    choose(t, CARD_USER)
    t.click(*DELETE_BUTTON)
    time.sleep(0.6)
    t.settle(timeout=2)
    files = sorted(themes_dir(t).glob("*.ini"))
    t.check(len(files) == 0, "Delete removes the preset file", str(files))
    close_prefs(t, before)


@scenario("dialogs.theme_presets_follow_system", "dialogs")
def presets_follow(t: T) -> None:
    """The opt-in switch and the presets to follow with are saved; the theme variant stays on the system."""
    t.start()
    install_palettes(t)
    before = open_view(t)
    t.click_changes(FOLLOW_SWITCH, (890, 355, 945, 385))
    t.snap("follow-on")
    t.click_changes(FOLLOW_DARK_COMBO, FOLLOW_DARK_LIST, 100)
    t.snap("dark-style-list")
    t.click_changes((950, 495), FOLLOW_DARK_LIST, 100)  # "Light"
    t.snap("dark-style-chosen")
    close_prefs(t, before)
    t.check(prop(t, "themePresetFollowSystem") == "true", "follow-system is saved when switched on",
            str(prop(t, "themePresetFollowSystem")))
    t.check(prop(t, "themePresetForDarkStyle") == "light", "the preset for the dark style is saved",
            str(prop(t, "themePresetForDarkStyle")))
    t.check(prop(t, "themePresetForLightStyle") == "light", "the preset for the light style defaults to Light",
            str(prop(t, "themePresetForLightStyle")))
    t.check(prop(t, "themeVariant") == "useSystem", "following the system keeps the theme variant",
            str(prop(t, "themeVariant")))


@scenario("dialogs.theme_presets_previews", "dialogs")
def presets_previews(t: T) -> None:
    """The cards show the presets in their colors; with the keyboard only: walk, choose, and see an edit at once."""
    t.start()       # the harness gives the current page a red frame: no preset has that
    install_palettes(t)
    before = open_view(t)
    img = t.frame()
    t.snap("cards")
    for card, color in ((CARD_DARK, DARK_BETWEEN), (CARD_LIGHT, LIGHT_BETWEEN), (CARD_CUSTOM, LIGHT_BETWEEN)):
        t.check(shows_between(img, card, color), "a card shows the color between the pages", str(card))
    red = [count_color(region(img, *picture_of(card)), (255, 0, 0), tol=2)
           for card in (CARD_CUSTOM, CARD_DARK, CARD_LIGHT)]
    t.check(red[0] > 600 and max(red[1:]) < 100, "Custom shows the present frame color", str(red))

    # The page has the focus on the chosen card
    t.key("Right")
    img = t.settle(timeout=2)
    t.snap("walked-to-dark")
    t.check(shows_between(img, CARD_CUSTOM, LIGHT_BETWEEN), "walking to a card chooses nothing")
    t.key("Return")
    img = t.settle(timeout=2)
    t.snap("chose-dark")
    t.check(shows_between(img, CARD_CUSTOM, DARK_BETWEEN), "the values below are the preset's now")

    # Tab leaves the cards, whatever card has the focus: to the row below, then to its first button
    t.key("Tab")
    t.key("Tab")
    t.key("Return")
    t.wait_for(lambda: frame_diff(img, t.frame()) > 20000, 10, what="name dialog")
    t.settle(timeout=2)
    t.type("Mine")
    t.key("Return")
    t.wait_for(lambda: any(themes_dir(t).glob("*.ini")), 10, what="preset file")
    # The window may stand still for a moment between the file and the new card
    t.wait_for(lambda: shows_between(t.frame(), CARD_USER, DARK_BETWEEN), 10, what="card of the preset")
    img = t.settle(timeout=2)
    t.snap("saved")
    t.check(shows_between(img, CARD_USER, DARK_BETWEEN), "the saved preset gets a card")

    # Another palette: Custom shows its inks, the preset keeps its own
    inks = [region(img, *picture_of(card)).copy() for card in (CARD_CUSTOM, CARD_USER)]
    goto(t, "palette")
    t.click(*PALETTE_ROW)
    t.settle(timeout=2)
    t.snap("palette")
    goto(t, "view")
    img = t.settle(timeout=2)
    t.snap("other-palette")
    diffs = [frame_diff(old, region(img, *picture_of(card))) for old, card in zip(inks, (CARD_CUSTOM, CARD_USER))]
    t.check(diffs[0] > 100, "Custom shows the inks of the other palette", str(diffs))
    close_prefs(t, before)
    t.check(prop(t, "themePresetName") == "", "the edited look belongs to no preset", str(prop(t, "themePresetName")))
    t.check(prop(t, "backgroundColor") == str(DARK_BETWEEN), "it has the colors of Dark", str(prop(t, "backgroundColor")))
    t.check(not (prop(t, "colorPalette") or "").endswith("xournalpp-dark.gpl"), "and the other palette",
            str(prop(t, "colorPalette")))
