# Live Shapes — Phase 2 (Style Row) Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** A contextual second toolbar row under the header bar edits the selected shapes (or the Shape tool's settings for the next shape). It collapses lower-priority groups into a "⋯" popover when narrow, and revealing it never makes the page jump.

**Architecture:**
- Pure, GTK-free logic in `control/shapestyle/ShapeStyleModel`: summarise a set of shapes, apply an edit to one shape, choose the visible groups, compute the overflow cut.
- A `ShapeStyleController`, owned by `Control`, decides the mode (selection, Shape tool, or hidden) and routes each edit to the selection (one undo step) or to `ToolHandler`.
- The GTK widget `gui/shapestyle/ShapeStyleBar` only renders state and emits edits. It refreshes on selection, tool and undo/redo changes through existing listeners plus one new `ToolListener` callback.
- Opacity is new shape state (model + file attribute). Everything else the row edits already exists.

**Tech Stack:** C++20, GTK 4.10+ / libadwaita 1.4+, Cairo, CMake/Ninja, GoogleTest (`test-units`, `test-gtk-integration`), Python e2e harness (strict pyright).

**Spec:** `docs/superpowers/specs/2026-12-19-live-shapes-design.md`. Phase 2 covers §10 plus the "Style row" bullet under "Phases". Phase 1 shipped §1–§5, §9 and §11. Read §1, §5 and §10 before starting. The approved mockup is `.superpowers/brainstorm/973968-1797651276/content/style-panel-v2.html`, options C1 (row) and C2 (overflow).

## Global Constraints

- Work and commit on branch `feat/excalidraw-shapes` in the fork `Okumans/xournalpp`, and push after each task. There is no per-phase PR; the finished feature goes `feat/excalidraw-shapes` → `dev` later. Never upstream, never `master`.
- GTK ≥ 4.10, libadwaita ≥ 1.4. libadwaita ≥ 1.6 APIs need `ADW_CHECK_VERSION` **and** a runtime `adw_get_minor_version()` guard.
- Windows ARM builds with libc++: include every std header you use.
- File format stays version 7. New attributes are optional and written only when they differ from the default.
- Canvas colours come from `CanvasColors.h` roles. Cursors use standard CSS names only.
- All e2e Python passes `npx -y pyright test/e2e` (strict).
- clang-format every touched C/C++ file.
- Build and test commands:
  - Unit tests: `cmake --build build -j8 && cmake --build build --target test-units -j8 && ./build/test/test-units`. `test-units` is EXCLUDE_FROM_ALL, so a plain build leaves a stale binary.
  - GTK tests: `cmake --build build --target test-gtk-integration -j8 && (cd build && WLR_BACKENDS=headless cage -- ./test/test-gtk-integration)`.
  - e2e: `scripts/e2e/run-e2e.sh build <filter> --plain --no-video --allow-fail --out /tmp/claude-1000/e2e-<name>`.
- Run long commands in the foreground. Never wait on a background notification.
- Every user-visible control has a tooltip, and all strings are translatable (`_()`).
- The pen is never affected by the row. Non-shape elements in a selection are ignored by the row. The left palette keeps working as before.
- Out of scope for phase 2: the label/Text group (phase 3), the Path group sharp/curved (phase 5), binding, endpoints. Do not stub them.

## Review Focus

1. **Undo after a row edit on a mixed selection** (shapes + strokes + text): only the shapes change, and one Ctrl+Z restores every shape's colour and style exactly. → Task 4 test.
2. **Dragging the opacity or fill-opacity slider**: one gesture is one undo step, not one step per value. → Task 5 e2e.
3. **Selection or tool changes while a row popover is open**: the popover closes or follows the new state, and never applies an edit to the old target. → Task 5 GTK test.
4. **Showing or hiding the row while scrolled into the middle of a document**: page content keeps its screen position (±1 px). At scroll top a downward shift is accepted. → Task 6 e2e.
5. **Narrowest window the app allows** (below the `720sp` breakpoint): the row does not wrap, scroll or clip a group, and every hidden group is reachable in "⋯". → Task 6 e2e + unit test of the cut.

---

### Task 1: Shape opacity in the model, file format, rendering and legacy export

**Files:**
- Modify: `src/core/model/ShapeTypes.h` (`ShapeStyle::opacity`)
- Modify: `src/core/model/Shape.cpp` (clipboard `writeSerialized` / `readSerialized`)
- Modify: `src/core/view/ShapeView.cpp` (group alpha)
- Modify: `src/core/control/xojfile/SaveHandler.cpp`, `src/core/control/xojfile/LoadHandler.cpp` (+ attribute name in `XmlAttrs.h` or wherever phase 1 put the shape attributes)
- Modify: `src/core/model/ShapeFlatten.cpp`
- Test: `test/unit_tests/model/ShapeTest.cpp`, `test/unit_tests/control/ShapeFileFormatTest.cpp`, `test/unit_tests/control/LegacyExportTest.cpp`, `test/unit_tests/view/ShapeViewTest.cpp` (use the existing file locations if they differ)

**Interfaces:**
- Produces: `ShapeStyle::opacity`, a `double` in [0, 1] with default `1.0`, part of `operator==`.
- File format: attribute `opacity="0.5"` (`%.3g`) on `<shape>`, written only when `opacity < 1`. On load, a missing attribute means 1. A non-finite or out-of-range value is clamped to [0, 1], never an error.

- [ ] **Step 1: Write the failing tests**
  - `ShapeFileFormat.OpacityRoundTrips`: rectangle opacity 0.4 → save → load gives `0.4` (±1e-3). A shape with opacity 1 writes no `opacity` attribute (string search in the saved XML).
  - `ShapeFileFormat.OpacityOutOfRangeIsClamped`: `opacity="7"` loads as 1, `opacity="-1"` as 0, with no load error.
  - `Shape.SerializedOpacityRoundTrips`: clipboard write/read keeps 0.25. A corrupted opacity (NaN or 5) reads back clamped.
  - `ShapeView.HalfOpacityHalvesCoverage`: render a filled black rectangle at opacity 0.5 onto a white ARGB32 surface. The centre pixel is 50 % grey (±3).
  - `LegacyExport.OpacityScalesFillAlpha`: rectangle with fill alpha 200 and opacity 0.5 → flattened fill stroke alpha 100 (±1). The outline colour is unchanged (strokes have no opacity).
- [ ] **Step 2:** Run `./build/test/test-units --gtest_filter='*Opacity*'` and confirm FAIL (no member `opacity`).
- [ ] **Step 3: Implement.**
  - Rendering: `ShapeView` wraps the outline and fill drawing in `cairo_push_group` / `cairo_pop_group_to_source` / `cairo_paint_with_alpha(opacity)` when `opacity < 1`. This makes overlapping stroke and fill blend as one object, and it stays vector in PDF export.
  - Do not touch the existing fade-out alpha path. Multiply the two alphas if both apply.
- [ ] **Step 4:** Run the same filter, then the whole `test-units`: PASS.
- [ ] **Step 5:** Commit `feat(shapes): shape opacity (model, file, rendering, legacy export)`.

### Task 2: Shape tool settings for the row (head style, opacity) and a change event

**Files:**
- Modify: `src/core/control/Tool.h` / `Tool.cpp`, `src/core/control/ToolHandler.h` / `ToolHandler.cpp` (settings, setters, persistence, `currentShapeStyle`)
- Modify: `src/core/control/Control.h` / `Control.cpp` (implement the new listener method; empty body for now)
- Modify: any other `ToolListener` implementer (grep `public ToolListener`, test mocks included)
- Test: `test/unit_tests/control/ShapeToolTest.cpp`

**Interfaces:**
- Produces on `Tool` (TOOL_SHAPE only):
  - `ArrowHead shapeHeadStyle = ArrowHead::Arrow;` the head drawn wherever the current kind has a head.
  - `double shapeOpacity = 1.0;`
- Produces on `ToolHandler`:
  ```cpp
  void setShapeHeadStyle(ArrowHead head);   ArrowHead getShapeHeadStyle() const;
  void setShapeOpacity(double opacity);     double getShapeOpacity() const;   // clamped to [0,1]
  ```
  - `currentShapeStyle()` maps every non-`None` head of the kind spec to `shapeHeadStyle`, and sets `opacity = shapeOpacity`.
  - `setButtonShapeSettings` also copies both new fields.
- Produces on `ToolListener`: `virtual void toolShapeSettingsChanged() = 0;`.
  - Fired after `setShapeKind`, `setShapeCorners`, `setShapeFillColor`, `setShapeHeadStyle` and `setShapeOpacity` actually change a value.
  - Not fired for a no-op set, and not fired during settings load.
- Settings persistence follows the existing `shapeCorners` pattern. Attributes are `shapeHeadStyle`, using the `ArrowHead` string helpers (unknown string → Arrow), and `shapeOpacity`, clamped.

- [ ] **Step 1: Write the failing tests**
  - `ShapeTool.HeadStyleAppliesToTheKindsHeads`: Arrow kind + Triangle → style `start=None, end=Triangle`. DoubleArrow + Dot → `Dot, Dot`. Line + Bar → `None, None`.
  - `ShapeTool.OpacityGoesIntoTheStyle`: `setShapeOpacity(0.3)` gives `currentShapeStyle().opacity == 0.3`, and `setShapeOpacity(4)` gives 1.
  - `ShapeTool.HeadStyleAndOpacityPersist`: save settings, then load into a fresh handler, and both values survive.
  - `ShapeTool.ShapeSettingChangesNotifyListener`: a counting listener sees exactly one call per changed setter, and zero calls for a same-value set.
  - `ShapeTool.PenUnaffectedByShapeSettings`: after all the setters, the pen tool's colour, size, fill and line style are unchanged.
- [ ] **Step 2:** Run `--gtest_filter='ShapeTool.*'` and confirm FAIL.
- [ ] **Step 3:** Implement as specified.
- [ ] **Step 4:** Run all of `test-units`: PASS.
- [ ] **Step 5:** Commit `feat(tools): Shape tool head style, opacity and a shape-settings event`.

### Task 3: Pure style-row logic (`ShapeStyleModel`)

**Files:**
- Create: `src/core/control/shapestyle/ShapeStyleModel.h`, `src/core/control/shapestyle/ShapeStyleModel.cpp` (no GTK includes; add to the core sources the same way other `control/` files are picked up)
- Test: `test/unit_tests/control/ShapeStyleModelTest.cpp`

**Interfaces (produces):**
```cpp
namespace xoj::shapestyle {
struct ShapeLook { Color color; ShapeStyle style; bool operator==(const ShapeLook&) const = default; };

struct ShapeStyleEdit {                       // every field nullopt = leave unchanged
    std::optional<Color> color;               // stroke colour; alpha forced to 255
    std::optional<std::optional<Color>> fill; // engaged+nullopt = remove fill
    std::optional<double> width;
    std::optional<LineStyle> lineStyle;
    std::optional<ShapeCorners> corners;      // ignored unless kind is Rectangle/Diamond
    std::optional<ArrowHead> startHead;       // ignored unless kind is Line/Arrow
    std::optional<ArrowHead> endHead;         // ignored unless kind is Line/Arrow
    std::optional<double> opacity;            // clamped to [0,1]
};
ShapeLook applyEdit(ShapeKind kind, ShapeLook look, const ShapeStyleEdit& edit);

template <class T> using Mixed = std::optional<T>;   // nullopt = the shapes differ
struct ShapeStyleSummary {
    size_t count = 0;
    bool allClosed = false, allCornered = false, allLinear = false;   // allCornered: all Rectangle/Diamond
    Mixed<Color> color; Mixed<std::optional<Color>> fill; Mixed<double> width; Mixed<LineStyle> lineStyle;
    Mixed<ShapeCorners> corners; Mixed<ArrowHead> startHead, endHead; Mixed<double> opacity;
};
ShapeStyleSummary summarize(const std::vector<const Shape*>& shapes);   // count 0 → every Mixed empty, flags false

enum class StyleGroup { Stroke, Fill, Width, LineStyle, Corners, Heads, Opacity, Order };  // display = priority order
enum class RowMode { Hidden, Selection, Tool };
std::vector<StyleGroup> visibleGroups(RowMode mode, const ShapeStyleSummary& s);

enum class WidthPreset { S, M, L };   // Shape tool thickness at TOOL_SIZE_FINE / MEDIUM / THICK
std::optional<WidthPreset> matchWidthPreset(double width, const std::array<double, Tool::toolSizes>& thickness);  // |Δ| < 1e-6

size_t fittingGroupCount(const std::vector<int>& groupWidths, int spacing, int moreButtonWidth, int available);
}
```
- `visibleGroups` rules:
  - Hidden → none.
  - Selection mode:
    - Stroke, Width, LineStyle and Opacity are always shown.
    - Fill only if `allClosed`.
    - Corners only if `allCornered`.
    - Heads only if `allLinear`.
    - Order is always shown.
  - Tool mode (the summary comes from a single synthetic look; the controller sets the flags from the kind):
    - same as Selection, but no Order.
    - Heads appear only when the kind has at least one head (Arrow, DoubleArrow).
- `fittingGroupCount` returns the largest `n` such that the cost of the first `n` groups is ≤ `available`.
  - The cost is `sum(w[0..n)) + spacing*(n-1)` for `n > 0`, and 0 for `n == 0`.
  - When `n < size`, add the "⋯" button: `moreButtonWidth`, plus `spacing` if `n > 0`.
  - Return `size` when everything fits without "⋯". The result may be 0 (only "⋯" is shown).

- [ ] **Step 1: Write the failing tests**
  - `ApplyEditSkipsInapplicableFields`: corners on an Ellipse → unchanged; heads on a Rectangle → unchanged; heads on an Arrow → applied.
  - `ApplyEditForcesOpaqueStrokeAndClampsOpacity`: colour `#ff000080` gives alpha 255; opacity 1.7 gives 1.
  - `ApplyEditRemovesAndSetsFill`: `fill = std::optional<Color>{}` removes the fill; `fill = Color(0x00ff0080)` sets it.
  - `SummarizeUniformAndMixed`: two rectangles that differ only in width → `width` empty, `color` engaged, `allCornered` true. Rectangle + ellipse → `allClosed` true, `allCornered` false. Rectangle + arrow → `allClosed` and `allLinear` both false.
  - `VisibleGroupsPerContext`:
    - rectangles → Stroke, Fill, Width, LineStyle, Corners, Opacity, Order;
    - arrows → Stroke, Width, LineStyle, Heads, Opacity, Order;
    - rectangle + arrow → Stroke, Width, LineStyle, Opacity, Order;
    - Tool mode with Arrow kind → Stroke, Width, LineStyle, Heads, Opacity.
  - `WidthPresetMatching`: the exact table values give S/M/L; anything else gives nullopt.
  - `FittingGroupCount`: widths {40,40,40}, spacing 4, more 30.
    - available 128 → 3 (all fit: 40+40+40+8);
    - 127 → 2 (40+40+4 + 4+30 = 118 ≤ 127);
    - 117 → 1;
    - 33 → 0 (only "⋯", 30 ≤ 33).
- [ ] **Step 2:** Run `--gtest_filter='ShapeStyleModel*'` and confirm FAIL.
- [ ] **Step 3:** Implement.
- [ ] **Step 4:** Run all of `test-units`: PASS.
- [ ] **Step 5:** Commit `feat(shapes): style-row model (summary, edits, groups, overflow)`.

### Task 4: Applying edits — selection (one undo step) and Shape tool defaults; controller

**Files:**
- Modify: `src/core/undo/ShapeStyleUndoAction.{h,cpp}`. Entries store `ShapeLook` before and after (colour included). Update the phase-1 callers.
- Modify: `src/core/control/tools/EditSelection.{h,cpp}` and `EditSelectionContents.{h,cpp}`
- Modify: `src/core/control/ToolHandler.{h,cpp}`
- Create: `src/core/control/shapestyle/ShapeStyleController.{h,cpp}`. `Control` owns it (`std::unique_ptr`) and exposes `getShapeStyleController()`.
- Test: `test/unit_tests/control/ShapeStyleApplyTest.cpp`. Use the same fixture style as phase 1's `ShapeEditing` tests, which build selection contents without a window.

**Interfaces:**
- Consumes: Task 3 `ShapeStyleEdit`, `ShapeLook`, `applyEdit`, `summarize`, `RowMode`. Task 2 setters and `toolShapeSettingsChanged`.
- Produces:
  ```cpp
  // EditSelectionContents: changes only ELEMENT_SHAPE elements; returns nullptr if nothing changed
  UndoActionPtr applyShapeStyleEdit(const xoj::shapestyle::ShapeStyleEdit& edit);
  // EditSelection: calls the above, adds the undo action to the UndoRedoHandler, updates bounds + repaints
  void applyShapeStyleEdit(const xoj::shapestyle::ShapeStyleEdit& edit);
  // ToolHandler: edits the Shape tool (shapeTool()), never the pen
  void applyShapeStyleEdit(const xoj::shapestyle::ShapeStyleEdit& edit);
  class ShapeStyleController {
  public:
      explicit ShapeStyleController(Control* control);
      struct State { xoj::shapestyle::RowMode mode; xoj::shapestyle::ShapeStyleSummary summary; std::optional<ArrowHead> toolHeadStyle; };
      State state() const;                       // Selection if the selection holds ≥1 shape, else Tool if the active tool is TOOL_SHAPE, else Hidden
      void apply(const xoj::shapestyle::ShapeStyleEdit& edit);   // routes by state().mode; Hidden → no-op
      void setStateListener(std::function<void()> cb);           // the bar subscribes
      void notifyChanged();                                       // called by Control's listener hooks
  };
  ```
- `ToolHandler::applyShapeStyleEdit` maps each field to existing setters:
  - `color` → `setColor` of the Shape tool. Make sure this does not trigger `changeColorOfSelection`. The tool-mode path is only taken when there is no shape selection.
  - `width` → `setSize`, using the matching `WidthPreset`'s `ToolSize`. A width that matches no preset is ignored in tool mode.
  - `lineStyle` → `setLineStyle`.
  - `fill` → `setFill` + `setFillAlpha` + `setShapeFillColor`.
  - `corners`, `opacity` → their setters.
  - `startHead` / `endHead` → `setShapeHeadStyle`, using whichever is not `None`.
- `notifyChanged` is called from:
  - `Control::toolChanged`, `toolColorChanged`, `toolSizeChanged`, `toolFillChanged`, `toolLineStyleChanged` and `toolShapeSettingsChanged`;
  - `Control::undoRedoChanged`;
  - `XournalView::syncSelectionEditTools`, which runs on every selection set and clear.

- [ ] **Step 1: Write the failing tests**
  - `ShapeStyleApply.MixedSelectionChangesOnlyShapes`: a selection of rectangle + stroke + text, with edit `{color=red, width=5}`. The rectangle changes; the stroke's colour/width and the text colour are unchanged.
  - `ShapeStyleApply.OneUndoRestoresEveryShape`: two shapes with different colours and edit `{color, opacity=0.5}`. `undo()` restores both original `ShapeLook`s exactly, and `redo()` reapplies them.
  - `ShapeStyleApply.NoChangeNoUndo`: an edit equal to the current look returns nullptr.
  - `ShapeStyleApply.ToolModeEditsShapeToolOnly`: `ToolHandler::applyShapeStyleEdit({color=blue, opacity=0.5, corners=Sharp})` changes the Shape tool; the pen's colour is unchanged.
  - `ShapeStyleApply.ToolModeWidthPicksPreset`: width equal to the THICK table value → the Shape tool size is `TOOL_SIZE_THICK`.
- [ ] **Step 2:** Run `--gtest_filter='ShapeStyleApply.*'` and confirm FAIL.
- [ ] **Step 3:** Implement. Also re-run the phase-1 `ShapeEditing*` and `*Undo*` tests, since the undo action's entry type changed.
- [ ] **Step 4:** Run all of `test-units`: PASS.
- [ ] **Step 5:** Commit `feat(shapes): apply style-row edits to the selection or the Shape tool`.

### Task 5: The style row widget (`ShapeStyleBar`)

**Files:**
- Create: `src/core/gui/shapestyle/ShapeStyleBar.{h,cpp}`, `src/core/gui/shapestyle/ShapeStylePreview.{h,cpp}` (cairo previews for corners and heads)
- Modify: `ui/main.ui`. Add a second `<child type="top">` to `toolbarView` after `headerBar`: a `GtkRevealer id="shapeStyleRevealer"` with `transition-type` `none`, holding an empty `GtkBox id="shapeStyleSlot"` that `ShapeStyleBar` fills.
- Modify: `src/core/gui/MainWindow.{h,cpp}` (owns `std::unique_ptr<ShapeStyleBar>`, getter)
- Modify: the CSS file the fork uses for header and toolbar styling (grep for `headerToolSlot` in `ui/*.css` or the gresource). The row uses the header bar's background and a 1 px bottom separator, so it reads as a second header row.
- Test: `test/gtk_tests/ShapeStyleBarTest.cpp`; e2e `test/e2e/scenarios_shape_style.py`, registered like `scenarios_shapes.py`.

**Interfaces:**
- Consumes: `ShapeStyleController::state()`, `apply()`, `setStateListener()`; `StyleGroup` and `visibleGroups`; `matchWidthPreset`.
- Produces:
  - `ShapeStyleBar(GtkRevealer* revealer, GtkBox* slot, ShapeStyleController* controller, Palette& palette)`.
  - `void refresh()` reads `state()`, sets `reveal-child` (mode ≠ Hidden), shows the visible groups and sets each control's displayed value. It must not emit edits while syncing: guard with a `syncing` flag. Differing values show as no active toggle, and as an empty label "—" in menu buttons.
  - `GtkWidget* groupWidget(StyleGroup)` is used by Task 6.
  - Widget names, for tests: `shapeStyleRow` and `shapeStyleGroup-<stroke|fill|width|lineStyle|corners|heads|opacity|order>`.
- Groups:
  - **Stroke:** a menu button showing a colour dot. Its popover has the active palette's swatches and "Custom…", which opens the same colour dialog as the palette's custom-colour button.
  - **Fill:** a menu button. Its popover has "None", the palette swatches and a fill-opacity `GtkScale` (0–100 %). Choosing a swatch while the fill is None enables the fill at the scale's value.
  - **Width:** linked toggle buttons S / M / L.
  - **Line style:** linked toggles solid / dashed / dotted, using the existing `xopp-line-style-plain/dash/dot` icons.
  - **Corners:** linked toggles sharp / round, with cairo previews.
  - **Heads:**
    - Selection mode: two menu buttons, Start and End, each listing None / Arrow / Triangle / Dot / Bar with cairo previews drawn by the real `ShapeGeometry` head code.
    - Tool mode: one "Head" menu button listing Arrow / Triangle / Dot / Bar.
  - **Opacity:** a menu button labelled `N %`, with a `GtkScale` 0–100 in steps of 10.
  - **Order:** two buttons, bring to front and send to back, wired to the existing arrange action (`ARRANGE_SELECTION_ORDER` with its front/back targets).
- One undo step per slider gesture. While dragging, update only the label. Commit a single `ShapeStyleEdit` on pointer release, on a keyboard step, or when the popover closes with an uncommitted value.
- An open popover closes on `refresh()` if the mode or the selection changed (Review Focus 3).

- [ ] **Step 1: Write the failing GTK tests (`ShapeStyleBarTest`)**
  - `HiddenWithoutShapes`: mode Hidden → revealer not revealed.
  - `GroupsFollowContext`: with a fake controller state (rectangles), `shapeStyleGroup-heads` is not visible and `-corners` is. With arrows, the reverse.
  - `SyncDoesNotEmitEdits`: refresh with new values → zero `apply()` calls.
  - `PopoverClosesOnTargetChange`: open the opacity popover, change the state's selection, refresh → popover closed and zero `apply()` calls.
  - Give the bar a controller interface it can fake: extract a pure virtual `ShapeStyleSource { state(); apply(); setStateListener(); }`, implemented by `ShapeStyleController`.
- [ ] **Step 2:** Run the GTK tests (command in Global Constraints) and confirm FAIL.
- [ ] **Step 3:** Implement the bar, `ShapeStylePreview`, the `main.ui` revealer and the `MainWindow` ownership.
- [ ] **Step 4:** Run the GTK tests: PASS.
- [ ] **Step 5: e2e scenarios (`scenarios_shape_style.py`, group `shapestyle`)**
  - `shapestyle.row_visibility`:
    - draw a rectangle with the Shape tool → row visible;
    - pen → hidden;
    - select tool + click the rectangle → visible;
    - click empty space → hidden;
    - select only a pen stroke → hidden.
  - `shapestyle.edit_closed_shape`: select a rectangle, then set:
    - Stroke red;
    - Fill swatch;
    - Width L;
    - dashed;
    - sharp corners;
    - opacity 50 %.

    Save. `read_shape` shows every attribute. One Ctrl+Z per change restores the previous value.
  - `shapestyle.edit_arrow_heads`: select an arrow, set Start=Dot and End=Triangle, save → `heads="dot triangle"`.
  - `shapestyle.mixed_selection`: rectangle + arrow + stroke → no Fill, Corners or Heads groups. Set red → both shapes red, the stroke's colour unchanged, one undo restores.
  - `shapestyle.tool_defaults`:
    - with no selection and the Shape tool active, set opacity 50 % and Width S;
    - draw a new rectangle → saved with `opacity="0.5"` and the S width;
    - switch to the pen and draw → the pen stroke has the pen's old width.
  - `shapestyle.palette_still_works`: select a rectangle and click a palette swatch → the shape changes and the row's stroke dot shows the new colour.
  - `shapestyle.opacity_drag_one_undo`: drag the opacity slider across several values in one gesture → exactly one undo step.
- [ ] **Step 6:** Run `scripts/e2e/run-e2e.sh build shapestyle. …`, then `shape.`, `toolbar.` and `canvas.` for regressions, then `npx -y pyright test/e2e`. All PASS, 0 errors.
- [ ] **Step 7:** Commit `feat(ui): shape style row`.

### Task 6: Overflow "⋯", no page jump, docs

**Files:**
- Modify: `src/core/gui/shapestyle/ShapeStyleBar.{h,cpp}`. Add a container widget `XojStyleRowBox` (a `G_DEFINE_TYPE` subclass of `GtkWidget`, in the same files or `StyleRowBox.{h,cpp}`) whose `size_allocate` uses `fittingGroupCount`.
- Modify: `src/core/gui/XournalView.{h,cpp}` or the canvas widget (`GtkXournal` / the scrolled-window owner) for scroll compensation
- Modify: `README.md`, `CHANGELOG.md`
- Test: `test/gtk_tests/ShapeStyleBarTest.cpp`, `test/e2e/scenarios_shape_style.py`

**Interfaces:**
- Consumes: `fittingGroupCount`, `ShapeStyleBar::groupWidget`, `visibleGroups`.
- Overflow:
  - Every group exists twice: in the row, and as a row in the "⋯" popover, built from the same group-builder function and bound to the same state.
  - `XojStyleRowBox::size_allocate` measures the natural widths of the visible row groups (in priority order) and calls `fittingGroupCount`. It shows the first `n` with `gtk_widget_set_child_visible`, so it does not re-queue a resize. It shows "⋯" only when `n` is less than the visible count. The popover rows for groups `≥ n` are visible and the others hidden.
  - `measure` reports minimum width = the "⋯" button width and natural width = all groups. The row therefore never forces the window wider.
- No page jump:
  - When the revealer's `child-revealed` changes, `XournalView` adds the row's allocated height to the vertical scroll adjustment on reveal, or subtracts it on hide, at the next canvas size allocation. The value is clamped to the adjustment bounds.
  - Content near the top therefore keeps its screen position, except at scroll top, where it shifts down by up to the row height (accepted).
  - Implement it as `XournalView::compensateTopInset(int delta)`, called from `ShapeStyleBar`.

- [ ] **Step 1: Write the failing tests**
  - GTK `OverflowMovesLowestPriorityGroups`: rectangle state; allocate the row at 900 px → no "⋯"; at 320 px → "⋯" visible, Order and Opacity hidden in the row and present in the popover, Stroke still in the row.
  - e2e `shapestyle.overflow_narrow`: set the window to 760 px wide and select a rectangle → "⋯" present. Open it and set opacity 50 % → saved `opacity="0.5"`.
  - e2e `shapestyle.no_page_jump`:
    - open a 3-page document and scroll to page 2;
    - note the screen y of a marker stroke;
    - select a shape on page 2 (row appears) → the marker y is unchanged (±1 px);
    - deselect → unchanged.
- [ ] **Step 2:** Run them and confirm FAIL.
- [ ] **Step 3:** Implement.
- [ ] **Step 4:** Run the GTK tests, `shapestyle.`, `shape.`, `canvas.` and `view.` e2e filters, and pyright: PASS.
- [ ] **Step 5: Docs.**
  - README: add one sentence to the Shape tool bullet about the style row.
  - CHANGELOG: one entry ("Style row under the header bar for selected shapes and the Shape tool: stroke, fill, width, line style, corners, arrow heads, opacity, order; narrow windows move the rest into a ⋯ menu").
- [ ] **Step 6:** Commit `feat(ui): style row overflow and stable page position; docs`.
