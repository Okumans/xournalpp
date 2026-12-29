"""Forms of plugins: xoj.dialog and the settings with real keys, and how their rows look."""
from __future__ import annotations

from e2elib import AppSettings, Frame, T, count_color, frame_diff, region, scenario, write_solid_png
from scenarios_canvas_accent import app_settings
from scenarios_dialogs_prefs import close_prefs, open_prefs
from scenarios_plugins import DRAWING_TOOL_BUTTONS, add_plugin, reported

ASK = """
local function check(value, values)
  if values.from > value then return "The last page comes before the first one" end
end
local function ask()
  local ok, why = xoj.dialog{ title = "Copy pages", ok = "Copy", description = "The copies come after the last page",
    fields = {
      { kind = "text", id = "name", label = "Name", required = true, description = "What the copies are called" },
      { kind = "number", id = "from", label = "From page", min = 1, max = 99, default = 1 },
      { kind = "number", id = "to", label = "To page", min = 1, max = 99, default = 2, check = check },
      { kind = "switch", id = "links", label = "Copy links too", description = "Links to pages point to the copies" },
      { kind = "choice", id = "unit", label = "Unit", choices = { "cm", "inch" } },
      { kind = "color", id = "color", label = "Color", default = 0xf9f06b },
      { kind = "font", id = "font", label = "Font", default = { name = "Sans", size = 12 } },
      { kind = "file", id = "file", label = "Picture", filter = { "*.png" } },
    },
    run = function(v) report(table.concat({ v.name, v.from, v.to, tostring(v.links), v.unit }, " ")) end,
    cancel = function() report("cancelled") end }
  if not ok then report(why) end
end
xoj.commands.add{ id = "ask", label = "Copy pages", accelerator = "<Control><Shift>F9", run = ask }
"""


def open_dialog(t: T) -> tuple[Frame, Frame]:
    before = t.settle()
    t.combo("ctrl+shift+F9")
    t.check(t.wait_for(lambda: frame_diff(before, t.frame()) > 20000, 10, what="the dialog"), "the dialog comes up")
    return before, t.settle(timeout=4, quiet=0.4)


def is_closed(t: T, before: Frame) -> bool:
    # Not the header bar: its buttons change with the focus
    return t.wait_for(lambda: frame_diff(region(before, 0, 60, 1280, 690), region(t.frame(), 0, 60, 1280, 690)) < 3000, 5,
                      what="the dialog closed")


@scenario("forms.dialog_keys", "plugins")
def dialog_keys(t: T) -> None:
    """A dialog of a plugin, used with the keyboard only."""
    add_plugin(t, "Pages", ASK)
    t.start()
    before, _ = open_dialog(t)
    t.snap("open")
    t.key("Escape")
    t.check(is_closed(t, before), "Escape closes it")
    t.check(reported(t) == ["cancelled"], "and tells the script", str(reported(t)))

    open_dialog(t)
    t.key("Return")
    refused = t.settle(timeout=3, quiet=0.4)
    t.snap("name needed", refused)
    t.check(len(reported(t)) == 1 and not is_closed(t, before), "Enter with an empty needed text does not close it")
    t.type("Copies")
    t.key("Tab")            # the button with the description
    t.key("Tab")
    t.type("7")             # replaces the number, which is selected
    t.key("Return")
    t.settle(timeout=3, quiet=0.4)
    t.snap("range refused")
    t.check(len(reported(t)) == 1, "a refused range does not close it")
    t.type("9")             # the refused field has the keyboard
    t.key("Return")
    t.check(is_closed(t, before), "Enter in a number is OK")
    t.check(reported(t)[1:] == ["Copies 7 9 false cm"], "the script gets what was typed", str(reported(t)))

    open_dialog(t)
    t.type("Again")
    for _ in range(8):      # Tab goes over the parts of the rows: up to the switch
        t.key("Tab")
    t.settle(timeout=3, quiet=0.3)
    t.snap("somewhere below")
    t.combo("ctrl+Return")
    t.check(is_closed(t, before), "Ctrl+Enter is OK everywhere")
    t.check(reported(t)[2:] == ["Again 1 2 false cm"], "with the values which were there", str(reported(t)))
    t.check(t.alive(), "application alive")


def looks(t: T, width: int, settings: AppSettings) -> None:
    add_plugin(t, "Pages", ASK.replace(
        "The last page comes before the first one",
        "Die letzte Seite muss nach der ersten Seite kommen, weil sonst keine einzige Seite des Dokuments kopiert "
        "werden kann. Bitte geben Sie eine Seitenzahl ein, die mindestens so groß ist wie die Zahl darüber."))
    t.start(settings=settings)
    t.set_output_size(width)
    open_dialog(t)
    t.snap("open")
    t.type("Kopien")
    t.key("Tab")
    t.key("Tab")
    t.type("7")
    t.key("Return")
    t.settle(timeout=3, quiet=0.4)
    t.snap("refused")
    t.check(t.alive() and not reported(t), "application alive")


@scenario("forms.dialog_light", "plugins")
def dialog_light(t: T) -> None:
    looks(t, 1280, app_settings(themeVariant="forceLight"))


@scenario("forms.dialog_dark_narrow", "plugins")
def dialog_dark_narrow(t: T) -> None:
    looks(t, 480, app_settings(themeVariant="forceDark"))


SETTINGS = """
xoj.settings.add{ title = "Stamp", description = "Used for new stamps", fields = {
  { kind = "number", id = "width", label = "Stamp width", min = 10, max = 400, default = 48,
    description = "In points. The height follows the picture" },
  { kind = "text", id = "who", label = "Name on the stamp", required = true, default = "me" },
  { kind = "switch", id = "center", label = "Center on the pointer", default = true },
  { kind = "color", id = "color", label = "Stamp color", default = 0xf9f06b },
  { kind = "font", id = "font", label = "Stamp font", default = { name = "Sans", size = 12 } },
  { kind = "choice", id = "size", label = "Stamp paper", choices = { "A4", "A5" } } } }
xoj.events.on("settingsChanged", function(c)
  report("[" .. c.origin .. "] " .. table.concat(c.names, " ") .. " " .. xoj.settings.get("width"))
end)
xoj.commands.add{ id = "more", label = "More", accelerator = "<Control><Shift>F9", run = function()
  local timer
  timer = xoj.timer(200, function()
    local go = io.open("GO")
    if not go then return end
    go:close()
    timer:remove()
    xoj.settings.add{ title = "Late", fields = { { kind = "switch", id = "late", label = "Late one" } } }
    report("late")
  end)
end }
"""


def find_setting(t: T, words: str, above: int = 0) -> None:
    """In the open Preferences: Ctrl+F, the words, and Enter on the result which has this many above it."""
    t.combo("ctrl+f")
    t.settle(timeout=2)
    t.type(words)
    t.settle(timeout=3, quiet=0.5)
    t.snap("found " + words)
    t.key("Return")
    for _ in range(above):
        t.key("Down")
    t.key("Return")
    t.settle(timeout=3, quiet=0.8)


@scenario("forms.settings_page", "plugins")
def settings_page(t: T) -> None:
    """The settings of a plugin: found by the search, changed, a group which comes late, stored at the close."""
    go = t.work / "go"
    add_plugin(t, "Stamps", SETTINGS.replace("GO", str(go)))
    t.start(settings=app_settings(themeVariant="forceLight"))
    t.combo("ctrl+shift+F9")
    before, shown, _ = open_prefs(t)
    t.check(shown, "the preferences open")
    find_setting(t, "Stamp width")
    t.snap("page")
    t.combo("ctrl+a")
    t.type("7")
    go.touch()
    t.wait_for(lambda: "late" in reported(t), 8, what="the late group")
    t.type("5")             # goes on in the same field
    t.settle(timeout=3, quiet=0.5)
    t.snap("with the late group")
    t.check(reported(t) == ["late"], "nothing is stored while the window is open", str(reported(t)))
    close_prefs(t, before)
    t.wait_for(lambda: len(reported(t)) == 2, 5, what="the event")
    t.check(reported(t)[1:] == ["[] width 75"], "it is stored at the close, by the user", str(reported(t)))
    t.check(t.alive(), "application alive")


# In the row of the second plugin of the manager
SETTINGS_BUTTON = (764, 237)


@scenario("forms.settings_refused", "plugins")
def settings_refused(t: T) -> None:
    """A value which is refused when the Preferences close, opened from the plugin manager: the toast is above that."""
    many = ", ".join(f"{{ kind = 'switch', id = 's{n}', label = 'Number {n}' }}" for n in range(14))
    add_plugin(t, "Abacus", f"xoj.settings.add{{ fields = {{ {many} }} }}")
    add_plugin(t, "Agenda", SETTINGS.replace("required = true, ", """check = function(v)
      if v ~= "me" then return "Diesen Namen gibt es nicht mehr. Bitte wählen Sie einen anderen Namen aus, "
        .. "oder legen Sie zuerst einen neuen Stempel mit diesem Namen an." end end, """))
    t.start(settings=app_settings(themeVariant="forceDark"))
    t.open_window("plugin manager")
    t.snap("manager")
    before = t.frame()
    t.click(*SETTINGS_BUTTON)
    t.wait_for(lambda: frame_diff(before, t.frame()) > 20000, 8, what="the settings")
    t.settle(timeout=3, quiet=0.8)
    t.snap("settings")
    t.key("Tab")            # from the width to the name
    t.combo("ctrl+a")
    t.type("you")
    t.key("Tab")
    t.settle(timeout=3, quiet=0.5)
    t.snap("marked")
    t.key("Escape")
    t.settle(timeout=3, quiet=0.5)
    t.snap("told")
    t.check(reported(t) == [], "nothing is stored", str(reported(t)))
    # The toast is above the plugin manager, near its bottom
    white = count_color(region(t.frame(), 400, 520, 930, 680), (255, 255, 255), tol=30)
    t.check(white > 1500, "a long sentence is told", str(white))
    t.check(t.alive(), "application alive")


def page_look(t: T, width: int, settings: AppSettings, env: dict[str, str] | None = None) -> None:
    add_plugin(t, "Stamps", SETTINGS)
    t.launch(t.fixture(), settings=settings, extra_env=env)
    t.set_output_size(width)
    open_prefs(t)
    find_setting(t, "Stamp width")
    t.snap("page")
    t.check(t.alive(), "application alive")


@scenario("forms.settings_dark_narrow", "plugins")
def settings_dark_narrow(t: T) -> None:
    page_look(t, 480, app_settings(themeVariant="forceDark"))


@scenario("forms.settings_high_contrast", "plugins")
def settings_high_contrast(t: T) -> None:
    page_look(t, 1280, app_settings(themeVariant="forceLight"), {"ADW_DEBUG_HIGH_CONTRAST": "1"})


@scenario("forms.settings_arabic", "plugins")
def settings_arabic(t: T) -> None:
    """From right to left. The texts of the plugin stay as they are."""
    page_look(t, 1280, app_settings(themeVariant="forceLight"), {"LC_ALL": "ar_EG.UTF-8", "LANGUAGE": "ar"})


@scenario("forms.stamp_settings", "plugins")
def stamp_settings(t: T) -> None:
    """The settings of the shipped plugin DrawingTools: the width is that of the next stamp."""
    t.start(plugins=["DrawingTools"])

    def place(x: float, y: float) -> None:
        t.click(*DRAWING_TOOL_BUTTONS["stamp"])
        t.settle(timeout=3, quiet=0.3)
        t.click(*t.pt(x, y))
        t.settle(timeout=3, quiet=0.4)

    place(100, 100)
    before, _, _ = open_prefs(t)
    find_setting(t, "Width", above=2)
    t.snap("page")
    t.combo("ctrl+a")
    t.type("96")
    close_prefs(t, before)
    place(300, 200)
    t.snap("two stamps")
    t.save()
    images = t.doc().images
    t.check([round(i.w) for i in images] == [48, 96], "the second stamp is wider", str([i.w for i in images]))
    middle = [round((i.left + i.right) / 2) for i in images]
    t.check(abs(middle[0] - 100) <= 1 and abs(middle[1] - 300) <= 1, "both are centered on the pointer", str(middle))
    t.check(t.alive(), "application alive")


@scenario("forms.stamp_picture", "plugins")
def stamp_picture(t: T) -> None:
    """The user picks a picture for the stamp of DrawingTools, which has no permission. It is there after a restart."""
    mine = t.work / "mine.png"
    write_solid_png(mine, 40, 20)
    t.start(plugins=["DrawingTools"])

    def place(x: float, y: float) -> None:
        t.click(*DRAWING_TOOL_BUTTONS["stamp"])
        t.settle(timeout=3, quiet=0.3)
        t.click(*t.pt(x, y))
        t.settle(timeout=3, quiet=0.4)
        t.save()

    before, _, _ = open_prefs(t)
    find_setting(t, "Picture")
    t.key("Return")
    t.choose_file(mine, save=False)
    t.snap("chosen")
    close_prefs(t, before)
    place(200, 150)
    t.snap("placed")
    t.combo("ctrl+q")
    t.check(t.wait_exit(), "the app closes")
    t.launch(t.doc_path, plugins=["DrawingTools"], keep_settings=True)
    t.settle()
    place(400, 150)
    t.snap("after a restart")
    sizes = [(round(i.w), round(i.h)) for i in t.doc().images]
    t.check(sizes == [(48, 24)] * 2, "both stamps are the picture of the user", str(sizes))
    t.check(t.alive(), "application alive")
