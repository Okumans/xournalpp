"""Comprehensive E2E scenarios for the unified contextual StyleBar (Wave 3).

Covers Pen, Highlighter, Eraser, Laser Pointer, idle Text pre-toggles, active TextEditor live formatting
without focus loss, Shape Label live editing, stroke/text selection edits with single-step Undo, and clean
light/dark/narrow overflow gallery snapshots for Pen, Highlighter, Eraser, Text (active editor), and Shape.
"""
from collections.abc import Sequence
from pathlib import Path
import re
import subprocess
from typing import cast

import numpy as np

from e2elib import COLORS, AppSettings, Frame, Point, StrokeSpec, T, count_color, frame_diff, region, scenario
from scenarios_export import run
from scenarios_shape_style import (CLOSED, ERASER_TOOL, HIGHLIGHTER_TOOL, PEN_TOOL, RECT_PTS, ROW_Y, SWATCH_COLS,
                                   SWATCH_DX, SWATCH_DX0, SWATCH_DY, SWATCH_Y0, click_ink, draw_shape, more_dots_x,
                                   open_popover, pick_swatch, press, relocate, row_visible, saved, select_object,
                                   separators, undo)

TEXT_GROUPS = ("font", "textStyle", "textColor", "textAlign")            # the tool, before there is a text
EDITOR_GROUPS = (*TEXT_GROUPS, "link")
TEXT_SELECTED = ("font", "textStyle", "textColor", "textAlign", "link", "align", "order")
STROKE_SELECTED = ("stroke", "fill", "width", "lineStyle", "link", "align", "order")

# Popover geometry for the StrokeToggle Fill panel (Pen / Highlighter / Stroke selection), relative to button centre.
STROKE_FILL_SWITCH_DX = 74
STROKE_FILL_TOGGLE_Y = 131
STROKE_FILL_SLIDER_Y = 197
STROKE_FILL_SLIDER_X0 = -89
STROKE_FILL_SLIDER_X1 = 90

# Font group offsets (g0) relative to the separator left of textStyle.
FONT_FAMILY_X = -170
FONT_SIZE_DEC_X = -120
FONT_SIZE_X = -70
FONT_SIZE_INC_X = -20

# EraserMode group offsets (g0) relative to the separator left of width.
ERASER_STANDARD_X = -255
ERASER_WHITEOUT_X = -167
ERASER_DELETE_X = -62

# TextStyle segmented toggle buttons (B | I | U | S | x² | x₂) relative to separator left of textStyle.
TEXT_BOLD_X = 20
TEXT_ITALIC_X = 47
TEXT_UNDERLINE_X = 74
TEXT_STRIKE_X = 101
TEXT_SUPER_X = 128
TEXT_SUB_X = 155

# TextAlign segmented toggle buttons (Left | Center | Right | Justify) relative to separator left of textAlign.
ALIGN_LEFT_X = 20
ALIGN_CENTER_X = 47
ALIGN_RIGHT_X = 74
ALIGN_JUSTIFY_X = 101

# TextColor button relative to separator left of textColor.
TEXT_COLOR_X = 28
# Highlight control right of it: the toggle in the color used last, and the arrow of its colors.
HIGHLIGHT_X = 71
HIGHLIGHT_ARROW_X = 103
# Its popover relative to the arrow: one row of six presets, below it None | Custom...
HIGHLIGHT_PRESET_X0, HIGHLIGHT_PRESET_DX, HIGHLIGHT_PRESET_Y = -105, 42, 128
HIGHLIGHT_NONE_X, HIGHLIGHT_NONE_Y = -63, 177

FONT_STEPS = (6, 8, 9, 10, 11, 12, 14, 16, 18, 20, 24, 28, 32, 36, 48, 72)
SIZE_DX0, SIZE_DX, SIZE_COLS = -75, 50, 4
SIZE_Y0, SIZE_DY = 128, 36


def _sep(t: T, expected_groups: Sequence[str]) -> list[int]:
    # The row may come after the tool has settled, on a busy machine
    seps: list[int] = []

    def shown() -> bool:
        nonlocal seps
        seps = separators(t.frame())
        return len(seps) == len(expected_groups) - 1

    if not t.wait_for(shown, 5, what="style bar groups"):
        t.check(False, f"row shows {len(expected_groups)} groups ({', '.join(expected_groups)})",
                f"separators at {seps}")
        raise RuntimeError(f"unexpected separators {seps} for {expected_groups}")
    return seps


def click_group_x(t: T, groups: Sequence[str], group_name: str, dx: int) -> Point:
    seps = _sep(t, groups)
    i = list(groups).index(group_name)
    base = seps[0] if i == 0 else seps[i - 1]
    p = (base + dx, ROW_Y)
    t.click(*p)
    t.settle(timeout=2, quiet=0.2)
    return p


def _open_group_popover(t: T, groups: Sequence[str], group_name: str, dx: int) -> int:
    seps = _sep(t, groups)
    i = list(groups).index(group_name)
    base = seps[0] if i == 0 else seps[i - 1]
    bx = base + dx
    band = (bx - 30, 104, bx + 30, 116)
    before = region(t.frame(), *band).copy()
    t.click(bx, ROW_Y)
    opened = t.wait_for(lambda: frame_diff(before, region(t.frame(), *band)) > 300, 5, what=f"{group_name} popover")
    t.settle(timeout=2, quiet=0.25)
    if not opened:
        t.check(False, f"the {group_name} popover opens")
        raise RuntimeError(f"{group_name} popover did not open")
    return bx


def _enable_stroke_fill(t: T, groups: Sequence[str], opacity_pct: int = 50) -> None:
    bx, _ = open_popover(t, groups, "fill")
    t.click(bx + STROKE_FILL_SWITCH_DX, STROKE_FILL_TOGGLE_Y)
    t.settle(timeout=2, quiet=0.2)
    sx = int(round(bx + STROKE_FILL_SLIDER_X0 + (STROKE_FILL_SLIDER_X1 - STROKE_FILL_SLIDER_X0) * opacity_pct / 100))
    t.click(sx, STROKE_FILL_SLIDER_Y)
    t.settle(timeout=2, quiet=0.2)
    t.key("Escape")
    t.settle(timeout=2, quiet=0.2)
    t.park_pointer()


def _pick_text_color(t: T, groups: Sequence[str], color: str) -> None:
    bx = _open_group_popover(t, groups, "textColor", TEXT_COLOR_X)
    i = COLORS.index(color)
    t.click(bx + SWATCH_DX0["stroke"] + SWATCH_DX * (i % SWATCH_COLS),
            SWATCH_Y0["stroke"] + SWATCH_DY * (i // SWATCH_COLS))
    t.settle(timeout=2, quiet=0.2)
    t.park_pointer()


def _pick_font_size(t: T, groups: Sequence[str], size: int) -> None:
    bx = _open_group_popover(t, groups, "font", FONT_SIZE_X)
    i = FONT_STEPS.index(size)
    t.click(bx + SIZE_DX0 + SIZE_DX * (i % SIZE_COLS), SIZE_Y0 + SIZE_DY * (i // SIZE_COLS))
    t.settle(timeout=2, quiet=0.2)
    t.park_pointer()


def _dark_settings() -> AppSettings:
    return cast(AppSettings, {"themePresetName": "dark", "themeVariant": "forceDark"})


def _fill_alpha(s_fill: str | None) -> int | None:
    if s_fill is None:
        return None
    try:
        return int(s_fill)
    except ValueError:
        return None


# ----------------------------------------------------------------------------------------------------------------
# Pen, Highlighter, Eraser, Laser Pointer
# ----------------------------------------------------------------------------------------------------------------
@scenario("stylebar.pen_controls", "stylebar")
def pen_controls(t: T) -> None:
    """Change Stroke colour, enable Fill toggle + inline Fill Opacity, Width, LineStyle -> draw stroke -> verify saved
    .xopp stroke attributes."""
    t.start()
    t.tool("pen")
    t.check(row_visible(t), "pen shows the style bar")
    pick_swatch(t, PEN_TOOL, "stroke", "red")
    _enable_stroke_fill(t, PEN_TOOL, opacity_pct=50)
    press(t, PEN_TOOL, "width_thick")
    press(t, PEN_TOOL, "dashed")
    t.snap("pen-configured")
    t.draw([(220, 180), (420, 180), (420, 280), (220, 280), (220, 180)], step=5)
    d = saved(t)
    t.check(len(d.strokes) == 1, "one pen stroke saved", str(len(d.strokes)))
    if not d.strokes:
        return
    s = d.strokes[0]
    t.check(s.tool == "pen", "tool is pen", s.tool)
    t.check(s.color.lower() == "#ff0000ff", "stroke colour is red", s.color)
    fill_a = _fill_alpha(s.attrs.get("fill"))
    t.check(fill_a is not None and 100 <= fill_a <= 155, "fill opacity ~50% saved", str(s.attrs.get("fill")))
    t.check(s.width > 2.0, "thick width saved", str(s.width))
    t.check(s.attrs.get("style") == "dash", "dashed line style saved", str(s.attrs.get("style")))
    # Toggle DrawingMode buttons: Spline, Coordinate system, Stroke recognizer, Freehand
    press(t, PEN_TOOL, "draw_spline")
    press(t, PEN_TOOL, "draw_coord")
    press(t, PEN_TOOL, "draw_recognizer")
    t.snap("pen-drawing-mode-recognizer")
    press(t, PEN_TOOL, "draw_default")
    t.draw([(220, 320), (420, 320)], step=5)
    d2 = saved(t)
    t.check(len(d2.strokes) == 2, "returning to Freehand draws a second pen stroke", str(len(d2.strokes)))


@scenario("stylebar.highlighter_controls", "stylebar")
def highlighter_controls(t: T) -> None:
    """Enable Fill toggle + inline Fill Opacity + Width on Highlighter -> draw stroke -> verify saved attributes."""
    t.start()
    t.tool("highlighter")
    t.check(row_visible(t), "highlighter shows the style bar")
    _enable_stroke_fill(t, HIGHLIGHTER_TOOL, opacity_pct=50)
    press(t, HIGHLIGHTER_TOOL, "width_very_thick")
    t.snap("highlighter-configured")
    t.draw([(220, 180), (460, 180), (460, 260), (220, 260), (220, 180)], step=5)
    d = saved(t)
    t.check(len(d.strokes) == 1, "one highlighter stroke saved", str(len(d.strokes)))
    if not d.strokes:
        return
    s = d.strokes[0]
    t.check(s.tool == "highlighter", "tool is highlighter", s.tool)
    fill_a = _fill_alpha(s.attrs.get("fill"))
    t.check(fill_a is not None and 100 <= fill_a <= 155, "fill opacity ~50% saved", str(s.attrs.get("fill")))
    t.check(s.width >= 10.0, "very thick highlighter width saved", str(s.width))


@scenario("stylebar.eraser_controls", "stylebar")
def eraser_controls(t: T) -> None:
    """Switch EraserMode (Standard / Whiteout / Delete stroke) and Width from the style bar and verify behavior."""
    s1: StrokeSpec = {"pts": [(200 + i * 4, 200) for i in range(0, 81)], "color": "#000000ff", "width": 2.0}
    s2: StrokeSpec = {"pts": [(200 + i * 4, 280) for i in range(0, 81)], "color": "#000000ff", "width": 2.0}
    s3: StrokeSpec = {"pts": [(200 + i * 4, 360) for i in range(0, 81)], "color": "#000000ff", "width": 2.0}
    t.start(strokes=[s1, s2, s3])
    t.tool("eraser")
    t.check(row_visible(t), "eraser shows the style bar")
    # Standard: splits s1 into two pieces
    click_group_x(t, ERASER_TOOL, "eraserMode", ERASER_STANDARD_X)
    press(t, ERASER_TOOL, "width_medium")
    t.drag([t.pt(360, 180), t.pt(360, 220)], step=3)
    d = saved(t)
    t.check(len(d.strokes) == 4, "Standard eraser splits s1 into two strokes", f"strokes={len(d.strokes)}")
    # Whiteout: adds an eraser stroke over s2
    click_group_x(t, ERASER_TOOL, "eraserMode", ERASER_WHITEOUT_X)
    t.drag([t.pt(360, 260), t.pt(360, 300)], step=3)
    d = saved(t)
    t.check(any(s.tool == "eraser" for s in d.strokes), "Whiteout eraser adds an eraser stroke",
            str([s.tool for s in d.strokes]))
    # Delete stroke: removes all of s3 in one touch
    click_group_x(t, ERASER_TOOL, "eraserMode", ERASER_DELETE_X)
    t.snap("eraser-delete-mode")
    t.drag([t.pt(360, 340), t.pt(360, 380)], step=3)
    d = saved(t)
    t.check(all(abs(s.bbox[1] - 360) > 5 for s in d.strokes if s.tool == "pen"),
            "Delete stroke eraser removes s3 completely", str([round(s.bbox[1]) for s in d.strokes if s.tool == "pen"]))


@scenario("stylebar.laser_hides_bar", "stylebar")
def laser_hides_bar(t: T) -> None:
    """Laser Pointer hides the contextual style bar; switching back to Pen restores it."""
    t.start()
    t.tool("pen")
    t.check(row_visible(t), "pen shows the style bar")
    t.tool("laser")
    t.check(bool(t.wait_for(lambda: not row_visible(t))), "laser pointer hides the style bar")
    t.tool("pen")
    t.check(bool(t.wait_for(lambda: row_visible(t))), "switching back to pen shows the style bar again")


# ----------------------------------------------------------------------------------------------------------------
# Text pre-toggles, active TextEditor (no focus loss), Shape label live editing, selections & Undo
# ----------------------------------------------------------------------------------------------------------------
@scenario("stylebar.text_pre_toggle_and_live_editor", "stylebar")
def text_pre_toggle_and_live_editor(t: T) -> None:
    """Pre-toggle Bold & Underline on idle Text tool before clicking the page, then toggle B/I/U/S/x²/x₂, font size
    (-/+/preset), text colour, alignment and justify inside an active TextEditor without losing typing focus."""
    t.start()
    t.tool("text")
    t.check(row_visible(t), "idle Text tool shows the style bar")
    # Pre-toggle Bold and Underline BEFORE clicking the page
    click_group_x(t, TEXT_GROUPS, "textStyle", TEXT_BOLD_X)
    click_group_x(t, TEXT_GROUPS, "textStyle", TEXT_UNDERLINE_X)
    relocate(t)
    t.click(*t.pt(220, 160))
    t.settle(timeout=2, quiet=0.2)
    t.type("Pre")
    t.settle(timeout=2, quiet=0.2)
    t.key("Escape")
    t.settle(timeout=2, quiet=0.2)
    d = saved(t)
    t.check(len(d.texts) == 1, "one pre-styled text saved", str(len(d.texts)))
    if d.texts:
        import base64
        pre = d.texts[0]
        styles = pre.attrs.get("styles", "")
        decoded_fonts: list[str] = []
        for run in styles.split(";"):
            parts = run.split(":")
            if len(parts) >= 2 and parts[1] != "-":
                try:
                    decoded_fonts.append(base64.b64decode(parts[1]).decode("utf-8", errors="ignore"))
                except ValueError:
                    pass
        t.check(pre.text == "Pre", "pre-styled text content matches", repr(pre.text))
        t.check("Bold" in pre.font or any("Bold" in f for f in decoded_fonts),
                "pre-toggled Bold persisted in saved .xopp", f"font={pre.font} decoded={decoded_fonts} styles={styles}")
        t.check("u" in styles or "underline" in styles or any(len(r.split(":")) >= 5 and int(r.split(":")[4]) & 1
                                                              for r in styles.split(";") if r),
                "pre-toggled Underline persisted in saved .xopp", f"styles={styles}")

    # Active TextEditor: toggle all formatting controls WITHOUT losing typing focus
    t.tool("text")
    relocate(t)
    t.click(*t.pt(220, 260))
    t.settle(timeout=2, quiet=0.2)
    t.type("A")
    # Toggle Bold, Italic, Underline, Strikethrough, Superscript -> Subscript (mutual exclusion)
    click_group_x(t, EDITOR_GROUPS, "textStyle", TEXT_BOLD_X)
    t.type("B")
    click_group_x(t, EDITOR_GROUPS, "textStyle", TEXT_ITALIC_X)
    t.type("I")
    click_group_x(t, EDITOR_GROUPS, "textStyle", TEXT_UNDERLINE_X)
    t.type("U")
    click_group_x(t, EDITOR_GROUPS, "textStyle", TEXT_STRIKE_X)
    t.type("S")
    click_group_x(t, EDITOR_GROUPS, "textStyle", TEXT_SUPER_X)
    t.type("2")
    click_group_x(t, EDITOR_GROUPS, "textStyle", TEXT_SUB_X)
    t.park_pointer()
    t.type("3")
    # Font size +/- and preset
    click_group_x(t, EDITOR_GROUPS, "font", FONT_SIZE_INC_X)
    click_group_x(t, EDITOR_GROUPS, "font", FONT_SIZE_DEC_X)
    _pick_font_size(t, EDITOR_GROUPS, 16)
    # Text colour
    _pick_text_color(t, EDITOR_GROUPS, "red")
    # Alignment & Justify are mutually exclusive: Justify lights only Justify, Center clears Justify
    click_group_x(t, EDITOR_GROUPS, "textAlign", ALIGN_CENTER_X)
    click_group_x(t, EDITOR_GROUPS, "textAlign", ALIGN_RIGHT_X)
    click_group_x(t, EDITOR_GROUPS, "textAlign", ALIGN_LEFT_X)
    click_group_x(t, EDITOR_GROUPS, "textAlign", ALIGN_JUSTIFY_X)
    t.type("Z")
    t.snap("active-editor-formatted")
    seps = _sep(t, EDITOR_GROUPS)
    base = seps[EDITOR_GROUPS.index("textAlign") - 1]
    # Verify only Justify (not Left) appears highlighted in the 4-button align group
    def _btn_luma(dx: int) -> float:
        return float(region(t.frame(), base + dx - 10, ROW_Y - 10, base + dx + 10, ROW_Y + 10).mean())
    t.check(_btn_luma(ALIGN_JUSTIFY_X) < _btn_luma(ALIGN_LEFT_X) - 5.0,
            "only Justify is active (Left is inactive) when justified",
            f"left={_btn_luma(ALIGN_LEFT_X):.1f} justify={_btn_luma(ALIGN_JUSTIFY_X):.1f}")
    # Clicking Center exits Justify
    click_group_x(t, EDITOR_GROUPS, "textAlign", ALIGN_CENTER_X)
    t.check(_btn_luma(ALIGN_CENTER_X) < _btn_luma(ALIGN_JUSTIFY_X) - 5.0,
            "clicking Center activates Center and clears Justify",
            f"center={_btn_luma(ALIGN_CENTER_X):.1f} justify={_btn_luma(ALIGN_JUSTIFY_X):.1f}")
    # Re-enable Justify for the saved-file check below
    click_group_x(t, EDITOR_GROUPS, "textAlign", ALIGN_JUSTIFY_X)
    t.key("Escape")
    t.settle(timeout=2, quiet=0.2)
    d2 = saved(t)
    t.check(len(d2.texts) == 2, "two text elements saved", str(len(d2.texts)))
    if len(d2.texts) == 2:
        live = d2.texts[1]
        t.check(live.text == "ABIUS23Z", "all characters landed in the same TextEditor without focus loss",
                repr(live.text))
        t.check(live.color.lower() == "#ff0000ff" or "ff0000" in live.attrs.get("styles", "").lower(),
                "text colour red saved", f"color={live.color} styles={live.attrs.get('styles', '')}")
        t.check(live.attrs.get("justify") in ("1", "true"), "justify saved", str(live.attrs))


@scenario("stylebar.shape_label_live_editing", "stylebar")
def shape_label_live_editing(t: T) -> None:
    """Double-clicking a shape switches the style bar to live text formatting controls."""
    t.start()
    t.key("r")
    relocate(t)
    t.draw([(260, 180), (460, 280)], step=5)
    t.tool("select")
    relocate(t)
    t.click(*t.pt(360, 230), count=2)
    t.settle(timeout=2, quiet=0.25)
    t.check(row_visible(t), "label editor shows the style bar")
    t.check(len(separators(t.frame())) == len(EDITOR_GROUPS) - 1,
            "label editor switches to Font/TextStyle/TextColor/TextAlign/Link groups", str(separators(t.frame())))
    t.type("Box")
    click_group_x(t, EDITOR_GROUPS, "textStyle", TEXT_BOLD_X)
    _pick_text_color(t, EDITOR_GROUPS, "red")
    t.type("!")
    t.snap("shape-label-live")
    t.key("Escape")
    t.settle(timeout=2, quiet=0.2)
    d = saved(t)
    t.check(len(d.shapes) == 1, "one shape saved", str(len(d.shapes)))
    if d.shapes:
        sh = d.shapes[0]
        t.check(sh.label == "Box!", "label kept typing focus across style bar edits", repr(sh.label))
        t.check("ff0000" in sh.label_attrs.get("color", "").lower()
                or "ff0000" in sh.label_attrs.get("styles", "").lower(),
                "label colour red saved", str(sh.label_attrs))


@scenario("stylebar.selection_stroke_and_text_undo", "stylebar")
def selection_stroke_and_text_undo(t: T) -> None:
    """Styling a selected stroke or text box via the style bar supports single-step Ctrl+Z undo."""
    t.start()
    # Draw a pen stroke and a text box
    t.tool("pen")
    t.draw([(200, 140), (360, 140)], step=5)
    t.tool("text")
    relocate(t)
    t.click(*t.pt(220, 240))
    t.settle(timeout=2, quiet=0.2)
    t.type("UndoMe")
    t.key("Escape")
    t.settle(timeout=2, quiet=0.2)
    before = saved(t)
    if len(before.strokes) != 1 or len(before.texts) != 1:
        t.check(False, "setup created 1 stroke and 1 text", f"strokes={len(before.strokes)} texts={len(before.texts)}")
        return
    orig_stroke_color = before.strokes[0].color
    orig_text_color = before.texts[0].color

    # Select stroke and change colour -> single Ctrl+Z restores it
    t.tool("select")
    relocate(t)
    click_ink(t, 280, 140)
    t.check(len(separators(t.frame())) == len(STROKE_SELECTED) - 1,
            "selected stroke shows Stroke/Fill/Width/LineStyle/Order", str(separators(t.frame())))
    pick_swatch(t, STROKE_SELECTED, "stroke", "red")
    after_s = saved(t)
    t.check(after_s.strokes[0].color.lower() == "#ff0000ff", "selected stroke turns red", after_s.strokes[0].color)
    undone_s = undo(t)
    t.check(undone_s.strokes[0].color.lower() == orig_stroke_color.lower(),
            "one Ctrl+Z restores stroke colour", f"{after_s.strokes[0].color} -> {undone_s.strokes[0].color}")

    # Select text box and change colour -> single Ctrl+Z restores it
    t.tool("select")
    relocate(t)
    t.click(*t.pt(240, 244))
    t.settle(timeout=2, quiet=0.2)
    t.check(len(separators(t.frame())) == len(TEXT_SELECTED) - 1,
            "selected text box shows Font/TextStyle/TextColor/TextAlign/Order", str(separators(t.frame())))
    _pick_text_color(t, TEXT_SELECTED, "red")
    after_t = saved(t)
    t.check(after_t.texts[0].color.lower() == "#ff0000ff", "selected text box turns red", after_t.texts[0].color)
    undone_t = undo(t)
    t.check(undone_t.texts[0].color.lower() == orig_text_color.lower(),
            "one Ctrl+Z restores text box colour", f"{after_t.texts[0].color} -> {undone_t.texts[0].color}")


YELLOW_ON_WHITE = (255, 239, 178)
GREEN_ON_WHITE = (197, 244, 204)


def _marked(t: T, rgb: tuple[int, int, int]) -> int:
    """Pixels of the page in the color of a preset at half opacity on white."""
    x0, y0, x1, y1 = t.page()
    return count_color(region(t.frame(), x0, y0, x1, y1), rgb, 6)


def _highlights(t: T, index: int = 0) -> list[tuple[int, int, int]]:
    """(start, end, ARGB) of the highlight records of a saved text."""
    styles = saved(t).texts[index].attrs.get("styles", "")
    return [(int(a), int(b), int(c)) for a, b, c in re.findall(r"(?:^|;)h(\d+)-(\d+):(\d+)", styles)]


@scenario("stylebar.text_highlight", "stylebar")
def text_highlight(t: T) -> None:
    """Highlight words with the key, the style bar and its presets, while editing and on a selected text; undo, a new
    start of the app and the PDF keep it."""
    yellow, green = 0x80FFE066, 0x808CE99A
    t.start()
    t.tool("text")
    relocate(t)
    t.click(*t.pt(220, 160))
    t.settle(timeout=2, quiet=0.2)
    t.type("plain word")
    t.key("Left", ["ctrl", "shift"])                         # select "word"
    t.combo("ctrl+shift+h")
    t.settle(timeout=2, quiet=0.2)
    t.key("End")                                             # drop the selection
    t.park_pointer()
    t.check(_marked(t, YELLOW_ON_WHITE) > 200, "Ctrl+Shift+H marks the selected word yellow",
            str(_marked(t, YELLOW_ON_WHITE)))
    t.snap("word")
    click_group_x(t, EDITOR_GROUPS, "textColor", HIGHLIGHT_X)  # off: the next words are plain
    t.type(" then ")
    arrow = _open_group_popover(t, EDITOR_GROUPS, "textColor", HIGHLIGHT_ARROW_X)
    t.park_pointer()
    t.snap("colors")
    t.click(arrow + HIGHLIGHT_PRESET_X0 + HIGHLIGHT_PRESET_DX, HIGHLIGHT_PRESET_Y)
    t.settle(timeout=2, quiet=0.2)
    t.park_pointer()
    t.type("green")
    t.settle(timeout=2, quiet=0.2)
    t.check(_marked(t, GREEN_ON_WHITE) > 200, "the green preset marks what is typed next",
            str(_marked(t, GREEN_ON_WHITE)))
    t.snap("editing")
    t.key("Escape")
    t.settle(timeout=2, quiet=0.2)
    d = saved(t)
    t.check([x.text for x in d.texts] == ["plain word then green"], "the keys went into the text",
            str([x.text for x in d.texts]))
    if len(d.texts) != 1:
        return
    t.check(_highlights(t) == [(6, 10, yellow), (16, 21, green)], "both highlights are saved", str(_highlights(t)))
    t.check(_marked(t, YELLOW_ON_WHITE) > 200 and _marked(t, GREEN_ON_WHITE) > 200, "the finished text shows them")
    t.snap("finished")

    # The selected text: one click highlights all of it in the color used last, "None" removes it
    def select() -> None:
        t.tool("select")                                     # saving drops the selection
        relocate(t)
        t.click(*t.pt(230, 166))
        t.settle(timeout=2, quiet=0.2)
        t.park_pointer()

    select()
    t.snap("mixed")
    click_group_x(t, TEXT_SELECTED, "textColor", HIGHLIGHT_X)
    t.snap("selected")
    t.check(_highlights(t) == [(0, 21, green)], "one click highlights the selected text", str(_highlights(t)))
    select()
    arrow = _open_group_popover(t, TEXT_SELECTED, "textColor", HIGHLIGHT_ARROW_X)
    t.click(arrow + HIGHLIGHT_NONE_X, HIGHLIGHT_NONE_Y)
    t.settle(timeout=2, quiet=0.2)
    t.check(_highlights(t) == [], "None removes it", str(_highlights(t)))
    undo(t)
    undo(t)
    t.check(_highlights(t) == [(6, 10, yellow), (16, 21, green)], "two undo steps bring both back",
            str(_highlights(t)))

    # The PDF: marked, and its text is still text
    source = Path(saved(t).path)
    pdf = t.work / "highlight.pdf"
    code, out = run(t, str(source), "-p", str(pdf))
    t.check(code == 0, "the PDF export succeeds", out)
    text = subprocess.run(["pdftotext", str(pdf), "-"], capture_output=True, text=True, check=True).stdout
    t.check("plain word then green" in text, "the exported PDF has the text", repr(text[:80]))

    t.kill_app()
    t.launch(source)
    t.park_pointer()
    relocate(t)
    t.check(_marked(t, YELLOW_ON_WHITE) > 200 and _marked(t, GREEN_ON_WHITE) > 200, "the reopened file shows them")


# ----------------------------------------------------------------------------------------------------------------
# Gallery snapshots (light, dark, narrow overflow) for Pen, Highlighter, Eraser, Text (active editor), and Shape
# ----------------------------------------------------------------------------------------------------------------
def _side_palette_chroma_pixels(img: Frame) -> int:
    strip = img[180:540, 10:50].astype(np.int16)
    chroma = strip.max(axis=2) - strip.min(axis=2)
    return int((chroma > 80).sum())


@scenario("stylebar.gallery_light_dark_narrow", "stylebar")
def gallery_light_dark_narrow(t: T) -> None:
    """Capture clean light, dark, and narrow overflow (⋯) screenshots for Pen, Highlighter, Eraser, Text (active
    editor), and Shape."""
    for dark in (False, True):
        mode = "dark" if dark else "light"
        t.start(settings=_dark_settings() if dark else None)
        # Pen & Pen Fill popover (off + on)
        t.tool("pen")
        t.check(row_visible(t), f"{mode}: pen shows style bar")
        t.park_pointer()
        wide_frame = t.frame()
        t.snap(f"{mode}-pen", wide_frame)
        wide_chroma = _side_palette_chroma_pixels(wide_frame)
        t.check(wide_chroma > 50, f"{mode}: side color palette visible at wide width", str(wide_chroma))
        bx, _ = open_popover(t, PEN_TOOL, "fill")
        t.park_pointer()
        t.snap(f"{mode}-pen-fill-popover-off")
        t.click(bx + STROKE_FILL_SWITCH_DX, STROKE_FILL_TOGGLE_Y)
        t.settle(timeout=2, quiet=0.25)
        t.park_pointer()
        t.snap(f"{mode}-pen-fill-popover-on")
        t.click(bx + STROKE_FILL_SWITCH_DX, STROKE_FILL_TOGGLE_Y)
        t.settle(timeout=2, quiet=0.2)
        t.key("Escape")
        t.settle(timeout=2, quiet=0.2)
        # Highlighter
        t.tool("highlighter")
        t.check(row_visible(t), f"{mode}: highlighter shows style bar")
        t.park_pointer()
        t.snap(f"{mode}-highlighter")
        # Eraser
        t.tool("eraser")
        t.check(row_visible(t), f"{mode}: eraser shows style bar")
        t.park_pointer()
        t.snap(f"{mode}-eraser")
        # Text (active TextEditor)
        t.tool("text")
        relocate(t)
        t.click(*t.pt(220, 200))
        t.settle(timeout=2, quiet=0.2)
        t.type("Hello StyleBar")
        t.settle(timeout=2, quiet=0.2)
        t.park_pointer()
        t.check(row_visible(t), f"{mode}: active TextEditor shows style bar")
        t.snap(f"{mode}-text-editor")
        t.key("Escape")
        t.settle(timeout=2, quiet=0.2)
        # Shape tool + selected closed rectangle with Stroke, Fill, and Opacity popovers
        t.key("r")
        relocate(t)
        t.check(row_visible(t), f"{mode}: shape tool shows style bar")
        t.park_pointer()
        t.snap(f"{mode}-shape")
        draw_shape(t, "r", RECT_PTS)
        select_object(t, 400, 200)
        t.check(row_visible(t), f"{mode}: selected rectangle shows style bar")
        t.park_pointer()
        t.snap(f"{mode}-shape-selected")
        open_popover(t, CLOSED, "stroke")
        t.park_pointer()
        t.snap(f"{mode}-shape-stroke-popover")
        t.key("Escape")
        t.settle(timeout=2, quiet=0.2)
        open_popover(t, CLOSED, "fill")
        t.park_pointer()
        t.snap(f"{mode}-shape-fill-popover")
        t.key("Escape")
        t.settle(timeout=2, quiet=0.2)
        open_popover(t, CLOSED, "opacity")
        t.park_pointer()
        t.snap(f"{mode}-shape-opacity-popover")
        t.key("Escape")
        t.settle(timeout=2, quiet=0.2)

        # Narrow overflow snapshots (480px shows ⋯ menu for Pen, TextEditor, and Shape)
        t.set_output_size(480)
        relocate(t)
        t.tool("pen")
        t.park_pointer()
        narrow_frame = t.frame()
        t.snap(f"{mode}-pen-narrow", narrow_frame)
        narrow_chroma = _side_palette_chroma_pixels(narrow_frame)
        t.check(narrow_chroma == 0, f"{mode}: side color palette hidden at 480px", str(narrow_chroma))
        more = more_dots_x(t)
        band = (max(0, more - 30), 104, min(t.frame().shape[1], more + 30), 116)
        before = region(t.frame(), *band).copy()
        t.click(more, ROW_Y)
        opened = t.wait_for(lambda: frame_diff(before, region(t.frame(), *band)) > 300, 5, what="more menu")
        t.check(opened, f"{mode}: pen narrow '⋯' menu opens", f"more={more}")
        t.settle(timeout=2, quiet=0.3)
        t.park_pointer()
        t.snap(f"{mode}-pen-narrow-menu")
        t.key("Escape")
        t.settle(timeout=2, quiet=0.2)

        t.tool("highlighter")
        t.park_pointer()
        t.snap(f"{mode}-highlighter-narrow")

        t.tool("eraser")
        t.park_pointer()
        t.snap(f"{mode}-eraser-narrow")

        t.tool("text")
        relocate(t)
        t.click(*t.pt(120, 180))
        t.settle(timeout=2, quiet=0.2)
        t.type("Narrow")
        t.settle(timeout=2, quiet=0.2)
        t.park_pointer()
        t.snap(f"{mode}-text-editor-narrow")
        more = more_dots_x(t)
        band = (max(0, more - 30), 104, min(t.frame().shape[1], more + 30), 116)
        before = region(t.frame(), *band).copy()
        t.click(more, ROW_Y)
        opened = t.wait_for(lambda: frame_diff(before, region(t.frame(), *band)) > 300, 5, what="more menu")
        t.check(opened, f"{mode}: text editor narrow '⋯' menu opens", f"more={more}")
        t.settle(timeout=2, quiet=0.3)
        t.park_pointer()
        t.snap(f"{mode}-text-editor-narrow-menu")
        t.key("Escape")
        t.key("Escape")
        t.settle(timeout=2, quiet=0.2)

        t.key("r")
        relocate(t)
        t.park_pointer()
        t.snap(f"{mode}-shape-narrow")

        t.kill_app()
        t.set_output_size(1280)


@scenario("stylebar.undo_with_popover_open", "stylebar")
def undo_with_popover_open(t: T) -> None:
    """Undo and redo work while a popover of the style bar is open, and the popover stays."""
    t.start()
    t.tool("pen")
    t.draw([(200, 140), (360, 140)], step=5)
    t.draw([(200, 240), (360, 240)], step=5)
    relocate(t)
    open_popover(t, PEN_TOOL, "fill")
    open_band = region(t.frame(), 0, 104, 1280, 116).copy()
    t.combo("ctrl+z")
    t.combo("ctrl+z")
    t.combo("ctrl+y")
    t.combo("ctrl+z")
    t.combo("ctrl+shift+z")
    t.settle(timeout=2, quiet=0.25)
    t.snap("after-undo-redo")
    t.check(frame_diff(open_band, region(t.frame(), 0, 104, 1280, 116)) < 300, "the popover is still open")
    t.key("Escape")
    t.settle(timeout=2, quiet=0.25)
    n = len(saved(t).strokes)
    t.check(n == 1, "undo and both kinds of redo went through", f"strokes={n}")


@scenario("stylebar.undo_of_a_selected_shape_with_popover_open", "stylebar")
def undo_of_a_selected_shape_with_popover_open(t: T) -> None:
    """What was picked in the popover for the selected shape is undone and redone there, one step per key."""
    t.start()
    draw_shape(t, "r", RECT_PTS)
    select_object(t, 400, 200)

    def inside() -> Frame:
        x, y = t.pt(480, 285)                   # not under the popover
        return region(t.frame(), x - 8, y - 8, x + 8, y + 8).copy()

    def same(a: Frame, b: Frame) -> bool:
        return frame_diff(a, b) < 20

    empty = inside()
    bx, _ = open_popover(t, CLOSED, "fill")
    band = region(t.frame(), bx - 60, 104, bx + 60, 116).copy()

    def pick(color: str) -> Frame:
        i = COLORS.index(color)
        t.click(bx + SWATCH_DX0["fill"] + SWATCH_DX * (i % SWATCH_COLS),
                SWATCH_Y0["fill"] + SWATCH_DY * (i // SWATCH_COLS))
        t.settle(timeout=2, quiet=0.25)
        return inside()

    blue = pick("blue")
    red = pick("red")
    t.check(not same(empty, blue) and not same(blue, red), "both colours are seen")
    for key, expected, what in (("ctrl+z", blue, "undo: blue"), ("ctrl+z", empty, "undo: no fill"),
                                ("ctrl+y", blue, "redo: blue"), ("ctrl+y", red, "redo: red"),
                                ("ctrl+z", blue, "undo: blue again")):
        t.combo(key)
        t.settle(timeout=2, quiet=0.25)
        t.check(same(inside(), expected), what)
        t.check(frame_diff(band, region(t.frame(), bx - 60, 104, bx + 60, 116)) < 100, "the popover is still open")
    t.snap("undone")
    t.key("Escape")
    t.settle(timeout=2, quiet=0.25)
    t.check(len(separators(t.frame())) == len(CLOSED) - 1, "Escape closes the popover, the shape stays selected")

    # Undo takes the shape itself away: the popover has nothing to show any more
    open_popover(t, CLOSED, "fill")
    t.combo("ctrl+z")
    t.combo("ctrl+z")
    t.settle(timeout=2, quiet=0.25)
    t.snap("gone")
    t.check(t.alive() and frame_diff(band, region(t.frame(), bx - 60, 104, bx + 60, 116)) > 100,
            "the popover closes with the shape")
    t.combo("ctrl+y")                           # the keys are the window's again
    d = saved(t)
    t.check(len(d.shapes) == 1, "redo brings the shape back", str(len(d.shapes)))
