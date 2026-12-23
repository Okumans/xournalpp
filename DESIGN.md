---
name: Xournal++ (keyboard-first fork)
description: A notebook and PDF annotator in stock Adwaita, where the canvas owns the window and the chrome reports state.
colors:
  accent: "#3584e4"
  accent-text: "#0461be"
  window-bg: "#fafafb"
  view-bg: "#ffffff"
  window-fg: "rgb(0 0 6 / 80%)"
typography:
  title:
    fontFamily: "system-ui"
    fontSize: "1em"
    fontWeight: 700
  heading:
    fontFamily: "system-ui"
    fontSize: "1em"
    fontWeight: 700
  body:
    fontFamily: "system-ui"
    fontSize: "1em"
    fontWeight: 400
  caption:
    fontFamily: "system-ui"
    fontSize: "0.82em"
    fontWeight: 400
    fontFeature: "\"tnum\" 1"
  keycap:
    fontFamily: "system-ui"
    fontSize: "0.85em"
    fontWeight: 400
    fontFeature: "\"tnum\""
rounded:
  keycap: "5px"
  popover: "12px"
spacing:
  xxs: "3px"
  xs: "4px"
  sm: "6px"
  md: "8px"
  lg: "12px"
  xl: "18px"
components:
  keycap:
    typography: "{typography.keycap}"
    rounded: "{rounded.keycap}"
    padding: "1px 6px"
  tool-button-checked:
    textColor: "{colors.accent-text}"
  status-line:
    typography: "{typography.caption}"
    height: "28px"
    padding: "0 6px 0 10px"
  status-line-button:
    typography: "{typography.caption}"
    height: "24px"
    padding: "0 6px"
  command-palette:
    rounded: "{rounded.popover}"
    width: "520px"
  shortcut-sheet:
    rounded: "{rounded.popover}"
    width: "860px"
---

# Design System: Xournal++ (keyboard-first fork)

<!-- impeccable:design-map -->
Name: Xournal++ (keyboard-first fork)
Colors: primary: accent #3584e4; neutral: window-bg #fafafb; primary: accent-text #0461be; neutral: view-bg #ffffff; neutral: window-fg rgb(0 0 6 / 80%)
Fonts: system-ui (title, heading, body, caption, keycap)
Spacing: xxs 3px, xs 4px, sm 6px, md 8px, lg 12px, xl 18px
Radius: keycap 5px, popover 12px
North Star: "The Quiet Instrument Panel"
Rules:
- The One Signal Rule. The accent marks what is checked, and only that.
- The Ink Is Content Rule. The ten swatches in the tool strip are the user's palette (document ink, loaded from the palette file), never chrome tokens.
- The Tabular Status Rule. Every number in the status line (page, zoom) uses tabular figures so the line never jitters as values change.
- The Borrowed Depth Rule. Do not add shadows to main-window chrome.
- The theme preset Color rule. Presets are shown as pictures of the app (`ThemePreview`) whose colors all come from the preset; around them only the chosen card carries the accent (ring and check mark). No separate swatch strips.
Don't:
- Don't use the accent for anything but the checked state (no accent text, links, badges or headers in the main chrome).
- Don't add text labels to the tool strip; names belong in tooltips, the palette and the sheet.
- Don't add a second always-visible toolbar row or put controls in the status line beyond page, layer and zoom.
- Don't add shadows or custom surfaces to the header bar, tool strip or status line.
- Don't mix icon sets: one tool icon set at a time (color by default, Lucide monochrome optional); window controls stay symbolic.
Do:
- Do reference Adwaita named colors (`@accent_bg_color`, `@accent_color`, `--window-fg-color`) instead of hex values, so dark mode and the user's accent apply.
- Do use Adwaita style classes (`caption`, `dim-label`, `heading`, `flat`, `navigation-sidebar`) for hierarchy and state before writing CSS.
- Do show a shortcut as key caps wherever it is listed (palette rows, shortcut sheet).
- Do use tabular figures for any changing number in the chrome.
- Do give every new action a name in the command palette, and put its accelerator in its tooltip ("Undo (Ctrl+Z)").
Full: .impeccable/design-full.md (read a section when you need its detail)
