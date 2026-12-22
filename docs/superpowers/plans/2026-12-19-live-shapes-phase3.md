# Live Shapes — Phase 3 (Labels + Owner's UX Notes) Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** With the select tools, double-clicking a shape types a label into it (Excalidraw-style). Labels are centred, wrap to the shape, grow the box to fit, move/rotate with the shape, are saved, searchable and styleable. Phase 3 also carries the owner's UX notes from the phase-2 review:
- shapes are easy to click on their outline;
- the header's size dots open on demand;
- the style row's Width uses the same stroke-width circles.

**Architecture:**
- Select-tool behaviour per element type goes through one extension point, `xoj::interaction::ElementInteraction`, resolved by `interactionFor(element)`. Each element kind, and closed vs linear shapes, has its own implementation. Today's hard-coded code moves behind it: the fixed hit radius in `PageViewFindObjectHelper` and the double-click switch on `ELEMENT_TEXT` / `ELEMENT_TEXIMAGE` / `ELEMENT_LINK` in `PageView`. New behaviour (shape outline hit-testing, label editing; later endpoint handles and binding) is added by implementing the interface, not by adding `if (type == …)` branches.
- A `Shape` owns an optional label, a `Text` element held by the shape rather than sitting in a layer. Reusing `Text` gives Pango rendering (`TextView`), rich-text style runs, `findText` and the `styles` serialisation for free.
- Pure layout functions in `model/ShapeLabelLayout` place the label: inner box per kind, arc-length midpoint for lines, grow-to-fit.
- `TextEditor` gains a *label mode* that edits a transient copy of the label and writes it back with one undo action instead of inserting a `Text` into the layer.
- Hit-testing for shapes moves to a screen-pixel tolerance on the outline. A hollow interior is never a click or drag hit; it only counts for double-click labels.

**Tech Stack:** C++20, GTK 4.10+ / libadwaita 1.4+, Cairo/Pango, GoogleTest (`test-units`, `test-gtk-integration`), Python e2e (strict pyright).

**Spec:** `docs/superpowers/specs/2026-12-19-live-shapes-design.md` — phase 3 is §8 plus the "Labels" bullet under "Phases" and the Text group of §10. Phases 1–2 shipped §1–§5, §9, §10 (without the Text group) and §11.

**Owner notes (2026-12-19, after phase 2), binding for this phase:**
- "the stroke width is redundant to the other stroke width on the actual top bar … making the pen stroke width thing pop up on demand just like for the text font thing … use the width as the circle of stroke width instead of s m l … don't remove anything on the extra toolbar, only the s m l changed."
- "the arrow and box is extremely hard to click on."
- "select tool hit radius if extended too much could make the highlight tool on pdf text hard to use because can't click and highlight the text near highlighted text" — the wider radius is for live shapes only, and PDF text selection keeps priority.
- "if it seems like hard code make sure to do an interface or super class like behaviour so we can do custom logic of select on various tools like the arrow should appear different from image or rectangle; if we hard code everything it can be hard to extend" — Task 1.
- "for the empty rec clicking in the center should do nothing" — a single click or drag inside a hollow closed shape neither selects nor moves it. Only its outline (and a filled area) does. Double-click inside it still opens the label (spec §8).

## Global Constraints

- Work and commit on `feat/excalidraw-shapes` (fork `Okumans/xournalpp`), and push after each task. There is no per-phase PR. Never upstream, never `master`.
- GTK ≥ 4.10, libadwaita ≥ 1.4. libadwaita ≥ 1.6 APIs need `ADW_CHECK_VERSION` **and** a runtime guard.
- libc++ (Windows ARM): include every std header you use.
- File format stays version 7. The new `<label>` child is optional, and phase-2 readers already skip unknown `<shape>` children.
- Canvas colours come from `CanvasColors.h` roles. Cursors use standard CSS names only.
- All e2e Python passes `npx -y pyright test/e2e` (strict). clang-format every touched C/C++ file.
- Unit tests: `cmake --build build -j8 && cmake --build build --target test-units -j8 && ./build/test/test-units`.
- GTK tests: `cmake --build build --target test-gtk-integration -j8 && (cd build && WLR_BACKENDS=headless cage -- ./test/test-gtk-integration)`.
- e2e: `scripts/e2e/run-e2e.sh build <filter> --plain --no-video --allow-fail --out /tmp/claude-1000/e2e-<name>`. Run long commands in the foreground only.
- Every user-visible control has a tooltip and an accessible label. Strings are translatable.
- "Select tools" means `TOOL_SMART_SELECT`, `TOOL_SELECT_RECT`, `TOOL_SELECT_REGION`, `TOOL_SELECT_MULTILAYER_RECT`, `TOOL_SELECT_MULTILAYER_REGION` and `TOOL_SELECT_OBJECT`. With every other tool a double-click does what it does today: the pen draws two dots, and the text tool creates a text box.
- Out of scope: endpoint handles, binding, curves, elbows (phases 4–6). Do not stub them.

## Review Focus

1. **Highlighting PDF text next to an existing highlight or near a shape**, with Smart Select: a press on PDF text that is not exactly on a stroke still starts text selection.
   - The shape tolerance never applies to strokes; highlighter strokes keep today's radius.
   - A hollow interior is never a click hit.
   - → Task 2 e2e.
2. **A hollow rectangle drawn around other content**: clicking or dragging inside it acts on what is there (lasso, box select, the content's own elements, PDF text) and never selects the rectangle. Its outline does select it. → Task 2 e2e.
3. **Double-click on a shape that is part of a multi-selection**, or on a shape under a text box: the topmost element under the pointer decides; a text box on top opens the text box, not the label. → Task 6 e2e.
4. **Rotated, resized and undone shapes with labels**: the label stays centred, re-wraps (font size never scales), and undo of a label edit that grew the box restores both text and height in one step. → Tasks 4 and 6.
5. **A label typed then fully deleted**: the shape keeps no label, and a single undo returns the old label. Cancelling an edit with no change adds no undo step. → Task 6.
6. **Legacy export, `.xoj` export and PDF export of labelled shapes**:
   - legacy and `.xoj` give a normal text box;
   - PDF gives real, selectable text;
   - rotated labels export unrotated in legacy (documented).

   → Tasks 5 and 7.

---

### Task 1: Element interaction interface (refactor, behaviour-preserving)

**Files:**
- Create: `src/core/control/interaction/ElementInteraction.{h,cpp}` (interface, default behaviour, registry)
- Create: `src/core/control/interaction/{StrokeInteraction,TextInteraction,TexImageInteraction,LinkInteraction,ImageInteraction,ShapeInteraction}.{h,cpp}`. Shapes get `ClosedShapeInteraction` and `LinearShapeInteraction`, chosen by kind.
- Modify: `src/core/gui/PageViewFindObjectHelper.h`. The per-element hit loop calls `interactionFor(e).hitTest(...)`.
- Modify: `src/core/gui/PageView.cpp`. Move the `onButtonDoublePressEvent` per-type branch (Text edit incl. the Smart Select path, LaTeX re-edit, Link edit) into the implementations' `activate`. PageView keeps only the dispatch and the state the implementations need, exposed through `ActivateContext`.
- Test: `test/unit_tests/control/ElementInteractionTest.cpp`. The existing GTK and e2e text, LaTeX and link double-click tests must pass unchanged.

**Interfaces (produces):**
```cpp
namespace xoj::interaction {
enum class HitKind { None, Outline, Interior };   // Interior: inside a hollow closed shape (double-click only)
struct HitContext { double zoom; ToolType tool; };
struct ActivateContext {                           // double-click with a select tool, no modifiers
    XojPageView* view; const PositionInputData* pos; double x, y; ToolType tool;
};
class ElementInteraction {
public:
    virtual ~ElementInteraction() = default;
    /// Click/press hit in page coordinates. Default: today's rule (intersectsArea + distanceTo ≤ ACTION_RADIUS) → Outline.
    virtual HitKind hitTest(const Element& e, double x, double y, const HitContext& ctx) const;
    /// Double-click with a select tool. Return true if handled. Default: false.
    virtual bool activate(Element& e, ActivateContext& ctx) const;
};
const ElementInteraction& interactionFor(const Element& e);   // never null; ELEMENT_SHAPE → closed/linear by kind
}
```
- The registry is a fixed table keyed by `ElementType`, plus the shape kind split. Adding a kind means adding one implementation and one table entry.
- Phase 4 will extend the same interface with selection appearance and handles (linear shapes: endpoint dots instead of box handles). Do not add those methods now. Write the interface so they slot in without touching call sites: one `interactionFor` lookup per gesture.
- Hit-test priority stays in the caller (topmost first, Outline before Interior). Implementations only answer for their own element.

- [ ] **Step 1: Failing tests.**
  - `ElementInteraction.RegistryDispatch`: a stroke, text, TeX image, link, image, rectangle and arrow each map to their implementation's type (`typeid`). The rectangle and the arrow map to different implementations.
  - `ElementInteraction.DefaultHitMatchesOldRule`: for a stroke, the hit at 0.4 pt off is Outline, and at 0.6 pt is None (`ACTION_RADIUS = 0.5`).
- [ ] **Step 2:** Confirm FAIL. **Step 3:** Implement the interface and move the existing behaviour unchanged. Shapes use the default hit rule in this task; Task 2 changes it.
- [ ] **Step 4:** Run unit tests, GTK tests, e2e `text.`, `select.`, `fork.`, `dialogs.`, `pdf`, `ux.` and `shape.`, and pyright. All PASS with no e2e changes.
- [ ] **Step 5:** Commit `refactor(select): element interaction interface for select-tool behaviour`.

### Task 2: Shapes are easy to click on their outline (screen-pixel tolerance)

**Files:**
- Modify: `src/core/control/interaction/ShapeInteraction.{h,cpp}`. `ClosedShapeInteraction::hitTest` and `LinearShapeInteraction::hitTest` call the pure functions below.
- Modify: `src/core/gui/PageView.cpp` where the Smart Select press decision or the double-click `find_if` (`distanceTo < 5`) still bypass `interactionFor`.
- Create: `src/core/model/ShapeHitTest.{h,cpp}` (pure geometry, no GTK)
- Test: `test/unit_tests/model/ShapeHitTestTest.cpp`, e2e `test/e2e/scenarios_shapes.py`

**Interfaces (produces):**
```cpp
namespace xoj::shape {
// HitKind comes from xoj::interaction (Task 1)
constexpr double HIT_TOLERANCE_PX = 6.0;          // screen pixels, divided by zoom
xoj::interaction::HitKind hitTest(const Shape& s, double x, double y, double zoom);
}
```
- For select tools, a press or click selects a shape only on `HitKind::Outline`. `HitKind::Interior` is ignored for click, drag and Smart Select decisions (owner decision), so the press falls through to whatever is underneath, or starts a lasso or box. `Interior` exists only for Task 6's double-click label entry.
- Strokes (including highlighter strokes), text and images keep their current hit rules and radius (`ACTION_RADIUS`). The pixel tolerance is only for `ELEMENT_SHAPE`.
- With Smart Select, Interior hits do not exist for clicks. Only an Outline hit on a shape (on its stroke, within the tolerance) beats PDF text, as a stroke hit does today.
- Keep `HIT_TOLERANCE_PX` modest, at 6 px. Do not widen it for other element types.

- [ ] **Step 1: Failing tests.**
  - `ShapeHitTest.OutlineWithinScreenTolerance`: a point 5 px off a rectangle edge at zoom 1 → Outline; 5 px at zoom 2 (2.5 pt) → Outline; 8 px at zoom 1 → Interior if inside, None if outside.
  - `ShapeHitTest.HollowInteriorAndFilled`: centre of an unfilled rectangle → Interior; centre of a filled one → Outline.
  - `ShapeHitTest.LinearShapes`: 5 px off an arrow body → Outline; on a head → Outline; 10 px off → None.
  - `ShapeHitTest.RotatedEllipse`: a point inside a 45°-rotated ellipse → Interior.
  - e2e `shape.click_hollow_center_does_nothing`: draw a rectangle, switch to Smart Select and click its empty centre → nothing is selected. Click 4 px off its edge → it is selected.
  - e2e `shape.lasso_inside_hollow_rectangle_selects_content`: draw a stroke inside a big rectangle, drag a lasso inside the rectangle around the stroke → only the stroke is selected.
  - e2e `shape.click_thin_arrow`: click 4 px off an arrow body → the arrow is selected.
  - e2e `shape.pdf_highlight_next_to_highlight`:
    - open a PDF with text and highlight one word with the highlighter;
    - with Smart Select, press-drag over the next word, starting 3 px beside the highlight stroke;
    - PDF text selection starts and the highlight stroke is not selected.
  - e2e `shape.pdf_text_inside_hollow_rectangle`: with a hollow rectangle drawn over PDF text, a Smart Select press-drag on the text inside it selects PDF text, not the rectangle.
- [ ] **Step 2:** Run the tests and confirm FAIL.
- [ ] **Step 3:** Implement. Route all shape hit tests in `PageViewFindObjectHelper` and `PageView` through `hitTest`.
- [ ] **Step 4:** Run unit tests, e2e `shape.`, `select.`, `fork.` and `input.`, and pyright: PASS.
- [ ] **Step 5:** Commit `feat(select): shapes are easy to click on their outline`.

### Task 3: Header size on demand; style row Width as stroke circles

**Files:**
- Modify: `src/core/gui/toolbarMenubar/SizeOrFontItem.{h,cpp}`. The five inline size buttons become one size button plus a popover. The Text-tool font button swap is unchanged.
- Create: `src/core/gui/toolbarMenubar/SizeDot.{h,cpp}`, a shared cairo painter for "a filled circle of this stroke width". Use it both in the header popover and in the row. Make it visually identical to the current header size icons, or reuse those icons if they are already per-size images.
- Modify: `src/core/gui/shapestyle/ShapeStyleBar.cpp` (Width group), `src/core/control/shapestyle/ShapeStyleModel.{h,cpp}` (presets)
- Test: `test/gtk_tests/ShapeStyleBarTest.cpp`, a new `test/gtk_tests/SizeOrFontItemTest.cpp`, e2e `test/e2e/scenarios_shape_style.py` and any existing scenario that clicks the header size dots (grep `size` in `test/e2e`)

**Interfaces:**
- Header: `SIZE_OR_FONT` shows one `GtkMenuButton`:
  - it is named `toolSizeButton`, with tooltip "Stroke width";
  - its child is the current size's dot;
  - its popover holds the five size toggles, which keep the existing `win.tool-size` actions and targets;
  - selecting a size closes the popover;
  - the button's dot follows the action state.
  - The existing size keyboard shortcuts are unchanged.
- Style row, owner decision: Width shows **five** stroke circles (very fine … very thick), the same painter and order as the header, as linked toggles. Nothing else in the row changes.
- Model:
  - `WidthPreset` is replaced by `ToolSize`;
  - `matchWidthPreset` becomes `std::optional<ToolSize> matchToolSize(double width, const std::array<double, Tool::toolSizes>&)`;
  - `ToolHandler::applyShapeStyleEdit` maps a width to the matching `ToolSize`.

- [ ] **Step 1: Failing tests.**
  - GTK `SizeOrFontItemTest.SizesOpenOnDemand`: the item has one visible size button and no inline size toggles. Activating size 3 in the popover sets the action state and closes the popover. The button child redraws for the new size.
  - GTK `ShapeStyleBarTest.WidthIsFiveStrokeCircles`: the Width group has 5 toggles; a rectangle with the THICK width has toggle 4 active.
  - Unit `ShapeStyleModel.MatchToolSize`: each table value maps to its `ToolSize`; anything else gives nullopt.
  - e2e `toolbar.size_popover` (pick a size from the popover → the pen draws at that width), and update `shapestyle.edit_closed_shape` for circles.
- [ ] **Step 2:** Confirm FAIL. **Step 3:** Implement. **Step 4:** Run unit tests, GTK tests, e2e `toolbar.`, `shapestyle.`, `pen.`, `keys.` and `fork.`, and pyright: PASS.
- [ ] **Step 5:** Commit `feat(ui): stroke width on demand in the header; row width as stroke circles`.

### Task 4: Label model, layout and rendering

**Files:**
- Create: `src/core/model/ShapeLabelLayout.{h,cpp}` (pure)
- Modify: `src/core/model/Shape.{h,cpp}`, `src/core/view/ShapeView.cpp`
- Test: `test/unit_tests/model/ShapeLabelLayoutTest.cpp`, `test/unit_tests/model/ShapeTest.cpp`, `test/unit_tests/view/ShapeViewTest.cpp`

**Interfaces (produces):**
```cpp
namespace xoj::shape {
constexpr double LABEL_PADDING = 6.0;          // pt, closed shapes, each side
constexpr double LINEAR_LABEL_MAX_WIDTH = 200; // pt
constexpr double LINEAR_LABEL_GAP = 4.0;       // pt, line clipped around the label box
struct LabelBox { Point<double> centre; double wrapWidth; double angle; };   // page coords; text centred on `centre`
LabelBox closedLabelBox(ShapeKind kind, const Frame& frame);       // inner box: rect w-2p; diamond w/2; ellipse w/√2
double innerHeight(ShapeKind kind, double frameHeight);            // rect h-2p; diamond h/2; ellipse h/√2
double heightToFit(ShapeKind kind, double textHeight);             // inverse of innerHeight
LabelBox linearLabelBox(const OutlinePath& body);                  // arc-length midpoint of body (path 0), angle 0, wrap LINEAR_LABEL_MAX_WIDTH
}
// Shape
const Text* getLabel() const;                     // nullptr = no label
void setLabel(std::unique_ptr<Text> label);       // nullptr or empty text clears; lays out; may grow frame height (closed)
void setLabelInEditing(bool editing);             // ShapeView skips the label while true
```
- The label `Text` is centre-aligned, wraps at `wrapWidth`, and is rotated by the frame angle around the box centre using `Text`'s transformation matrix.
- Grow-to-fit:
  - `setLabel`, `setFrame`, `scale` and `rotate` re-run the layout.
  - A closed shape whose label is taller than `innerHeight` grows `frame.h` to `heightToFit`, keeping the centre fixed.
  - The box never shrinks automatically.
  - The font is never scaled: `scale(..., restoreLineWidth)` leaves the label font alone.
- Copy constructor, `clone`, `serialize` and `readSerialized` include the label: a flag, then `Text`'s own serialisation. `readSerialized` validates it.
- `ShapeView` draws the label with `TextView` after the outline and fill, inside the opacity group, at the shape's opacity.
  - For linear shapes, clip the body (path 0 only) with an even-odd rectangle around the label box plus `LINEAR_LABEL_GAP`, so the line stops short of the text. The heads are not clipped.
- `getBoundingBox` includes the label box.

- [ ] **Step 1: Failing tests.**
  - `ShapeLabelLayout.InnerBoxes`: rect 100×60 → wrap 88; diamond → 50; ellipse → 70.71 (±0.01). `innerHeight` and `heightToFit` are inverses (property test over kinds and heights).
  - `ShapeLabelLayout.LinearMidpoint`: an L-shaped polyline (0,0)→(100,0)→(100,100) → centre (100,0).
  - `Shape.LabelGrowsBoxNeverShrinks`: a rectangle of h=20 gets a 3-line label → h grows to `heightToFit(textH)`; clearing the label keeps h.
  - `Shape.LabelFollowsRotateAndScale`: rotate 90° → label angle 90°; scale ×2 width → wrap grows, font size unchanged.
  - `Shape.LabelSurvivesCloneAndSerialize`.
  - `ShapeView.LabelIsDrawnCentred`: dark pixels inside the inner box and none outside it.
  - `ShapeView.LineClippedAroundLabel`: no line pixels inside the gap rectangle.
- [ ] **Step 2:** Confirm FAIL. **Step 3:** Implement. **Step 4:** Run all of `test-units`: PASS.
- [ ] **Step 5:** Commit `feat(shapes): shape labels (model, layout, rendering)`.

### Task 5: Labels in the file format, legacy export, `.xoj`, search

**Files:**
- Modify: `src/core/control/xojfile/SaveHandler.cpp`, `XmlParser.cpp`, `LoadHandler.{h,cpp}`, `XmlTags.h`, `XmlAttrs.h`
- Modify: `src/core/model/ShapeFlatten.cpp` (legacy and `.xoj`)
- Modify: `src/core/control/SearchControl.cpp`
- Test: `test/unit_tests/control/ShapeFileFormatTest.cpp`, `LegacyExportTest.cpp`, a new `test/unit_tests/control/SearchLabelTest.cpp` (or wherever search is testable), fixture `test/files/shapes-v7.xopp`

**Interfaces:**
- File format: `<shape …>[<points>…</points>]<label font="Sans" size="12" color="#000000ff" styles="…">text</label></shape>`.
  - Use the attribute names and formats `visitText` uses for `<text>`; `styles` is written only when non-empty.
  - The label always comes after `<points>`.
  - The label's position is not stored; it is derived from the layout.
- Legacy and `.xoj` export: a labelled shape flattens to its strokes plus one `Text` with the same text, font, colour and style runs. It is placed at the label box, unrotated: v6 has no text rotation, so this is documented in the CHANGELOG.
- Search: `SearchControl` also searches `ELEMENT_SHAPE` labels. Match rectangles are the label's `findText` results mapped through the label transform, using the axis-aligned bounding box of each rotated rectangle.

- [ ] **Step 1: Failing tests.**
  - `ShapeFileFormat.LabelRoundTrips`: plain text, bold style runs, a rotated rectangle, and an arrow label.
  - `ShapeFileFormat.LabelOrderAndMissingPoints`: `<label>` before `<points>` still loads both; a label on a closed shape loads.
  - `LegacyExport.LabelBecomesTextBox`: one stroke plus one text element with identical text and font.
  - `SearchLabel.FindsWordsInLabels`: two shapes, one with "alpha beta" → searching "beta" gives 1 occurrence on that page.
- [ ] **Step 2:** Confirm FAIL. **Step 3:** Implement and update the fixture. **Step 4:** Run `test-units` and e2e `file.`: PASS.
- [ ] **Step 5:** Commit `feat(file): shape labels in format 7, legacy export and search`.

### Task 6: Double-click to edit a label (TextEditor label mode, undo)

**Files:**
- Modify: `src/core/control/tools/TextEditor.{h,cpp}` (label mode), `src/core/view/overlays/TextEditionView` if needed
- Modify: `src/core/gui/PageView.{h,cpp}` (`onButtonDoublePressEvent`; a new `startShapeLabel`)
- Create: `src/core/undo/ShapeLabelUndoAction.{h,cpp}`
- Test: `test/gtk_tests/ShapeLabelEditTest.cpp`, e2e `test/e2e/scenarios_shape_labels.py`

**Interfaces:**
- `TextEditor(Control*, const PageRef&, GtkWidget*, Shape* labelTarget, double x, double y)` builds `textElement` from the shape's label, or a new `Text` for a shape without one:
  - font: `Settings::getFont()`;
  - colour: the shape's stroke colour;
  - alignment: centre;
  - wrap and position: from `closedLabelBox` / `linearLabelBox`.

  It calls `setLabelInEditing(true)` and places the cursor at the click.
- In label mode, `finalizeEdition()` never inserts or removes layer elements. It builds the new label: nullptr when the buffer is empty, otherwise the edited `Text`. Then:
  - If the label is unchanged, it adds no undo step.
  - Otherwise it calls `shape->setLabel(...)` and adds a `ShapeLabelUndoAction(page, layer, shape, beforeLabel, beforeFrame, afterLabel, afterFrame)`. Undo and redo restore the label and the frame (growth) together.
  - It calls `setLabelInEditing(false)` in every case.
- During editing the wrap width follows the shape layout. If the text gets taller, the editor box may overflow the shape; the box grows on commit (ruling, see ledger). Escape or a click outside commits, like text boxes today.
- Entry is `ClosedShapeInteraction::activate` / `LinearShapeInteraction::activate` (Task 1's interface). PageView's dispatch:
  1. Hit-test the topmost element under the pointer: Outline hits of any element first, then the topmost closed shape whose Interior contains the point (double-click only). For a linear shape, a hit on its label box also counts.
  2. Call `interactionFor(e).activate(e, ctx)`. For shapes it clears any selection (finalising it), then calls `view->startShapeLabel(shape, x, y)`.
  3. Text, LaTeX and links keep their Task-1 implementations.

  This works whether or not the shape was selected. The existing LaTeX and text double-click paths are untouched.
- The style-row Text group is Task 7. In Task 6, label colour and size come from the defaults above.

- [ ] **Step 1: Failing tests.**
  - GTK `ShapeLabelEdit.DoubleClickOpensEditorOnUnselectedShape`.
  - `ShapeLabelEdit.CommitAddsOneUndoAndUndoRestoresFrame`: a tall label grows h; undo restores the old label and h in one step.
  - `ShapeLabelEdit.EmptyClearsLabel`.
  - `ShapeLabelEdit.NoChangeNoUndo`.
  - `ShapeLabelEdit.PenDoubleTapDrawsDots`: with the pen tool, a double-click inside a shape adds strokes and opens no editor.
  - e2e `labels.type_in_rectangle`: draw a rectangle, Smart Select, double-click its centre, type "Hello", press Esc. Saved `<label>` = "Hello"; the screenshot shows text centred in the box.
  - e2e `labels.arrow_label`, `labels.rotate_keeps_label_centred`.
  - e2e `labels.text_box_on_top_wins`: a text box over a shape is edited instead of the label.
  - e2e `labels.undo_redo`.
- [ ] **Step 2:** Confirm FAIL. **Step 3:** Implement. **Step 4:** Run unit tests, GTK tests, e2e `labels.`, `shape.`, `text.`, `select.` and `fork.`, and pyright: PASS.
- [ ] **Step 5:** Commit `feat(shapes): double-click a shape with a select tool to type its label`.

### Task 7: Style row Text group, docs

**Files:**
- Modify: `src/core/control/shapestyle/ShapeStyleModel.{h,cpp}`:
  - `StyleGroup::Text`, placed after `Heads` and before `Opacity` (display order = collapse priority, per the phase-2 ruling);
  - `STYLE_GROUP_COUNT`;
  - `ShapeStyleEdit` gains `labelSize`, `labelAlignment` and `labelColor`;
  - `ShapeStyleSummary` gains `hasLabel` and mixed label values.
- Modify: `ShapeStyleController`, `EditSelectionContents::applyShapeStyleEdit` (labels change within the same `ShapeStyleUndoAction`; extend `ShapeLook` with the label look), `ShapeStyleBar.cpp`
- Modify: `README.md`, `CHANGELOG.md`
- Test: `ShapeStyleModelTest`, `ShapeStyleApplyTest`, `ShapeStyleBarTest`, e2e `scenarios_shape_style.py`

**Interfaces:**
- Visibility:
  - **Selection mode:** the Text group is shown when every selected shape has a label. Closed shapes get size, alignment (left / centre / right) and colour. Linear shapes get size only.
  - **Tool mode:** the group is not shown. New labels take the text tool font.
- Size is a menu of the common font sizes `xoj::font` already uses, with mixed values shown as "—". Colour uses the same swatch popover as Stroke.
- Editing the label look never changes the stroke colour, and vice versa (ruling: the label colour is independent).

- [ ] **Step 1: Failing tests.**
  - `ShapeStyleModel.TextGroupOnlyWhenAllLabelled`.
  - `ShapeStyleApply.LabelSizeOneUndo`: size and colour change on two labelled shapes; one undo restores both; the box regrows if needed.
  - e2e `shapestyle.label_size_and_colour`.
- [ ] **Step 2:** Confirm FAIL. **Step 3:** Implement. **Step 4:** Run unit tests, GTK tests, e2e `shapestyle.` and `labels.`, and pyright: PASS.
- [ ] **Step 5: Docs.**
  - README: a sentence on double-click labels and easier clicking.
  - CHANGELOG:
    - labels;
    - the header size popover;
    - row width circles;
    - outline click tolerance for shapes (hollow centres stay click-through);
    - that legacy export writes labels unrotated.
- [ ] **Step 6:** Commit `feat(ui): label text group in the style row; docs`.
