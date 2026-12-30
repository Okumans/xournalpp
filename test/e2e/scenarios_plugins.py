"""Commands of plugins with real keys: which of two commands with the same accelerator runs."""
from __future__ import annotations

import gzip
import time
from collections.abc import Callable
from pathlib import Path

from e2elib import AppSettings, Point, T, StrokeSpec, frame_diff, region, scenario
from scenarios_canvas_accent import app_settings
from scenarios_pdfops import BACKGROUND_ROW, LAYERS_TAB, layer_doc, row
from scenarios_shape_style import pick_swatch, relocate, row_visible, separators
from scenarios_shape_style import press as press_in_row

REPORT = """
local file = [==[{report}]==]
function report(text)
  local f = assert(io.open(file, 'a'))
  f:write(tostring(text), '\\n')
  f:close()
end
"""


def add_plugin(t: T, name: str, script: str, enabled: bool = True, ini: str = "") -> None:
    """Installs a plugin into the user's folder. Before t.start(). `report(text)` adds a line to reported()."""
    folder = t.xdg / "config" / "xournalpp" / "plugins" / name
    folder.mkdir(parents=True)
    default = "true" if enabled else "false"
    (folder / "plugin.ini").write_text(f"[default]\nenabled={default}\n\n[plugin]\nmainfile=main.lua\n{ini}")
    (folder / "main.lua").write_text(REPORT.format(report=report_file(t)) + script)


def report_file(t: T) -> Path:
    return t.work / "report.txt"


def reported(t: T) -> list[str]:
    f = report_file(t)
    return f.read_text().splitlines() if f.exists() else []


def press(t: T, combo: str) -> list[str]:
    """Presses the keys and returns what the plugins reported meanwhile."""
    seen = len(reported(t))
    t.combo(combo)
    t.settle(timeout=3)
    return reported(t)[seen:]


@scenario("plugins.same_accelerator", "plugins")
def same_accelerator(t: T) -> None:
    """Two plugins and the built-in actions share accelerators: the same one runs as ever."""
    add_plugin(t, "b", """
function initUi()
  app.registerUi{ menu = 'b1', callback = 'run', mode = 1, accelerator = '<Control><Shift>F9' }
end
function run(mode) report('b' .. mode) end
""")
    add_plugin(t, "a", """
function initUi()
  app.registerUi{ menu = 'a1', callback = 'run', mode = 1, accelerator = '<Control><Shift>F9' }
  app.registerUi{ menu = 'a2', callback = 'run', mode = 2, accelerator = '<Control><Shift>F9' }
  app.registerUi{ menu = 'a3', callback = 'run', mode = 3, accelerator = '<Control>minus' }
  app.registerUi{ menu = 'a4', callback = 'run', mode = 4, accelerator = '<Control>backslash' }
  app.registerUi{ menu = 'a5', callback = 'run', mode = 5, accelerator = '<Control><Shift>F8' }
end
function run(mode) report('a' .. mode) end
""")
    t.start()
    t.settle()
    t.check(press(t, "ctrl+shift+F8") == ["a5"], "an accelerator of its own")
    pressed = [press(t, "ctrl+shift+F9") for _ in range(3)]
    t.check(pressed == [["a1"]] * 3, "of three plugin commands the first one runs", str(pressed))
    pressed = [press(t, "ctrl+minus") for _ in range(2)]
    t.check(pressed == [[]] * 2, "an action with its accelerators in the code comes before", str(pressed))
    pressed = [press(t, "ctrl+backslash") for _ in range(2)]
    t.check(pressed == [["a4"]] * 2, "an action with its accelerator in the menu file comes after", str(pressed))
    t.check(t.alive(), "application alive")


FOCUS_MODE = """
local before
function initUi()
  xoj.commands.add{ id = 'toggle', label = 'Focus mode', checked = false, toolbar = true, icon = 'focus-symbolic.svg',
                    description = 'Hide the sidebar and the toolbars', accelerator = '<Control><Shift>F9',
                    canvasKey = '<Shift>f', run = focus }
end
function focus(on)
  if on then before = { app.getActionState('show-sidebar'), app.getActionState('show-toolbar') } end
  app.changeActionState('show-sidebar', not on and before[1])
  app.changeActionState('show-toolbar', not on and before[2])
  report(on)
end
"""

FOCUS_ICON = """<svg xmlns="http://www.w3.org/2000/svg" width="16" height="16"><path
d="M1 1h5v2H3v3H1zM10 1h5v5h-2V3h-3zM1 10h2v3h3v2H1zM13 10h2v5h-5v-2h3zM6 6h4v4H6z"/></svg>"""


def commands_look(t: T, preset: str, variant: str) -> None:
    """A plugin with a switch and one with two old buttons, in the toolbar, the palette, the shortcut sheet and the
    manager."""
    add_plugin(t, "Focus", FOCUS_MODE)
    (t.xdg / "config" / "xournalpp" / "plugins" / "Focus" / "focus-symbolic.svg").write_text(FOCUS_ICON)
    add_plugin(t, "Samples", """
function initUi()
  app.registerUi{ menu = 'Count the words of a sample', callback = 'run', mode = 1, toolbarId = 'count', shortcut = 'j',
                  iconName = 'accessories-calculator-symbolic' }
  app.registerUi{ menu = 'Send a sample', callback = 'run', mode = 2, toolbarId = 'send',
                  accelerator = '<Control><Shift>F9' }
end
function run(mode) report(mode) end
""")
    t.start(settings=app_settings(themePresetName=preset, themeVariant=variant))
    shown = t.settle()
    t.snap("toolbar")

    t.check(press(t, "ctrl+shift+F9") == ["true"], "the switch goes on")
    hidden = t.settle()
    t.snap("focus mode")
    t.check(frame_diff(shown, hidden) > 5000, "sidebar and toolbars are hidden")

    t.combo("ctrl+k")
    t.settle(timeout=3, quiet=0.4)
    t.type("focus")
    t.settle(timeout=3, quiet=0.4)
    t.snap("palette")
    t.key("Return")
    back = t.settle(timeout=3, quiet=0.4)
    t.check(reported(t)[-1:] == ["false"], "the palette switches it off", str(reported(t)))
    t.check(frame_diff(shown, back) < 3000, "sidebar and toolbars are back", str(frame_diff(shown, back)))

    t.combo("ctrl+k")
    t.settle(timeout=3, quiet=0.4)
    t.type("keyboard shortcuts")
    t.settle(timeout=3, quiet=0.4)
    t.key("Return")
    t.settle(timeout=3, quiet=0.5)
    t.type("sample")
    t.settle(timeout=3, quiet=0.5)
    t.snap("shortcut sheet")
    t.key("Escape")
    t.settle(timeout=3, quiet=0.4)

    t.combo("ctrl+k")
    t.settle(timeout=3, quiet=0.4)
    t.type("plugin manager")
    t.settle(timeout=3, quiet=0.4)
    before = t.frame()
    t.key("Return")
    t.wait_for(lambda: frame_diff(before, t.frame()) > 30000, 6, 0.15)
    t.settle(timeout=3, quiet=0.5)
    t.snap("manager")
    for _ in range(9):  # from the first switch to the row of the plugin "Focus", over the switches between
        t.key("Tab")
    t.key("Return")
    t.settle(timeout=3, quiet=0.5)
    t.snap("manager with details")
    t.key("Escape")
    t.settle(timeout=3)
    t.check(t.alive(), "application alive")


@scenario("plugins.commands_light", "plugins")
def commands_light(t: T) -> None:
    """Commands of plugins in the light theme: toolbar, palette, shortcut sheet, manager."""
    commands_look(t, "light", "forceLight")


@scenario("plugins.commands_dark", "plugins")
def commands_dark(t: T) -> None:
    """Commands of plugins in the dark theme: toolbar, palette, shortcut sheet, manager."""
    commands_look(t, "dark", "forceDark")


@scenario("plugins.ten_buttons_in_a_small_window", "plugins")
def ten_buttons(t: T) -> None:
    """The tool strip scrolls when there is too little room for the buttons."""
    add_plugin(t, "ten", """
function initUi()
  for i = 1, 10 do app.registerUi{ menu = 'Sample ' .. i, callback = 'run', toolbarId = 'sample' .. i } end
end
""")
    t.start()
    t.snap("wide")
    t.set_output_size(700)
    t.move(350, 20)
    narrow = t.settle(timeout=3, quiet=0.5)
    t.snap("narrow")
    for _ in range(10):
        t.scroll(dx=3)
    strip = (100, 0, 560, 50)
    # Not settle(): on a busy computer the window can be quiet for a while before it scrolls
    scrolls = t.wait_for(lambda: frame_diff(region(narrow, *strip), region(t.frame(), *strip)) > 1500, 6, 0.15)
    t.snap("scrolled")
    t.check(scrolls, "the tool strip scrolls sideways")
    t.check(t.alive(), "application alive")


def manager_look(t: T, preset: str, variant: str) -> None:
    """The plugin manager switches plugins on and off while the program runs, and says when one fails."""
    add_plugin(t, "Agenda", """
function initUi() app.registerUi{ menu = 'Add an entry', callback = 'run', toolbarId = 'entry',
                                  iconName = 'x-office-calendar-symbolic' } end
function run() report('agenda') end
function onUnload() report('agenda unloaded') end
""")
    add_plugin(t, "Atlas", "function initUi() report('atlas') end", enabled=False)
    add_plugin(t, "Aurora", "error('the sample file is missing')", enabled=False)
    add_plugin(t, "Axis", "package.loaded.lgi = {}")  # as a plugin with windows of its own
    t.start(settings=app_settings(themePresetName=preset, themeVariant=variant))
    t.settle()
    t.open_window("plugin manager")
    t.snap("one plugin on")
    t.check("atlas" not in reported(t), "a plugin which is off did not run")

    # The switches of the rows, which are in the order of the names
    agenda, atlas, aurora, axis = ((851, y) for y in (182, 237, 292, 347))
    t.click(*agenda)
    t.wait_for(lambda: "agenda unloaded" in reported(t), 6, 0.15)
    t.check("agenda unloaded" in reported(t), "switching off runs onUnload at once", str(reported(t)))
    before = t.frame()
    t.click(*atlas)
    t.wait_for(lambda: frame_diff(before, t.frame()) > 5000, 6, 0.15)
    t.settle(timeout=3, quiet=0.3)
    # Confirm the permission question dialog ("Cancel" is default; Tab moves to "Switch on")
    t.key("Tab")
    t.key("Return")
    t.wait_for(lambda: "atlas" in reported(t), 6, 0.15)
    t.check("atlas" in reported(t), "switching on runs the script at once", str(reported(t)))
    t.click(*axis)
    t.settle(timeout=3, quiet=0.5)
    before = t.frame()
    t.click(*aurora)
    t.wait_for(lambda: frame_diff(before, t.frame()) > 5000, 6, 0.15)
    t.settle(timeout=3, quiet=0.3)
    before = t.frame()
    t.key("Tab")
    t.key("Return")
    t.wait_for(lambda: frame_diff(before, t.frame()) > 5000, 6, 0.15)
    t.settle(timeout=3, quiet=0.5)
    t.snap("the error")
    t.key("Escape")
    t.settle(timeout=3, quiet=0.5)
    t.snap("off, on, failed, restart")
    t.key("Escape")
    t.settle(timeout=3)
    t.check(t.alive(), "application alive")


@scenario("plugins.manager_light", "plugins")
def manager_light(t: T) -> None:
    """The plugin manager in the light theme."""
    manager_look(t, "light", "forceLight")


@scenario("plugins.manager_dark", "plugins")
def manager_dark(t: T) -> None:
    """The plugin manager in the dark theme."""
    manager_look(t, "dark", "forceDark")


COLOR_BY_TAG = """
function initUi()
  app.registerUi{ menu = 'Tag', callback = 'tag', accelerator = '<Control><Shift>F8' }
  app.registerUi{ menu = 'Color by tag', callback = 'color', accelerator = '<Control><Shift>F9' }
end
function tag()
  xoj.document.edit('Tag', function()
    for _, e in ipairs(xoj.document.selection()) do e.data = { tag = 'exam' } end
  end)
  report(#xoj.document.elements{ hasData = true })
end
function color()
  local n = 0
  xoj.document.edit('Color by tag', function()
    for _, e in ipairs(xoj.document.elements{ hasData = true }) do
      if e.data.tag == 'exam' then e.color = 0xff0000; n = n + 1 end
    end
  end)
  report(n)
end
"""


@scenario("plugins.color_by_tag", "plugins")
def color_by_tag(t: T) -> None:
    """Tags strokes, saves, starts the program again, finds the tagged strokes and colors them in one step."""
    def line(y: float) -> StrokeSpec:
        return {"pts": [(100, y), (300, y)], "color": "#0000ffff", "width": 3}

    def colors() -> list[str]:
        return [s.color for s in t.doc().strokes]

    add_plugin(t, "Tags", COLOR_BY_TAG)
    t.start(strokes=[line(100), line(200)])
    t.combo("ctrl+a")
    t.settle()
    t.check(press(t, "ctrl+shift+F8") == ["2"], "both strokes are tagged")
    t.tool("pen")
    t.draw([(100, 300), (300, 300)])
    t.settle()
    t.save()
    before = colors()
    t.check(len(before) == 3, "a third stroke has no tag", str(before))
    t.kill_app()

    t.launch(t.doc_path)
    t.settle()
    t.check(press(t, "ctrl+shift+F9") == ["2"], "the new program finds the tagged ones")
    t.save()
    after = colors()
    t.check([c[:7] for c in after[:2]] == ["#ff0000"] * 2 and after[2] == before[2], "they are red", str(after))
    t.combo("ctrl+z")
    t.settle()
    t.save()
    t.check(colors() == before, "one undo takes it back", str(colors()))
    t.check(t.alive(), "application alive")


# The buttons of the three tools, at the end of the header bar
DRAWING_TOOL_BUTTONS = {"stamp": (806, 27), "ruler": (842, 27), "note": (877, 27)}


@scenario("plugins.drawing_tools", "plugins")
def drawing_tools(t: T) -> None:
    """The shipped plugin DrawingTools: each tool from its button, its preview, the result, and one undo step each."""
    t.start(plugins=["DrawingTools"])
    empty = t.settle()
    t.snap("toolbar")

    t.click(*DRAWING_TOOL_BUTTONS["stamp"])
    t.settle(timeout=3, quiet=0.3)
    t.move(*t.pt(150, 120))
    t.down()
    t.move(*t.pt(152, 122))
    t.check(t.wait_for(lambda: frame_diff(empty, t.frame()) > 1000, 5, what="preview"), "the stamp is under the pen")
    t.snap("stamp preview")
    t.up()
    t.settle(timeout=3, quiet=0.4)
    t.save()
    t.check(len(t.doc().images) == 1, "a click places the stamp", str(len(t.doc().images)))

    def hold(start: tuple[float, float], end: tuple[float, float], label: str) -> None:
        before = t.settle()
        t.move(*t.pt(*start))
        t.down()
        for i in range(1, 21):
            t.move(*t.pt(start[0] + (end[0] - start[0]) * i / 20, start[1] + (end[1] - start[1]) * i / 20))
            time.sleep(0.01)
        t.check(t.wait_for(lambda: frame_diff(before, t.frame()) > 500, 5, what="preview"), f"{label}: a preview")
        t.settle(timeout=2, quiet=0.2)
        t.snap(f"{label} preview")

    t.click(*DRAWING_TOOL_BUTTONS["ruler"])
    t.park_pointer()
    before = t.settle(quiet=0.5)
    hold((100, 220), (420, 260), "ruler")
    t.up()
    t.park_pointer()
    after = t.settle(timeout=3, quiet=0.5)
    t.check(frame_diff(before, after) < 500, "the ruler leaves nothing", str(frame_diff(before, after)))

    t.click(*DRAWING_TOOL_BUTTONS["note"])
    t.settle(timeout=3, quiet=0.3)
    hold((200, 380), (420, 330), "arrow with note")
    t.up()
    t.settle(timeout=3, quiet=0.4)
    t.snap("results")
    t.save()
    doc = t.doc()
    t.check([len(doc.shapes), len(doc.texts), len(doc.images)] == [2, 1, 1], "the note adds an arrow, a box and a text",
            str([len(doc.shapes), len(doc.texts), len(doc.images)]))

    t.combo("ctrl+z")
    t.settle(timeout=3, quiet=0.4)
    t.save()
    doc = t.doc()
    t.check([len(doc.shapes), len(doc.texts), len(doc.images)] == [0, 0, 1], "one undo takes the note")
    t.combo("ctrl+z")
    t.settle(timeout=3, quiet=0.4)
    t.save()
    t.check(len(t.doc().images) == 0, "one undo takes the stamp")
    t.check(t.alive(), "application alive")


@scenario("plugins.tool_style_bar", "plugins")
def tool_style_bar(t: T) -> None:
    """The style bar has the color and the width of a plugin's tool, if it has them, also in a narrow window. What is
    chosen there is what its script gets."""
    note = ("stroke", "width")
    t.start(plugins=["DrawingTools"], settings=app_settings(themeVariant="forceLight"))

    t.click(*DRAWING_TOOL_BUTTONS["ruler"])
    t.park_pointer()
    # The first click after the start: a busy computer may take longer than one look at the screen
    t.check(t.wait_for(lambda: separators(t.frame()) == [] and row_visible(t)), "the ruler has a bar")
    t.check(separators(t.frame()) == [], "with its color alone", str(separators(t.frame())))
    t.snap("ruler")

    t.click(*DRAWING_TOOL_BUTTONS["note"])
    t.park_pointer()
    t.check(row_visible(t), "the note has a bar")
    t.snap("note")
    pick_swatch(t, note, "stroke", "red")
    press_in_row(t, note, "width_very_thick")
    relocate(t)
    t.draw([(120, 200), (300, 260)], step=5)
    t.settle(timeout=3, quiet=0.4)
    t.save()
    arrows = [s for s in t.doc().shapes if s.kind == "arrow"]
    t.check([(s.color[:7].lower(), s.width) for s in arrows] == [("#ff0000", 5.0)], "the arrow is red and 5 points wide",
            str([(s.color, s.width) for s in arrows]))
    t.snap("note drawn")

    t.set_output_size(480)
    relocate(t)
    t.park_pointer()
    t.check(row_visible(t), "480 px: the bar is there")
    t.snap("note 480")
    press_in_row(t, note, "width_fine")
    pick_swatch(t, note, "stroke", "blue")
    relocate(t)
    t.draw([(60, 400), (200, 460)], step=5)
    t.settle(timeout=3, quiet=0.4)
    t.save()
    arrows = [s for s in t.doc().shapes if s.kind == "arrow"]
    t.check(len(arrows) == 2 and arrows[1].color[:7].lower() == "#3333cc" and arrows[1].width == 1.0,
            "480 px: both can be chosen", str([(s.color, s.width) for s in arrows]))

    # The buttons of the plugin do not fit into a narrow window: choose the ruler in a wide one
    t.set_output_size(1280)
    t.settle(timeout=3, quiet=0.4)
    t.click(*DRAWING_TOOL_BUTTONS["ruler"])
    t.set_output_size(480)
    t.park_pointer()
    t.check(row_visible(t) and separators(t.frame()) == [], "480 px: the ruler has its color")
    t.snap("ruler 480")
    t.check(t.alive(), "application alive")


# ------------------------------------------------------------------------------------ context menus of the sidebar ---
# Where things are at 1280x720 with the sidebar open
SIDEBAR_SHOWN: AppSettings = {"tools.current": "hand", "showSidebar": "true"}
PAGES_TAB: Point = (20, 71)
MORE_BUTTON: Point = (157, 673)

PAGE_COMMANDS = """
local more = 0
local function add(id, label, menu, extra)
  local spec = { id = id, label = label, contextMenu = menu, run = function(on)
    local numbers = {}
    for i, page in ipairs(xoj.document.selectedPages()) do numbers[i] = page.number end
    report(id .. ' ' .. table.concat(numbers, ',') .. ' ' .. xoj.document.currentPage().layerInUse.name)
  end }
  for name, value in pairs(extra or {}) do spec[name] = value end
  return xoj.commands.add(spec)
end
function initUi()
  add('picture', 'Save Page as Picture…', 'pages')
  add('mark', 'Mark as Reviewed', { 'pages', 'layers' }, { checked = false })
  add('grey', 'Send to Printer Room', 'pages', { enabled = false })
  xoj.commands.add{ id = 'more', label = 'More', accelerator = '<Control><Shift>F9', run = function()
    for _, label in ipairs{ 'Add Page Number', 'Split Page', 'Count the Words' } do
      more = more + 1
      add('more' .. more, label, 'pages')
    end
  end }
end
"""


def right_click(t: T, at: Point, label: str) -> None:
    """Opens the menu there and takes a picture of it."""
    t.click(*at, btn="right")
    t.snap(label, t.settle(timeout=3, quiet=0.4))


def chosen(t: T, at: Point) -> list[str]:
    """Clicks on this entry of the open menu and returns what the plugins reported meanwhile."""
    seen = len(reported(t))
    t.click(*at)
    t.settle(timeout=3, quiet=0.4)
    return reported(t)[seen:]


def context_menus(t: T, preset: str, variant: str) -> None:
    """Commands of a plugin in the menus of the page list: of a right click and of the button at the end of the row."""
    card: Point = (90, 160)
    fourth_card: Point = (90, 500)
    first_entry: Point = (120, 522)     # of the plugin, in the menu of a right click on the first card
    grey_entry: Point = (120, 587)

    add_plugin(t, "Page_tools", PAGE_COMMANDS)
    t.start(pages=4, settings=SIDEBAR_SHOWN | app_settings(themePresetName=preset, themeVariant=variant))
    t.settle()
    t.click(*PAGES_TAB)
    t.settle(quiet=0.5)

    right_click(t, card, "few")
    t.check(chosen(t, grey_entry) == [], "a grey entry does nothing")
    t.key("Escape")
    t.settle()
    right_click(t, card, "again")
    got = chosen(t, first_entry)
    t.check(got == ["picture 1 "], "it works on the page of the right click", str(got))

    t.mod_down("ctrl")
    t.click(*fourth_card)
    t.mod_up("ctrl")
    t.settle()
    right_click(t, card, "two pages chosen")
    got = chosen(t, first_entry)
    t.check([line.split()[1] for line in got] == ["1,4"], "or on the chosen pages", str(got))

    t.click(*MORE_BUTTON)
    t.snap("few, button", t.settle(quiet=0.5))
    t.key("Up")                         # from the end: the last one which is not grey
    t.key("Return")
    t.settle(quiet=0.4)
    t.check(reported(t)[-1].split()[:2] == ["mark", "1,4"], "the same with the button", str(reported(t)))

    press(t, "ctrl+shift+F9")
    right_click(t, card, "many")
    t.check(chosen(t, first_entry) == [], "a submenu opens")
    t.snap("many, submenu")
    t.key("Escape")
    t.key("Escape")
    t.settle()
    t.click(*MORE_BUTTON)
    t.snap("many, button", t.settle(quiet=0.5))
    t.check(t.alive(), "application alive")


@scenario("plugins.context_menus_light", "plugins")
def context_menus_light(t: T) -> None:
    """Commands of a plugin in the menus of the page list, in the light theme."""
    context_menus(t, "light", "forceLight")


@scenario("plugins.context_menus_dark", "plugins")
def context_menus_dark(t: T) -> None:
    """Commands of a plugin in the menus of the page list, in the dark theme."""
    context_menus(t, "dark", "forceDark")


@scenario("plugins.context_menus_of_layers", "plugins")
def context_menus_of_layers(t: T) -> None:
    """The same in the layer list: a right click goes to the layer first. The background has no commands of plugins."""
    add_plugin(t, "Page_tools", PAGE_COMMANDS)
    t.launch(layer_doc(t, ["A", "B", "C"]), settings=SIDEBAR_SHOWN)
    t.settle()
    t.click(*LAYERS_TAB)
    t.settle(quiet=0.5)
    right_click(t, row(2), "layer")
    got = chosen(t, (120, 485))
    t.check(got == ["mark 1 A"], "it works on the layer of the right click", str(got))
    right_click(t, BACKGROUND_ROW, "background")
    t.key("Escape")
    t.settle()
    t.click(*MORE_BUTTON)
    t.snap("layer, button", t.settle(quiet=0.5))
    t.check(t.alive(), "application alive")


# In the bar of the stamp, from the line between its two options
STAMP_OPTIONS = {"less": -87, "width": -54, "more": -21, "centered": 50}
STAMP_SLIDER_Y = 192


@scenario("plugins.tool_options", "plugins")
def tool_options(t: T) -> None:
    """The options of the stamp in the style bar: a step, typing with Enter, Escape and a click elsewhere, the switch.
    Each holds for the next stamp, and the tool keys work again afterwards."""
    t.start(plugins=["DrawingTools"], settings=app_settings(themeVariant="forceLight"))
    t.click(*DRAWING_TOOL_BUTTONS["stamp"])
    t.park_pointer()
    # The first click after the start: see tool_style_bar. The bar of the pen has more lines
    t.check(t.wait_for(lambda: len(separators(t.frame())) == 1 and row_visible(t)), "the stamp has a bar")
    lines = separators(t.settle())
    t.snap("stamp")
    t.check(len(lines) == 1, "with two options", str(lines))

    def press_option(name: str) -> None:
        t.click(separators(t.frame())[0] + STAMP_OPTIONS[name], 73)
        t.settle(timeout=2, quiet=0.25)

    def place(x: float, y: float) -> tuple[int, int]:
        """Stamps there. Returns the width of the picture and how far its left edge is from the pointer."""
        relocate(t)
        t.click(*t.pt(x, y))
        t.settle(timeout=3, quiet=0.4)
        t.save()
        image = t.doc().images[-1]
        return round(image.right - image.left), round(x - image.left)

    t.check(place(100, 200) == (48, 24), "the defaults", str(t.doc().images[-1]))
    press_option("more")
    press_option("more")
    placed = place(200, 200)
    t.check(placed == (50, 25), "two steps", str(placed))

    press_option("width")
    t.combo("ctrl+a")
    t.type("120")
    t.snap("typing")
    t.key("Return")
    t.settle(timeout=2, quiet=0.25)
    placed = place(300, 200)
    t.check(placed == (120, 60), "typed, with Enter", str(placed))

    press_option("width")
    t.combo("ctrl+a")
    t.type("300")
    t.key("Escape")
    t.settle(timeout=2, quiet=0.25)
    placed = place(300, 400)
    t.check(placed == (120, 60), "Escape gives it up", str(placed))

    press_option("width")
    t.combo("ctrl+a")
    t.type("30")
    t.click(200, 600)
    t.settle(timeout=2, quiet=0.25)
    press_option("centered")
    t.park_pointer()
    t.snap("not centered")
    placed = place(150, 450)
    t.check(placed == (30, 0), "typed, with a click elsewhere, and not centered", str(placed))

    press_option("width")
    t.key("Escape")
    t.settle(timeout=2, quiet=0.25)
    t.key("p")
    t.settle(timeout=2, quiet=0.25)
    t.check(separators(t.frame()) != lines, "the key of the pen works after a popover")
    t.check(t.alive(), "application alive")


@scenario("plugins.held_slider", "plugins")
def held_slider(t: T) -> None:
    """The popover of an option closes by Escape while its slider is held: the place of the slider holds, for the next
    stamp too, and letting go afterwards changes nothing."""
    t.start(plugins=["DrawingTools"], settings=app_settings(themeVariant="forceLight"))
    t.click(*DRAWING_TOOL_BUTTONS["stamp"])
    t.park_pointer()
    # The first click after the start: see tool_style_bar. The bar of the pen has more lines
    t.check(t.wait_for(lambda: len(separators(t.frame())) == 1 and row_visible(t)), "the stamp has a bar")
    t.settle()
    width = separators(t.frame())[0] + STAMP_OPTIONS["width"]

    def place(x: float, y: float) -> int:
        """Stamps there. Returns the width of the picture."""
        relocate(t)
        t.click(*t.pt(x, y))
        t.settle(timeout=3, quiet=0.4)
        t.save()
        image = t.doc().images[-1]
        return round(image.right - image.left)

    t.click(width, 73)
    t.settle(timeout=2, quiet=0.25)
    t.snap("open")
    t.move(width, STAMP_SLIDER_Y)
    t.down()
    for dx in range(0, 24, 4):
        t.move(width + dx, STAMP_SLIDER_Y)
        time.sleep(0.03)
    t.settle(timeout=2, quiet=0.25)
    t.snap("held")
    t.key("Escape")  # The slider takes the first one, and goes on being held
    t.settle(timeout=2, quiet=0.25)
    t.key("Escape")
    t.settle(timeout=2, quiet=0.25)
    t.up()
    t.settle(timeout=2, quiet=0.25)
    t.snap("let go")
    dragged = place(200, 250)
    t.check(dragged > 100, "the place of the slider holds", str(dragged))

    t.click(width, 73)
    t.settle(timeout=2, quiet=0.25)
    t.combo("ctrl+a")
    t.type("60")
    t.key("Return")
    t.settle(timeout=2, quiet=0.25)
    placed = place(500, 150)
    t.check(placed == 60, "another width can be typed", str(placed))
    t.click(width, 73)
    t.settle(timeout=2, quiet=0.25)
    t.snap("open again")
    t.key("Escape")
    t.settle(timeout=2, quiet=0.25)
    placed = place(500, 350)
    t.check(placed == 60, "and the slider keeps it", str(placed))
    t.check(t.alive(), "application alive")


PANEL_X = 90
FIRST_ROW_Y, ROW_HEIGHT = 120, 38
BOX_X = 25


def panel_row(i: int) -> Point:
    """The i-th row of a list with one line in each row, from the top."""
    return PANEL_X, FIRST_ROW_Y + ROW_HEIGHT * i


@scenario("plugins.panel", "plugins")
def panel(t: T) -> None:
    """A list of a plugin in the sidebar, with the mouse and the keyboard."""
    add_plugin(t, "panel", """
local xoj = require('xoj')
local done = {}
local panel
local function show()
  local rows = {}
  for n = 1, 3 do rows[n] = { id = n, label = 'Row ' .. n, checked = done[n] or false } end
  panel:setRows(rows)
end
local more = xoj.commands.add{ id = 'more', label = 'More', icon = 'list-add-symbolic', run = function() report('more') end }
panel = xoj.panels.add{
  id = 'p', label = 'Rows', icon = 'view-list-symbolic', accelerator = '<Control><Shift>F9', buttons = { more },
  run = function(row) report('run ' .. row.id .. (panel.selected == row and '' or ' not marked')) end,
  toggle = function(row, on) report('toggle ' .. row.id .. ' ' .. tostring(on)) done[row.id] = on show() end,
}
show()
""", ini="api=2\npermissions=files\n")
    t.start(settings=app_settings(themeVariant="forceLight"))
    closed = t.frame()
    press(t, "ctrl+shift+F9")
    t.check(t.wait_for(lambda: frame_diff(region(closed, 0, 60, 180, 700), region(t.frame(), 0, 60, 180, 700)) > 2000),
            "the keys open the sidebar")
    t.settle(timeout=3)
    t.snap("open")

    def does(what: Callable[[], object], expected: list[str], message: str) -> None:
        seen = len(reported(t))
        what()
        t.wait_for(lambda: len(reported(t)) >= seen + len(expected), 3)
        t.settle(timeout=3)
        got = reported(t)[seen:]
        t.check(got == expected, message, str(got))

    # The command has given it the keyboard, on the first row
    does(lambda: t.key("Return"), ["run 1"], "Enter runs the first row")
    does(lambda: t.key("Down"), [], "an arrow runs nothing")
    does(lambda: t.key("space"), ["toggle 2 true"], "the space bar turns the box of the next one")
    does(lambda: t.key("space"), ["toggle 2 false"], "the keyboard is still there, and the box is on")
    does(lambda: t.key("Return"), ["run 2"], "and so is Enter")

    does(lambda: t.click(*panel_row(2)), ["run 3"], "a click runs a row")
    does(lambda: t.click(*panel_row(0), count=2), ["run 1"], "a double click runs it once")
    does(lambda: t.click(BOX_X, panel_row(1)[1]), ["toggle 2 true"], "a click on a box turns it, and runs nothing")
    does(lambda: t.click(BOX_X, panel_row(1)[1]), ["toggle 2 false"], "the next one turns it back")

    def with_ctrl() -> None:
        t.mod_down("ctrl")
        t.click(*panel_row(2))
        t.mod_up("ctrl")
    does(with_ctrl, ["run 3"], "a click with Ctrl is a click, and the row stays marked")

    does(lambda: (t.click(*panel_row(1)), t.key("Tab"), t.key("space")), ["run 2", "more"], "Tab goes to the buttons")
    does(lambda: (t.combo("shift+Tab"), t.key("Return")), ["run 2"], "and Shift with Tab back to the row")

    def drag_away() -> None:
        t.drag([panel_row(0), panel_row(2)])
    does(drag_away, [], "a button which goes up over another row runs nothing")
    does(lambda: t.click(*panel_row(6)), [], "nor does a click below the rows")
    t.snap("used")

    # Escape gives the keyboard back to the page, where Delete and the arrows mean something else
    t.click(*panel_row(1))
    t.key("Escape")
    does(lambda: t.key("Return"), [], "after Escape, Enter is no key of the list")
    t.check(t.alive(), "application alive")


def headings_doc(t: T) -> Path:
    """Three pages with large and small texts."""
    pages = (("Harbour visit", 24), ("Boats and their names", 18), ("a small remark", 12)), (("Lighthouse", 24),), (
        ("What we want to see next time when the weather is better", 20),)
    xml = '<?xml version="1.0"?><xournal creator="xopp-e2e" fileversion="4">'
    for texts in pages:
        lines = "".join(f'<text font="Sans" size="{size}" x="60" y="{60 + 120 * i}" color="#000000ff">{words}</text>'
                        for i, (words, size) in enumerate(texts))
        xml += ('<page width="800" height="480"><background type="solid" color="#ffffffff" style="plain"/>'
                f"<layer>{lines}</layer></page>")
    path = t.work / "harbour.xopp"
    with gzip.open(path, "wb") as f:
        f.write((xml + "</xournal>").encode())
    return path


def headings_look(t: T, variant: str) -> None:
    t.launch(headings_doc(t), plugins=["Headings"], settings=app_settings(themeVariant=variant, sidebarWidth="260"))
    t.settle()
    t.command("Show Headings")
    t.settle(timeout=3)
    t.park_pointer()
    before = t.snap("listed")
    t.check(before.exists(), "the panel is open")
    page = t.frame()
    t.click(*panel_row(3))
    t.settle(timeout=3)
    t.check(frame_diff(region(page, 400, 120, 1200, 600), region(t.frame(), 400, 120, 1200, 600)) > 300,
            "a click goes to the page of the heading")
    t.snap("third page")
    t.check(t.alive(), "application alive")


@scenario("plugins.headings_light", "plugins")
def headings_light(t: T) -> None:
    """The shipped plugin Headings: a click goes to the text."""
    headings_look(t, "forceLight")


@scenario("plugins.headings_dark", "plugins")
def headings_dark(t: T) -> None:
    """The same in the dark."""
    headings_look(t, "forceDark")
