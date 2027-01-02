"""Blocks of a plugin's panel with real keys, clicks and drags."""
from __future__ import annotations

import gzip
import time
from pathlib import Path

import numpy as np

from e2elib import RGB, Point, T, bbox_of_mask, frame_diff, region, scenario
from scenarios_canvas_accent import app_settings
from scenarios_plugins import add_plugin, press, reported

# The fill of the primary and the dangerous button in the light look, as drawn
PRIMARY: RGB = (0x35, 0x84, 0xE4)
DANGER: RGB = (227, 188, 190)
FILLING: RGB = (0x20, 0x40, 0x80)  # of AREA
SIDEBAR_WIDTH = 300
BELOW_TABS = 95  # the line under the open tab has the accent color too

CARDS = """
local xoj = require('xoj')
local panel = xoj.panels.add{ id = 'p', label = 'Cards', icon = 'view-list-symbolic', accelerator = '<Control><Shift>F9' }
local front
local function back()
  panel:setContent{
    { kind = 'label', size = 'xl', text = 'Question' },
    { kind = 'button', id = 'known', label = 'Known', style = 'danger', run = function() report('known') front() end } }
end
function front()
  panel:setContent{
    { kind = 'label', size = 'xl', text = 'Question' },
    { kind = 'button', id = 'show', label = 'Show answer', style = 'primary', run = function() report('show') back() end },
    { kind = 'button', id = 'skip', label = 'Skip', run = function() report('skip') end } }
end
front()
"""


def where(t: T, color: RGB) -> Point | None:
    """The middle of what the app draws in this color in the sidebar: it is asked, no place is fixed."""
    shot = region(t.frame(), 0, BELOW_TABS, SIDEBAR_WIDTH, 700)
    mask = np.abs(shot.astype(int) - np.array(color, dtype=int)).sum(axis=2) <= 40
    if int(mask.sum()) < 500:
        return None
    box = bbox_of_mask(mask)
    assert box is not None
    return (box[0] + box[2]) // 2, BELOW_TABS + (box[1] + box[3]) // 2


@scenario("blocks.keys_and_clicks", "plugins")
def keys_and_clicks(t: T) -> None:
    """Buttons of a content: clicks, a double click, Tab, a held Enter and Escape."""
    add_plugin(t, "cards", CARDS, ini="api=2\npermissions=files\n")
    t.start(settings=app_settings(themeVariant="forceLight", sidebarWidth=str(SIDEBAR_WIDTH)))
    press(t, "ctrl+shift+F9")
    t.check(t.wait_for(lambda: where(t, PRIMARY) is not None), "the keys open the panel")
    t.settle(timeout=3)
    t.snap("front")
    time.sleep(0.4)  # a button which has just appeared takes no click

    def says(what: str) -> list[str]:
        seen = len(reported(t))
        if what == "double":
            at = where(t, PRIMARY)
            assert at is not None
            t.click(*at, count=2)
        elif what == "danger":
            at = where(t, DANGER)
            assert at is not None
            t.click(*at)
        elif what == "hold":
            t.sess.inject("kd Return")
            time.sleep(1.6)
            t.sess.inject("ku Return")
            t.sess.inject("sync")
        else:
            t.key(what)
        t.settle(timeout=3)
        time.sleep(0.4)
        return reported(t)[seen:]

    got = says("double")
    t.check(got == ["show"], "a double click does not press the button which appears under the pointer", str(got))
    t.snap("back")
    got = says("danger")
    t.check(got == ["known"], "a click runs the button", str(got))
    got = says("Return")
    t.check(got == ["show"], "the keyboard stays in the panel, and Enter runs the button", str(got))
    got = says("hold")
    t.check(got == ["known"], "a held Enter runs one button only", str(got))
    got = says("Tab")
    t.check(got == [], "Tab runs nothing", str(got))
    got = says("space")
    t.check(got == ["skip"], "the space bar runs the next button", str(got))
    says("Escape")
    got = says("Return")
    t.check(got == [], "after Escape the keys are the page's", str(got))
    t.snap("end")
    t.check(t.alive(), "application alive")


FOLDERS = """
local xoj = require('xoj')
local panel = xoj.panels.add{ id = 'p', label = 'Folders', icon = 'view-list-symbolic', accelerator = '<Control><Shift>F9' }
local function folder(n)
  panel:setContent{ { kind = 'list', id = 'folder' .. n, rows = { { id = 1, label = 'Folder ' .. n } },
                      run = function() report('folder ' .. n) folder(n + 1) end } }
end
panel:setContent{ { kind = 'button', id = 'open', label = 'Open', style = 'primary',
                    run = function() report('open') folder(1) end } }
"""


@scenario("blocks.held_key", "plugins")
def held_key(t: T) -> None:
    """A held Enter runs one thing, also if another list comes under the keyboard each time."""
    add_plugin(t, "folders", FOLDERS, ini="api=2\npermissions=files\n")
    t.start(settings=app_settings(themeVariant="forceLight", sidebarWidth=str(SIDEBAR_WIDTH)))
    press(t, "ctrl+shift+F9")
    t.check(t.wait_for(lambda: where(t, PRIMARY) is not None), "the keys open the panel")
    time.sleep(0.4)  # a button which has just appeared takes no click

    def hold() -> list[str]:
        seen = len(reported(t))
        t.sess.inject("kd Return")
        time.sleep(1.6)
        t.sess.inject("ku Return")
        t.sess.inject("sync")
        t.settle(timeout=3)
        return reported(t)[seen:]

    got = hold()
    t.check(got == ["open"], "a key held on a button runs no row", str(got))
    got = hold()
    t.check(got == ["folder 1"], "a key held on a row runs no row of the next list", str(got))
    got = press(t, "Return") + press(t, "Return")
    t.check(got == ["folder 2", "folder 3"], "each press runs one", str(got))
    t.check(t.alive(), "application alive")


CHAT = """
local xoj = require('xoj')
local panel = xoj.panels.add{ id = 'p', label = 'Chat', icon = 'view-list-symbolic', accelerator = '<Control><Shift>F9' }
local items = {}
for i = 1, 30 do
  items[i] = { id = i, from = i % 2 == 1 and 'user' or nil, markdown = true,
               text = i % 2 == 1 and ('Question ' .. i) or ('Answer **' .. i .. '** with words which go over lines.') }
end
items[31] = { id = 31, busy = true, markdown = true, text = 'Start' }
local function show() panel:setContent{ { kind = 'messages', id = 'log', label = 'Chat', items = items } } end
xoj.commands.add{ id = 'grow', label = 'Grow', accelerator = '<Control><Shift>F8', run = function()
  for i = 1, 3 do items[31].text = items[31].text .. '\\n\\nA further paragraph, number ' .. i .. '.' end
  show() report('grown')
end }
show()
"""


@scenario("blocks.chat_scrolling", "plugins")
def chat_scrolling(t: T) -> None:
    """A chat stays at its end while an answer grows; who has scrolled up with the wheel stays there."""
    add_plugin(t, "chat", CHAT, ini="api=2\npermissions=files\n")
    t.start(settings=app_settings(themeVariant="forceLight", sidebarWidth=str(SIDEBAR_WIDTH)))
    press(t, "ctrl+shift+F9")

    def seen() -> np.ndarray:
        t.settle(timeout=4, quiet=0.5, max_diff=200)  # the spinner turns
        # Without the scrollbar at the end, and without the lowest lines, where the spinner is
        return region(t.frame(), 0, BELOW_TABS + 10, SIDEBAR_WIDTH - 20, 500).copy()

    before = seen()
    t.snap("end")
    got = press(t, "ctrl+shift+F8")
    after = seen()
    t.check(got == ["grown"], "the answer grows", str(got))
    t.check(frame_diff(before, after) > 1000, "who is at the end sees the new text", str(frame_diff(before, after)))
    t.move(SIDEBAR_WIDTH // 2, 300)
    for _ in range(8):
        t.scroll(dy=-60)
        time.sleep(0.05)
    before = seen()
    t.snap("scrolled up")
    got = press(t, "ctrl+shift+F8")
    after = seen()
    t.check(got == ["grown"], "the answer grows again", str(got))
    t.check(frame_diff(before, after) < 100, "who has scrolled up stays", str(frame_diff(before, after)))


CHAT_WORDS = """
local xoj = require('xoj')
local panel = xoj.panels.add{ id = 'p', label = 'Chat', icon = 'view-list-symbolic', accelerator = '<Control><Shift>F9' }
panel:setContent{ { kind = 'messages', id = 'log', items = {
  { id = 1, markdown = true, text = 'photosynthesis photosynthesis\\n\\n```\\nchlorophyll chlorophyll\\n```' } } } }
"""


@scenario("blocks.chat_copy", "plugins")
def chat_copy(t: T) -> None:
    """A word marked in a message is copied with Ctrl+C: one of the text and one of a code block."""
    add_plugin(t, "chat", CHAT_WORDS, ini="api=2\npermissions=files\n")
    t.start(settings=app_settings(themeVariant="forceLight", sidebarWidth=str(SIDEBAR_WIDTH)))
    press(t, "ctrl+shift+F9")
    t.settle()
    t.snap("chat")

    def copied(word: str) -> bool:
        # Downwards until a double click meets the word: the height of the lines is the font's
        for y in range(BELOW_TABS + 4, BELOW_TABS + 200, 8):
            t.sess.set_clipboard("before")
            time.sleep(0.5)  # not a triple click
            t.click(50, y, count=2)
            t.combo("ctrl+c")
            if t.wait_for(lambda: t.sess.clipboard() == word, 0.3):
                t.snap(word)
                return True
        return False

    t.check(copied("photosynthesis"), "a word of the text", t.sess.clipboard())
    t.check(copied("chlorophyll"), "a word of the code", t.sess.clipboard())


def cards_doc(t: T) -> Path:
    texts = ("Capital of Peru :: Lima", "Capital of Chile :: Santiago")
    lines = "".join(f'<text font="Sans" size="20" x="80" y="{80 + 90 * i}" color="#000000ff">{words}</text>'
                    for i, words in enumerate(texts))
    xml = ('<?xml version="1.0"?><xournal creator="xopp-e2e" fileversion="4">'
           '<page width="800" height="480"><background type="solid" color="#ffffffff" style="plain"/>'
           f"<layer>{lines}</layer></page></xournal>")
    path = t.work / "cards.xopp"
    with gzip.open(path, "wb") as f:
        f.write(xml.encode())
    return path


@scenario("blocks.flashcards", "plugins")
def flashcards(t: T) -> None:
    """The shipped plugin Flashcards: after "Show Flashcards", Space shows the answer, and Space again means "Good". The
    keys 1 and 2 choose colors and tools on the page, and must not while the keyboard is in the panel."""
    t.launch(cards_doc(t), plugins=["Flashcards"],
             settings=app_settings(themeVariant="forceLight", sidebarWidth=str(SIDEBAR_WIDTH)))
    t.settle()
    t.find_page()
    t.command("Show Flashcards")
    t.check(t.wait_for(lambda: where(t, PRIMARY) is not None), "the panel is open")

    def stroke(y: float) -> str:
        """Draws on the page and says which color it got."""
        t.draw([(500, y), (600, y)])
        t.settle(timeout=3)
        t.save()
        return t.doc().strokes[-1].color

    before = stroke(300)

    def press_key(name: str) -> None:
        time.sleep(0.5)  # a button which has just appeared takes no click
        t.key(name)
        t.settle(timeout=3)

    # The drawing has given the keyboard to the page. The command takes it into the panel, which is on screen already
    time.sleep(0.5)
    t.command("Show Flashcards")
    t.settle(timeout=3)
    press_key("space")  # On "Show answer", which has the keyboard
    press_key("space")  # The keyboard is on "Good" now
    t.snap("second card")
    for name in ("space", "1"):
        press_key(name)
    t.snap("done")
    t.check(stroke(340) == before, "a rating chooses no color")
    t.save()
    saved = gzip.decompress(t.doc_path.read_bytes()).decode()
    t.check(saved.count("known") == 2, "both ratings are kept in the file", saved)
    press_key("2")
    t.check(stroke(380) != before, "on the page the key chooses a color")


FIELDS = """
local xoj = require('xoj')
local panel = xoj.panels.add{ id = 'p', label = 'Fields', icon = 'view-list-symbolic' }
panel:setContent{
  { kind = 'text', id = 'question', label = 'Question',
    run = function(text) report('run ' .. text) end },
  { kind = 'switch', id = 'exact', label = 'Exact', change = function(on) report('exact ' .. tostring(on)) end } }
xoj.commands.add{ id = 'ask', label = 'Ask', accelerator = '<Control><Shift>F10',
                  run = function() panel:show() panel:focus('question') end }
"""


@scenario("blocks.fields", "plugins")
def fields(t: T) -> None:
    """Fields of a content: the letters are typed and choose no tool, Ctrl+Z, Enter, Tab and Space, Escape."""
    add_plugin(t, "fields", FIELDS, ini="api=2\npermissions=files\n")
    t.start(settings=app_settings(themeVariant="forceLight", sidebarWidth=str(SIDEBAR_WIDTH)))
    press(t, "ctrl+shift+F10")
    time.sleep(0.4)

    def says(*keys: str) -> list[str]:
        seen = len(reported(t))
        for k in keys:
            t.key(k)
        t.settle(timeout=3)
        time.sleep(0.4)
        return reported(t)[seen:]

    t.type("ehp")
    got = says("Return")
    t.check(got == ["run ehp"], "the letters are typed into the field and Enter runs it", str(got))
    t.type("x")
    t.combo("ctrl+z")
    got = says("Return")
    # How much one step takes back is GTK's affair
    t.check(len(got) == 1 and got[0] != "run ehpx" and got[0].startswith("run "),
            "Ctrl+Z takes back what was typed in the field", str(got))
    t.snap("typed")
    got = says("Tab", "space")
    t.check(got == ["exact true"], "Tab goes on to the switch, and Space turns it", str(got))
    t.snap("switched")
    got = says("Escape", "space", "Return")
    t.check(got == [], "after Escape the keys are the page's", str(got))
    t.check(t.alive(), "application alive")


AREA = """
local xoj = require('xoj')
local panel = xoj.panels.add{ id = 'p', label = 'Area', icon = 'view-list-symbolic', accelerator = '<Control><Shift>F9' }
local function box(a)
  return { { kind = 'path', points = { 0, 0, a.width, 0, a.width, a.height, 0, a.height }, fill = 0x204080 } }, 'box'
end
panel:setContent{ { kind = 'drawing', id = 'g', label = 'Area', height = 200, draw = box,
  press = function(e, g) g.moves = 0 report('press ' .. e.clicks) end,
  move = function(e, g) g.moves = g.moves + 1 end,
  release = function(e, g) report(('release %.0f %.0f %s'):format(e.x - e.start.x, e.y - e.start.y, g.moves >= 3)) end,
  cancel = function() report('cancel') end,
  key = function(e) if not e.repeated then report('key ' .. e.key) end end,
  keyUp = function(e) report('up ' .. e.key) end } }
"""


@scenario("blocks.drawing_area_input", "plugins")
def drawing_area_input(t: T) -> None:
    """A drawing of a plugin is dragged and gets keys: here the events come from the Wayland compositor."""
    add_plugin(t, "area", AREA, ini="api=2\n")
    t.start(settings=app_settings(themeVariant="forceLight", sidebarWidth=str(SIDEBAR_WIDTH)))
    press(t, "ctrl+shift+F9")
    t.check(t.wait_for(lambda: where(t, FILLING) is not None), "the keys open the panel")
    t.settle(timeout=3)  # the sidebar slides in: its place counts once it stands still
    at = where(t, FILLING)
    assert at is not None
    x, y = at

    def after(wanted: list[str], what: str, seen: int) -> None:
        t.wait_for(lambda: len(reported(t)) - seen >= len(wanted), timeout=3)
        t.settle(timeout=3)
        t.check(reported(t)[seen:] == wanted, what, str(reported(t)[seen:]))

    def begin() -> int:
        seen = len(reported(t))
        t.move(x - 30, y)
        t.down()
        for step in range(1, 7):
            t.move(x - 30 + 10 * step, y + 5 * step)
            time.sleep(0.04)
        return seen

    seen = begin()
    t.up()
    after(["press 1", "release 60 30 true"], "a drag: press, its motions and release", seen)
    time.sleep(0.6)  # no double click
    seen = begin()
    t.combo("Escape")
    t.up()
    after(["press 1", "cancel"], "Escape ends a drag", seen)

    seen = len(reported(t))
    t.combo("F8")
    t.combo("a")
    after(["key F8", "up F8", "key a", "up a"], "the area has the keyboard after the click", seen)
    seen = len(reported(t))
    t.sess.inject("kd b")
    t.wait_for(lambda: len(reported(t)) > seen, timeout=3)
    t.combo("Tab")
    t.sess.inject("ku b")
    after(["key b", "up b"], "a held key ends once when the keyboard goes on", seen)
