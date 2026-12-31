"""Blocks of a plugin's panel with real keys and clicks."""
from __future__ import annotations

import time

import numpy as np

from e2elib import RGB, Point, T, bbox_of_mask, frame_diff, region, scenario
from scenarios_canvas_accent import app_settings
from scenarios_plugins import add_plugin, press, reported

# The fill of the primary and the dangerous button in the light look, as drawn
PRIMARY: RGB = (0x35, 0x84, 0xE4)
DANGER: RGB = (227, 188, 190)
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
    t.check(t.alive(), "application alive")
