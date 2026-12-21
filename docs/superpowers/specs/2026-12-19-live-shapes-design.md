# Live shapes: Excalidraw-style shapes, labels, connectors and curves

Status: approved 2026-12-19 · 2026-12-19 · fork `Okumans/xournalpp`, integration branch `feat/excalidraw-shapes` (cut from `dev`; merged to `dev` when all phases are done)

## Intent

Today a rectangle, ellipse or arrow drawn in Xournal++ stops being a shape the
moment the pen lifts: the shape handlers (`src/core/control/tools/RectangleHandler.cpp`,
`EllipseHandler.cpp`, `ArrowHandler.cpp`, …) build a point list and store it as a
plain `Stroke`. There is no record that it was a rectangle.

The owner wants shapes that stay shapes, like Excalidraw: type a label inside a
box, drag an arrow's ends, have an arrow stick to the box it points at and
follow it when the box moves, bend lines into curves, and restyle any of this
from a contextual toolbar. It is a redesign of the shape tools, for diagramming
inside notes. Compatibility with stock Xournal++ is explicitly **not** a
priority ("do the best way, don't preserve legacy stuff that much").

## Goals

1. A shape drawn with the shape tools remains an editable object, saved as such
   in `.xopp`.
2. Double-click a closed shape (rectangle, diamond, ellipse) or a line/arrow
   to type a label in it, with the **select tool**.
3. With the select tool, drag a line/arrow's start or end point.
4. Arrow and line ends attach ("bind") to a shape when dropped near it, both
   while drawing and while editing; moving/resizing/rotating the shape drags
   the attached end along.
5. Lines and arrows can be bent into curves with multiple bend points.
6. A contextual style row under the top toolbar edits the selected shapes (or
   the defaults for the next shape).
7. An export that writes an old-style `.xopp` with shapes flattened to strokes
   and text, for people on stock Xournal++.

## Non-goals

- Keeping new files readable by stock Xournal++ or older builds of this fork.
  No plain-stroke fallback is stored alongside shapes (owner decision).
- Converting shapes already in old files (they are plain strokes) into live
  shapes.
- Binding to anything other than live shapes (strokes, text boxes, images,
  LaTeX are not binding targets).
- Excalidraw's hand-drawn "rough" look, grouping, frames, free text that binds
  to arbitrary elements.
- Changing the coordinate-system tool or the existing spline tool.

## Anti-goals (would make this a failure even if it technically works)

- Breaking the quick-drawing workflow: drawing five boxes in a row with the
  Shape tool must take five drags, with no tool switching in between; the
  pen must behave exactly as a pen.
- Shapes silently decaying into plain strokes (e.g. the partial eraser cutting
  a rectangle in half and leaving a stroke behind).
- Labels drifting away from their shape, or bound arrow ends detaching
  without the user doing anything.
- A style row that makes the page jump around every time a selection changes.

## Decisions made with the owner

| Topic | Decision |
|---|---|
| File format | Shapes are a real object type in `.xopp`; no fallback. Format version bumps. |
| Legacy | A separate export, "Xournal++ legacy (.xopp, shapes as strokes)", in File → Export, next to PDF/PNG. Labels become normal text boxes. |
| Old shapes | Strokes in existing files stay strokes. |
| Shape recogniser | Its rectangle / circle-ellipse / line / arrow results become live shapes. |
| After drawing | Stay on the tool (Xournal behaviour). Editing ends/points needs the select tool. |
| Double-click to type | **Select tool only.** Double-clicking anywhere inside a closed shape (or near a line/arrow) opens its label. With the pen, shape tools, text tool etc. a double-tap does what it does today (the pen draws two dots). |
| Shape set | Rectangle, ellipse, **new diamond**, line, arrow, double arrow. |
| Labels | Centred, wrap at the shape's inner width; lines/arrows carry a label at their midpoint. |
| Binding | Attached end sits on the target's outline, aimed at the target's centre. Target highlights in the accent colour while hovering. Ctrl while dragging suppresses binding. Deleting the target releases the end where it was. |
| Curves | Excalidraw style: midpoint handle on each segment; dragging it inserts a bend point; "curved / sharp" option in the style row. |
| Elbow arrows | Optional phase 6, only after everything else is done. |
| Style UI | Option C1 + C2 from the mockups: a second row under the header bar; when it doesn't fit, lower-priority groups collapse into a "⋯" popover. The floating vertical bar is not built. |
| Undo | Every edit is undoable: moving an end, binding/unbinding, label changes, style changes. |
| Approach | A: a new element type (below). |
| Tool | Shapes become their own **Shape tool** with its own settings, no longer a pen/highlighter drawing mode (see §5). |
| Click tolerance | A click hits a shape within 6 screen pixels of its stroke (constant on screen, whatever the zoom). Shapes only: strokes, text and images keep the classic 0.5 pt radius, because a wider one next to a highlighter stroke would make it hard to start a PDF text selection there. |
| Header size button | The header shows one stroke width button (the dot of the current size); the five sizes open on demand in its popover instead of taking five header slots. |

## Approaches considered

- **A. New `Shape` element type (chosen).** A fifth element kind next to
  stroke, text, image, TeX image (and link). It stores what the shape *is*
  and derives its drawing from that. Every place that switches on element type
  (~14 for strokes, ~15 for text) gains a shape case. Clean base for binding,
  curves, labels and elbow arrows.
- **B. Stroke + hidden shape description.** Cheapest start; all stroke code
  keeps working. But labels would be separate synced text boxes, the partial
  eraser and every stroke-editing feature can silently strip the description,
  and each later phase gets messier. Rejected.
- **C. Shape = group of existing elements + link table.** Needs grouping that
  does not exist anywhere in selection/undo/clipboard; combines the costs of
  A and B. Rejected.

## Design

### 1. Model: `Shape` element

New `src/core/model/Shape.{h,cpp}`, `ElementType::ELEMENT_SHAPE`.

```
enum class ShapeKind { Rectangle, Diamond, Ellipse, Line, Arrow };
```
(Double arrow = `Arrow` with a start head. "Line" vs "Arrow" differ only in
default heads, but the kind is kept so the tool and legacy export know what it
was.)

State:

- **Identity:** `ShapeId id` — a 64-bit value unique within the document.
  Needed because nothing in the model has a persistent ID today, and bindings
  must survive save/load and undo. *Phase 4:* no document-wide index; binding
  targets are on the arrow's own layer, so a lookup scans that layer.
  Every operation that duplicates shapes assigns fresh ids and remaps bindings
  among the copied shapes: clipboard paste, duplicate page/layer, copy to
  another page, insert pages from another document. Undo/redo restores the
  original ids. *(My call.)*
- **Closed shapes (Rectangle, Diamond, Ellipse):** a local box (width,
  height) plus a position and a rotation angle (placed through the element's
  existing 2D transform, `Element` positions via a matrix since commit
  `1561b7bbb`). The transform is kept to translation + rotation only: resizing,
  including a non-uniform resize of a rotated shape, changes width/height in
  the shape's own rotated frame and never skews. Label font size is never
  scaled by resizing; the label only re-wraps. *(Builder-check answer, my
  call.)*
- **Linear shapes (Line, Arrow):** `std::vector<Point> points` (≥ 2, page
  coordinates), `PathMode { Sharp, Curved }` (and later `Elbow`), and two
  optional bindings `startBinding`, `endBinding`, each `{ ShapeId target }`.
- **Audio:** like `Stroke`, `Shape` derives from `AudioContent` so shapes
  drawn while recording keep click-to-play. *(My call: avoids a regression for
  rectangles/lines that today are audio-linked strokes.)*
- **Style:** colour, width, `LineStyle` (reuse
  `src/core/model/LineStyle.h`), fill (none, or its **own** colour + opacity,
  independent of the stroke colour as in Excalidraw; shapes made by the pen's
  shape recogniser take the stroke colour at the pen's fill opacity), corners
  `{Sharp, Round}` (rectangle/diamond), heads `start/end ∈ {None, Arrow,
  Triangle, Dot, Bar}` (linear), opacity.
- **Label (optional):** UTF-8 text, font (defaults to the text tool's font),
  size, alignment, colour.

Derived (cached, rebuilt when state changes):

- **Outline geometry:** a flattened path for the outline (+ heads) and fill
  region. Curves use a Catmull-Rom spline through the points, converted to
  cubic Béziers for drawing and flattened for hit-testing.
- **Label layout:** a Pango layout wrapped to the shape's inner width
  (closed shapes, with padding) or a max width (linear shapes, at the path's
  arc-length midpoint).

When a closed shape's label needs more height than the box, the box grows
vertically to fit (Excalidraw behaviour) — *builder's call on exact padding.*

### 2. Rendering

New `src/core/view/ShapeView.{h,cpp}`, dispatched from `ElementView`.
Draws the cached outline with the same stroke conventions as `StrokeView`
(caps, line style dashes, fill) and the label with the
same Pango path as `TextView`, so on-screen, PDF and PNG export match.
*Builder's call* whether to build a transient `Stroke`/`Text` and delegate to
their views, or to draw the cached Cairo path directly — the requirement is
visual parity with strokes/text and correct PDF export (labels as real text in
the PDF).

### 3. File format

- Bump `DEV_FILE_FORMAT_VERSION` (CMakeLists.txt) 6 → 7. Older builds already
  warn "file format version newer than supported" (`Control.cpp`).
- New tag inside `<layer>`, e.g.
  `<shape id="…" kind="rectangle" color="#…ff" width="…" style="…" fill="…"
  corners="round" transform="…" w="…" h="…">` with child `<points>` for linear
  shapes, binding attributes `start="<id>" end="<id>"`, and an optional
  `<label font="…" size="…" align="…" color="…">text</label>`.
  *Builder's call on exact attribute names*, following `XmlTags.h` /
  `XmlAttrs.h` conventions; round-trip must be lossless.
- Loading resolves bindings after the whole layer is parsed; a binding to a
  missing id is dropped (end keeps its stored position).

### 4. Legacy export

New format in the export dialog (File → Export): a `.xopp` written by
`SaveHandler` in a legacy mode (the same pattern as the existing
`XojExportHandler` subclass, which writes the old Xournal `.xoj`, but this one
is a real `.xopp`). It writes format version 6 and replaces every `Shape`
with its outline as one or more `Stroke`s and its label as a `Text` element at
the label's position. Fill: strokes can only fill in their own colour, so a
filled shape becomes a filled closed stroke in the fill colour at the fill
opacity (no outline width) plus an unfilled outline stroke in the stroke
colour. Everything else is written unchanged. *(Builder-check answer, my
call.)*

### 5. Tools and creation: a real Shape tool

Today shapes are not a tool: the `DRAW` toolbar item
(`DrawingTypeComboToolButton`) is a modifier of the pen/highlighter
(`DrawingType` in `src/core/control/ToolEnums.h`), and a shape inherits the
pen's colour, width and fill. That changes (owner decision, option A):

- **New tool** `TOOL_SHAPE` with its own capabilities and its own persisted
  settings: colour, width, line style, fill colour + opacity, corners, heads,
  path mode, label size, and the current **shape kind** (rectangle, diamond,
  ellipse, line, arrow, double arrow). It behaves like any other tool in
  `ToolHandler`: picking a palette colour or a size while it is active changes
  the Shape tool's settings and leaves the pen untouched.
- **Toolbar:** a new `SHAPE` toolbar item, a tool button with a ⌄ popover to
  pick the kind; the button shows the current kind's icon (same pattern as the
  eraser's combo). It replaces `DRAW` in the default toolbar layouts
  (`toolbar.ini`: Keyboard, Keyboard (more tools)). Each kind is also its own
  toolbar item (`SHAPE_RECTANGLE`, `SHAPE_DIAMOND`, …) so a customised toolbar
  can show them side by side, Excalidraw-style.
- **What stays on the pen:** `DRAW` keeps only the pen modes that are about
  drawing with the pen: default, spline, coordinate system, shape recogniser.
  The pen/highlighter lose the rectangle / ellipse / arrow / double-arrow /
  line drawing types (`TOOL_CAP_RECTANGLE`, `TOOL_CAP_ELLIPSE`, … removed from
  pen and highlighter; the ruler line becomes the Shape tool's "line").
- **Shortcuts:** the existing actions `TOOL_DRAW_RECTANGLE`, `_ELLIPSE`,
  `_ARROW`, `_DOUBLE_ARROW`, `_LINE` (and the new `TOOL_DRAW_DIAMOND`) now
  select the Shape tool with that kind; their default key bindings stay. The
  command palette and shortcut sheet list them under the Shape tool.
- **Migration:** on first launch with old settings, a pen/highlighter whose
  saved drawing type was rectangle/ellipse/arrow/double arrow/line is reset to
  default, and the Shape tool starts with that kind selected. Custom toolbar
  layouts containing `DRAW` keep it (now pen modes only), and `SHAPE` is added
  next to it if the layout has no `SHAPE` item. *(Migration details:
  builder's call; must not crash on old configs.)*
- **Dropped:** highlighter shapes (see-through boxes drawn with the
  highlighter) go away as a mode; fill opacity covers the use. Shape
  recogniser results from the **pen** become live shapes in the pen's colour
  and width; with the **highlighter** the recogniser keeps producing strokes
  as today. *(My call.)*
- Existing modifiers keep their meaning (Shift = square/constrained angle,
  Alt/Ctrl = from centre for closed shapes), except that **Ctrl while placing
  a linear shape's end suppresses binding**. *Builder: resolve the clash with
  the current Ctrl meaning on line/arrow (`lineEndpoints(isAltDown ||
  isControlDown, …)`) by moving "from centre" to Alt only for linear shapes.*
- Snap-to-grid keeps working through `SnapToGridInputHandler`.
- After a shape is placed, the tool stays active.
- The shape recogniser maps rectangle, circle/ellipse, line and arrow results
  to `Shape`s; anything else (e.g. triangle) stays a stroke as today.

### 6. Selection and editing (select tool)

Builds on the redesigned handles from #164 (`SelectionHandles.{h,cpp}`).

- **Closed shapes:** normal box handles (resize, rotate, delete). Resizing a
  labelled shape re-wraps the label; the label never scales its font.
  *Phase 4 ruling:* a resize cannot shrink a labelled shape below its label
  (Excalidraw behaviour); the handle stops where the label still fits.
- **Linear shapes, single selection:** no box resize handles; instead a dot on
  every point (ends and bend points) and a small midpoint handle on every
  segment. Dragging an end or bend point moves it; dragging a midpoint inserts
  a bend point there. Removing a bend point: *builder's call* (e.g. Delete key
  on a hovered point, or double-click it); must be discoverable and undoable.
  Dragging the line body moves the whole shape. *Phase 4:* the selection delete
  button was removed for every selection look and element type (`da2f42fbe`);
  delete a selection with the `Delete` key, the Edit menu or the command
  palette (`Ctrl+K`).
- **Multi-selection** containing linear shapes scales/rotates their points
  with the selection box as today.
- Handles use the theme-accent canvas colours from the `CanvasColors` role
  table (#163); add roles there rather than hard-coding colours.
- Cursors follow #165 (standard CSS cursor names only).

### 7. Binding

- **When:** while drawing a linear shape (both start and end) and while
  dragging an end with the select tool. Targets are closed shapes on the
  **same layer of the same page**. Candidate = pointer inside the target or
  within a small screen-space distance of its outline (*builder's call*,
  ~10 px at 100 % zoom, constant in screen pixels).
- **Feedback:** the candidate's outline is drawn highlighted in the accent
  colour while hovering. *Phase 4 (`6e38ce26e`):* linear Shape tools also show
  a pre-press outline-only highlight when hovering over a bindable shape.
- **Geometry:** the bound end lies on the target's outline (plus a small gap),
  at the intersection of the target outline with the ray from the adjacent
  point of the linear shape (the neighbouring bend point, or the other end)
  towards the target's centre. Pure geometry lives in a testable header
  (pattern of `TileSnap.h` / `ResizeCursorAxis.h`).
- **Following:** whenever a target's geometry changes (move, resize, rotate,
  label growth, undo/redo of any of those), every linear shape bound to it
  recomputes the bound end(s). It follows **live during the drag** (as in
  Excalidraw), not only on release, so the selection preview must also redraw
  bound shapes that are not in the selection. *Phase 4:* a bound end is
  derived state, a pure function of its target and the neighbouring free point
  (both ends bound: the line between the two target centres). Following adds no
  undo record of its own: undoing the change re-derives the end, so one undo
  step still restores shape and arrow together.
- **Releasing:** an end unbinds when (a) the user drags that end away, (b)
  the user drags the linear shape's body alone (Excalidraw behaviour: both
  ends unbind), (c) the target is deleted, erased, or moved to another layer
  or page — the end stays where it was. *Phase 4 (adopted):* the binding
  stays dormant while the target is gone, so undoing the delete/move restores
  it; a dormant binding is dropped on save, on copy, and when that end is
  dragged, and re-attaches if the target returns to the layer.
- **Moving both:** if a selection contains both the arrow and its target,
  the arrow moves rigidly with it and stays bound.
- **Clipboard:** pasting a linear shape together with its target remaps both
  ids and keeps the binding; pasting it without its target drops the binding.

### 8. Labels

- With a **select tool** (any of the six: Smart Select, rectangle, region,
  multi-layer rectangle, multi-layer region, object), double-click on a
  closed shape (anywhere inside it) or near a linear shape opens the existing
  `TextEditor` (`src/core/control/tools/TextEditor.{h,cpp}`) in place over
  the label, with centred alignment and the shape's inner width. The current
  double-click handling in `PageView.cpp`
  (`XojPageView::onButtonDoublePressEvent`, used for LaTeX re-edit) is the
  place to extend; it must also work on a shape that is not yet selected (the
  first click selects it, the second opens the editor). Other tools are
  untouched: the pen draws two dots, the text tool creates a text box.
- Which element a press is on is decided in one place,
  `xoj::interaction::pickAt`: the nearest outline hit wins, an opaque fill
  hides what lies behind it, and a double-click falls back to the topmost
  hollow shape whose inside holds the pointer. So a text box lying on top of
  a shape is what a double-click edits, not the shape's label.
- A first click on the empty inside of a hollow shape selects nothing (the
  double-click still opens the label). A click on the label's **text**
  selects the shape, for closed and linear shapes alike (Excalidraw
  behaviour); it ranks below a real outline nearby.
- Commit on Escape or clicking outside, like text boxes today. Any tool
  change commits the label too, even to the Text tool. An empty label means
  no label.
- Labels move, rotate and re-wrap with their shape; they are part of the
  shape, not separate elements.
- Text search (`SearchResultView` / search control) finds words in labels.

### 9. Eraser

Any eraser mode that touches a shape deletes the whole shape (with undo).
The whiteout eraser keeps its current behaviour (it draws, it doesn't delete).

### 10. Style row (top toolbar, second row)

- A second top bar added to the existing `AdwToolbarView` in `ui/main.ui`,
  inside a `GtkRevealer`.
- **Shown when** the selection contains at least one shape, or the Shape
  tool is active. Hidden otherwise.
- **Contents by context** (from the approved mockup, `style-panel-v2.html`):
  - Closed shapes: Stroke colour (recent colours + picker), Fill (dropdown:
    none / colour + opacity), Width (five circles, very fine to very thick),
    Line style (solid / dashed / dotted), Corners (sharp / round; rectangle
    and diamond only), Text (size, alignment, colour), Opacity, Order (bring
    to front / send to back).
  - Linear shapes: Stroke colour, Width, Line style, Path (sharp / curved),
    Heads (start, end dropdowns), Text (size, colour; a linear label is
    always centred), Opacity, Order.
  - The Fill popover starts with a "None" swatch in the first column of its
    first row; the palette colours fill columns 1 to 5 of every row, so that
    row has six swatches, the others five, and the columns line up.
  - The Text group is shown only in Selection mode, when every selected
    shape has a label. It edits the labels, never the stroke colour.
  - Mixed selection: show the controls that apply to every selected shape;
    differing values show as indeterminate; non-shape elements in the
    selection are ignored by the row.
  - No selection, Shape tool active: the same controls edit the Shape
    tool's own settings, i.e. the style of the next shape. The pen is never
    affected.
- **Overflow (C2):** groups have a priority order; when the row is too
  narrow, the lowest-priority groups move into a "⋯" popover at the end.
  The row never wraps or scrolls.
- **No page jump:** revealing/hiding the row must not shift the page content
  on screen (e.g. compensate the canvas scroll offset by the row height).
  *Builder's call on mechanism.*
- The left colour palette keeps working: picking a colour with shapes
  selected sets their stroke colour (as it does for strokes today).
- Every change goes through an undo action (extend `ColorUndoAction`,
  `LineStyleUndoAction`, `FillUndoAction` patterns, or a generic
  `ShapeStyleUndoAction`).

### 11. Everything else that switches on element type

Each needs an explicit shape case, not a silent fallthrough: selection
hit-testing and lasso/rect selection, copy/paste/clipboard serialisation,
move-to-layer, arrange (front/back), undo actions that store elements, PDF
and PNG export, page thumbnails/preview, emergency save, search, plugin Lua
API (*builder's call*: at minimum don't crash; exposing shapes to Lua is out
of scope). The builder should grep for `ELEMENT_STROKE`, `ELEMENT_TEXT`,
`dynamic_cast<Stroke*>`, `dynamic_cast<Text*>` to find them.

## Phases

Each phase lands on the integration branch `feat/excalidraw-shapes` of
`Okumans/xournalpp` (phase 1 via PR #168), with unit tests and e2e scenarios
(strict pyright), and is usable on its own. The finished branch goes to `dev`
in one PR.

1. **Shape element + Shape tool + file format + legacy export.** Model, `ShapeView`,
   save/load (format 7), legacy export, eraser/selection/clipboard/undo/export
   cases. The existing toolbar/palette colour, width, line style, fill and
   arrange actions must work on selected shapes already in this phase (they
   work on drawn rectangles today, so anything less is a regression); the
   style undo actions land here. The new Shape tool (toolbar item, kinds, own settings, shortcut
   remap, settings migration) creates `Shape`s (closed shapes and
   straight lines/arrows, no binding/curves yet). Add diamond.
2. **Style row.** Second toolbar row with overflow, per-context controls,
   mixed selection, defaults for next shape, undo.
3. **Labels.** Double-click editing with the select tool, wrap, grow-to-fit, search.
4. **Endpoints + binding.** Endpoint handles, binding while drawing and
   editing, follow-on-move, release rules, clipboard remap.
5. **Curves.** Bend points, midpoint handles, curved/sharp, point removal
   (implemented: `b48b5f8e3`, `694ab0c3f`, `62b0b4946`, `dd1b9aae3`).
6. **(Optional) Elbow arrows.** Right-angle routing between bound shapes.

## Testing expectations

- Unit: binding geometry (ray/outline intersection for rectangle, diamond,
  ellipse, rotated), Catmull-Rom/Bézier conversion, label wrap/grow, id
  remapping on paste, save→load round trip, legacy export output.
- e2e (`scripts/e2e/run-e2e.sh`, scenarios in `test/e2e/`): draw each kind;
  label via double-click with the select tool (and a pen double-tap inside a
  shape still draws two dots); drag an arrow end and see
  it bind; move the target and see the end follow; undo/redo of each; style
  row visibility, overflow at narrow width, and that the page doesn't jump;
  legacy export opens and shows strokes.

## Left to the builder

Exact attribute names, binding gap and snap distance, label padding, point
removal gesture, rendering delegation (transient Stroke/Text vs direct Cairo),
undo-action granularity beyond "one user gesture = one undo step", the
mechanism that keeps the page from jumping when the style row appears, and
the icon for the diamond tool.

## Phase 4 rulings (adopted defaults)

The 14 phase-4 rulings from `docs/superpowers/plans/2026-12-20-live-shapes-phase4.md`
were adopted as implemented:

1. **Binding gap** — 4 pt beyond the outer edge of the target's stroke
   (`4 + width / 2` from the outline centreline), in page units.
2. **Snap distance** — inside the shape, or within 10 screen pixels of its
   outline at any zoom; nearest outline wins, then topmost.
3. **Lines bind too** — lines bind to closed shapes just like arrows.
4. **Deleted / erased / cut / moved-away target** — end stays put and the
   binding stays *dormant* while the target is gone. Undo restores it; save,
   copy, and dragging that end drop it; returning the target to the layer
   re-attaches it.
5. **Highlight look** — candidate outline expanded by the binding gap, stroked
   3 px wide on screen in `BindTarget` (accent role) at 50% alpha, with a 6 px
   dot at the landing point. Pre-press hover on linear Shape tools shows the
   outline-only highlight (`6e38ce26e`).
6. **Aim** — bound end aims at the target's centre; with both ends bound, the
   segment joins the two target centres. Off-centre focus/fixed-point binding
   is deferred to phase 6.
7. **Same target twice** — not allowed; the second end stays free.
8. **Moving/scaling/rotating without target** — outside-bound ends of a moved,
   scaled or rotated linear shape unbind (mouse or keyboard), grouped in undo;
   moving arrow and target together keeps the binding.
9. **Selected line or arrow look** — endpoint dots in the accent ring with no
   box, resize handles or rotate handle. Pressing inside the bounding box off
   the line falls through. Enlarged endpoint dot/pick dimensions from
   `8ab69dc5e`: `16 px` normal, `18 px` hovered, `20 px` dragged with `28 px`
   drag halo, `12 px` pick radius. The delete button was removed from every
   selection (`da2f42fbe`).
10. **Endpoint-drag modifiers** — `Shift` snaps the angle about the other end
    in 15° steps; grid snap applies; `Ctrl` suppresses binding. A bind
    candidate beats grid snapping.
11. **Shape recogniser arrows and lines** — never bind; only the Shape tool
    and endpoint drags bind.
12. **Opacity-0 shapes** — never clickable and never binding targets (lasso
    and box select still pick them). Save and load enforce the same
    `opacity > 0` rule via `LayerBindingTargets` (`2ff1eab6f`).
13. **Resize clamp** — label height is the only constraint (shrinking width
    stops when wrapped text no longer fits the height). Labelled shapes cannot
    flip through zero. In a multi-selection, the most constraining shape stops
    the whole selection.
14. **Live re-wrap preview cap** — vector clone preview during resize drags of
    up to 256 selected elements when a labelled shape is present; larger
    selections fall back to the stretched bitmap.

Additional phase-4 model decision:

- **`unfittedHeight` removed from the model (Task 5)** — not persisted. With
  the resize clamp, scaling is exact on the visible frame and no longer forces
  growth; label edits and label-size edits undo via their own `ShapeGeometry`
  snapshots.

## Phase 5 rulings (adopted defaults)

The 8 phase-5 rulings from `docs/superpowers/plans/2026-12-21-live-shapes-phase5.md`
were adopted as implemented (`b48b5f8e3`, `694ab0c3f`, `62b0b4946`, `dd1b9aae3`):

1. **Curve interpolation** — centripetal Catmull-Rom ($\alpha = 0.5$) converted
   to cubic Bézier segments with reflected phantom endpoints
   `p_{-1} = 2*p_0 - p_1` and `p_n = 2*p_{n-1} - p_{n-2}`. Zero cusps or
   overshoot loops on unevenly spaced points.
2. **Default path mode** — `PathMode::Curved`. For 2-point lines/arrows,
   `Curved` and `Sharp` produce identical straight segments, preserving exact
   parity for existing v7 files while giving immediate Excalidraw curves when a
   midpoint is dragged.
3. **Rendering vs hit-testing** — `ShapeView` paints `Curved` paths (`>= 3`
   points) with native `cairo_curve_to` for crisp high-zoom and PDF output;
   `ShapeGeometry::linearOutline()` produces the matching flattened polyline
   (adaptive de Casteljau, tolerance `0.25`, max depth `8`) for hit-testing,
   bounds, and label midpoints.
4. **Midpoint visibility** — hide midpoint handles on segments whose screen
   length between adjacent control points is `< 28 px` (in both painting and
   picking via `EditSelection::getFrameHandles()`).
5. **Bend-point removal** — double-click a bend point (runs `removeHandleAt`
   before `activate()`, cancelling the 2nd press's `BendPointDrag`) or press
   `Delete` while hovering a bend point (`removeHoveredHandle()`). Both are
   undoable (`Remove bend point`).
6. **Self-binding** — allowed on linear shapes with `>= 3` points across
   `setBinding()`, `EndpointDrag`, `remapIds()`, serialization, and
   `LoadHandler`. Collapsing a self-bound 3-point shape back to 2 points
   automatically clears `ShapeEnd::End` binding (restored together on undo).
7. **Legacy export** — flattened linear shapes with a non-empty label are
   clipped against `labelHole` (`label->getBoundingBox()` padded by
   `LINEAR_LABEL_GAP`, matching `ShapeView::draw()`) using Liang-Barsky
   segment-vs-AABB clipping; arrow heads remain unclipped.
8. **Style row `Path` group** — shown for all linear shapes (`Line`, `Arrow`,
   `DoubleArrow`) in both Tool and Selection mode right before `Heads`. `Heads`
   remains hidden for plain `Line` in Tool mode (`showHeads` split from
   `allLinear`).
