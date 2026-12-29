"""Forms of plugins: xoj.dialog with real keys, and how its rows look."""
from __future__ import annotations

from e2elib import AppSettings, Frame, T, frame_diff, region, scenario
from scenarios_canvas_accent import app_settings
from scenarios_plugins import add_plugin, reported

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
