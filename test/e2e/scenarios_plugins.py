"""Commands of plugins with real keys: which of two commands with the same accelerator runs."""
from __future__ import annotations

from pathlib import Path

from e2elib import T, scenario

REPORT = """
local file = [==[{report}]==]
function report(text)
  local f = assert(io.open(file, 'a'))
  f:write(tostring(text), '\\n')
  f:close()
end
"""


def add_plugin(t: T, name: str, script: str) -> None:
    """Installs a plugin into the user's folder. Before t.start(). `report(text)` adds a line to reported()."""
    folder = t.xdg / "config" / "xournalpp" / "plugins" / name
    folder.mkdir(parents=True)
    (folder / "plugin.ini").write_text("[default]\nenabled=true\n\n[plugin]\nmainfile=main.lua\n")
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
