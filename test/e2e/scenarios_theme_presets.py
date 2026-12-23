"""Theme presets (Preferences > View > Theme preset): one choice sets the canvas look, user presets are kept as files."""
import shutil
import time
from pathlib import Path

from e2elib import Frame, T, count_color, scenario
from scenarios_dialogs_prefs import close_prefs, goto, open_prefs, prop

PRESET_COMBO = (880, 240)
ITEM_DARK = (879, 295)
ITEM_LIGHT = (880, 331)
SAVE_BUTTON = (656, 300)
DELETE_BUTTON = (897, 300)
FOLLOW_SWITCH = (915, 369)
FOLLOW_DARK_COMBO = (880, 486)

DARK_BETWEEN = 0xFF1B1B1E
LIGHT_BETWEEN = 0xFFEBEBED
CANVAS_BG_PROBE = (1150, 400)      # right of the page, inside the canvas
PRESET_LIST = (820, 270, 940, 385)         # where the items of the open Preset list are
FOLLOW_DARK_LIST = (840, 495, 950, 560)    # and those of the list of FOLLOW_DARK_COMBO
NAME_DIALOG_BUTTONS = (600, 430, 790, 470)


# New pages come from the template (not copied from the current page), so the default page color is visible
# ("&#10;" is a newline inside an XML attribute)
TEMPLATE_NEW_PAGES = ("xoj/template&#10;copyLastPageSize=false&#10;copyLastPageSettings=false&#10;"
                      "size=595.275591x841.889764&#10;backgroundType=plain&#10;backgroundColor=#ffffff&#10;")


def themes_dir(t: T) -> Path:
    return t.xdg / "config" / "xournalpp" / "themes"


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


def choose(t: T, item: tuple[int, int]) -> None:
    t.click_changes(PRESET_COMBO, PRESET_LIST)
    t.click_changes(item, PRESET_LIST)


@scenario("dialogs.theme_presets_apply", "dialogs")
def presets_apply(t: T) -> None:
    """Choosing Dark fills in the colors, the palette and the variant; Light brings back the stock look."""
    t.start(settings={"pageTemplate": TEMPLATE_NEW_PAGES})
    install_palettes(t)
    before = open_view(t)
    t.snap("light-prefs")
    choose(t, ITEM_DARK)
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
    choose(t, ITEM_LIGHT)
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
    choose(t, ITEM_DARK)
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
    t.click_changes(PRESET_COMBO, PRESET_LIST)
    t.snap("list-with-user-preset")
    t.key("Escape")
    time.sleep(0.4)
    # Selected preset is the user one after saving: Delete removes it
    choose(t, (879, 367))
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
    t.click_changes((880, 541), FOLLOW_DARK_LIST, 100)  # "Light"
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
