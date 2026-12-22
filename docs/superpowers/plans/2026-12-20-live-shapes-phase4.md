# Live Shapes — Phase 4 (Endpoint Handles + Binding + Resize Clamp) Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** With a select tool, a selected line or arrow shows a dot on each end instead of the box frame. Dragging a dot moves that end, with undo. An arrow or line end that is dropped near or inside a closed shape binds to it, Excalidraw-style, both while drawing with the Shape tool and while dragging an end. When the shape moves, scales, rotates or grows, the bound end follows live. Phase 4 also carries the phase-3 deferred items: a labelled shape can't be shrunk below its label, labels re-wrap live during a resize, and per-kind interactions replace the closed/linear switch.

**Architecture:**
- **Per-kind selection look.** `xoj::interaction::ElementInteraction` (phase 3) gains three methods:
  - `selectionLook()`: `Frame` (today's box) or `Handles`;
  - `handles()`: the element's own grab points;
  - `beginHandleDrag()`: returns a `HandleDrag` object that owns one gesture.

  `EditSelection` asks the single selected element's interaction and never switches on type. The registry becomes a table indexed by `ShapeKind`.
- **One pick rule.** `pickAt` (phase 3) also ranks handle hits, ahead of element hits. Endpoint dots and, later, phase-5 bend and midpoint handles are `HandleRole`s in the same list. Ends and points outrank midpoints, so a future midpoint never steals an end.
- **Bound ends are derived state.** A linear shape stores `ShapeBinding{target}` per end. A bound end's point is a pure function of:
  - the target's geometry;
  - the neighbouring free point, or the target centres when both ends of a two-point shape are bound.

  `xoj::shape::rerouteBindings(layer)` recomputes the bound ends. Undo needs no record of the follow-up: undoing the target's change and re-deriving gives back exactly the old points. A binding whose target is not on the layer is **dormant**: the end stays where it is, and the binding is dropped on save and on copy.
- **One selection transform.** `SelectionTransform` is the transform that finalising a selection applies: move, scale about a corner, rotate about the centre. It is extracted from `EditSelectionContents::makeMoveEffective` and reused by:
  - the resize clamp;
  - the live label preview (transformed clones instead of the stretched bitmap);
  - the live follow of bound arrows that are not in the selection;
  - double-click hits on a selection that has been scaled or rotated but not finalised yet.
- Binding geometry is in a GTK-free header (`model/ShapeBinding`), like `ShapeHitTest`.

**Tech Stack:** C++20, GTK 4.10+ / libadwaita 1.4+, Cairo/Pango, GoogleTest (`test-units`, `test-gtk-integration`), Python e2e (strict pyright).

**Spec:** `docs/superpowers/specs/2026-12-19-live-shapes-design.md`. Phase 4 covers:
- §6, the endpoint part and the resize-clamp ruling;
- §7 binding;
- the "Endpoints + binding" bullet under "Phases";
- the binding attributes of §3.

Phases 1–3 shipped §1–§5 and §8–§11. Read §6, §7 and §3 first. Phase 5 (curves: bend points, midpoint handles, the Path group) and phase 6 (elbow arrows) must slot in without changing phase-4 call sites.

**Routing:** Opus medium for the design-heavy Tasks 1 (interaction API), 4 (binding gestures), 5 (selection transform, clamp, live preview) and 6 (follow, release, undo). Sonnet medium for Tasks 2, 3 and 7. Reviews use Sonnet.

**Owner notes, binding for this phase:**
- Original request: "for the arrow and line i need to able to click and change the start and end of the line / arrow ; finally for the arrow i want to able to make it to able to drag it (when create or edit) and if it around a shape it should bind into it (just like excalidraw) so when i move the shape the end which is bind to the shape will move together"
- "make sure to do a interface or super class like behaviour so we can do a custom logic of select on various tool like the arrow tool should appear difference from image or rectangle; if we hard code everything it can be hard to extended" — Task 1. No `if (type == …)` or `isClosed()` branches in selection code; a new look is a new interaction.
- Phase-3 ruling (ledger, Task 4 re-review): "Phase 4 (handles) clamps a resize so a labelled shape can't be shrunk below its label (Excalidraw behaviour), which removes the held-open state from scaling entirely." — Task 5.
- Phase-3 ruling R1 still holds: a click on a label's text selects the shape; a click on the empty inside of a hollow shape selects nothing.

## Global Constraints

- Work and commit on `feat/excalidraw-shapes` (fork `Okumans/xournalpp`), and push after each task. There is no per-phase PR. Never upstream, never `master`.
- GTK ≥ 4.10, libadwaita ≥ 1.4. libadwaita ≥ 1.6 APIs need `ADW_CHECK_VERSION` **and** a runtime guard.
- libc++ (Windows ARM): include every std header you use.
- File format stays version 7 (phase-1 rule): the new `start` / `end` attributes on `<shape>` are optional and written only when the end is bound. Phase-3 readers ignore unknown attributes.
- Canvas colours come from `CanvasColors.h` roles; add roles there rather than hard-coding colours. Cursors use standard CSS names only.
- All e2e Python passes `npx -y pyright test/e2e` (strict). clang-format every touched C/C++ file.
- Unit tests: `cmake --build build -j8 && cmake --build build --target test-units -j8 && ./build/test/test-units`. `test-units` is EXCLUDE_FROM_ALL, so a plain build leaves a stale binary.
- GTK tests: `cmake --build build --target test-gtk-integration -j8 && (cd build && WLR_BACKENDS=headless cage -- ./test/test-gtk-integration)`.
- e2e: `scripts/e2e/run-e2e.sh build <filter> --plain --no-video --allow-fail --out /tmp/claude-1000/e2e-<name>`. Run long commands in the foreground only.
- **tmpfs:** `/tmp` is a quota-limited tmpfs, and e2e output directories filled it in phase 3. Delete each e2e `--out` directory after reading its result.
- Every user-visible control has a tooltip and an accessible label. Strings are translatable.
- "Select tools" means `TOOL_SMART_SELECT`, `TOOL_SELECT_RECT`, `TOOL_SELECT_REGION`, `TOOL_SELECT_MULTILAYER_RECT`, `TOOL_SELECT_MULTILAYER_REGION` and `TOOL_SELECT_OBJECT`.
- Out of scope: bend points, midpoint handles, curved paths, the Path group (phase 5); elbow arrows (phase 6). Do not stub them beyond the reserved `HandleRole` values in Task 1.

## Review Focus

1. **Undo consistency.** Bind an arrow, then move, scale and rotate the target and edit its label. Then undo and redo each step in any order. After every step, every bound end sits on its target's outline (±0.01 pt), and the arrow is never left where the target used to be. → Task 6 unit and e2e tests.
2. **Clipboard.** Copy and paste arrow and target together: the copies are bound to each other, and the originals are unchanged. Paste only the arrow: it is unbound. Paste only the target: the original arrow stays bound to the original target. The same holds for Ctrl-drag duplicate, duplicate page and duplicate layer. → Task 3.
3. **Endpoint dots vs everything else.**
   - A dot on top of another element's outline wins.
   - On a short line, the dot nearer to the pointer wins.
   - A press inside the line's bounding box but off the line falls through: Smart Select starts a lasso or picks what is there, and does not move the line.
   - Multi-selections keep the box frame.
   → Tasks 1–2.
4. **Resize clamp.** Shrink a labelled rectangle from each corner and side, rotated and not, alone and in a multi-selection: the handle stops where the label still fits. There is no dead zone when enlarging afterwards, and one undo returns the exact old frame. → Task 5.
5. **Dormant bindings.** Delete the target: the end stays put. Undo: it is bound again. Save and reload while the target is deleted: there is no binding in the file. → Task 6.
6. **Live follow performance.** Drag a target with ten bound arrows at 200 % zoom: the arrows follow every motion event, and only their ranges are repainted. → Task 6 e2e (frame-time smoke check, not a benchmark).

---

### Task 1: Per-kind interactions, selection look and handle API (refactor, behaviour-preserving)

**Files:**
- Modify: `src/core/control/interaction/ElementInteraction.{h,cpp}`:
  - the `ShapeKind` table replaces `shapeInteractionFor`'s `isClosed()` choice;
  - the new look and handle API;
  - a default `HandleDrag::paintFeedback`.
- Modify: `src/core/control/interaction/HitResult.h` (`HitKind::Handle`, `Hit::handle`), `PickAt.{h,cpp}` (handle sets in `PickOptions`)
- Modify: `src/core/control/interaction/ShapeInteraction.{h,cpp}`: `LinearShapeInteraction` splits into `LineInteraction` and `ArrowInteraction`, which share a base class; it is still the Frame look in this task.
- Modify: `src/core/model/ShapeHitTest.cpp`: a shape with opacity 0 is never a Pick or Activate hit.
- Modify: `src/core/control/tools/EditSelection.{h,cpp}`, `SelectionHandles.{h,cpp}`, `CursorSelectionType.h`: the selection asks `interactionFor(single element).selectionLook()`. The Handles path is wired but unused until Task 2.
- Test: `test/unit_tests/control/ElementInteractionTest.cpp`, `PickAtTest.cpp`, `test/unit_tests/model/ShapeHitTestTest.cpp`

**Interfaces (produces):**
```cpp
namespace xoj::interaction {
/// How a selection made of this one element is drawn and grabbed. A multi-selection is always Frame.
enum class SelectionLook {
    Frame,    ///< today's box, resize handles, rotate handle, delete button
    Handles,  ///< the element's handles() and the delete button; no box, no resize or rotate handles
};
enum class HandleRole : std::uint8_t {
    Endpoint,  ///< first or last point of a linear shape (phase 4)
    Point,     ///< reserved: a bend point (phase 5)
    Midpoint,  ///< reserved: the middle of a segment, dragging it inserts a point (phase 5)
};
struct ElementHandle {
    HandleRole role;
    std::size_t index;              ///< point index (Endpoint, Point) or segment index (Midpoint)
    xoj::util::Point<double> pos;   ///< page coordinates
};
struct DragModifiers { bool shift = false, alt = false, ctrl = false; };
struct HandleDragContext { Control& control; XojPageView& view; PageRef page; Layer& layer; double zoom; };

/// One handle gesture. Created on press, fed every motion, then finished or cancelled exactly once.
class HandleDrag {
public:
    virtual ~HandleDrag() = default;
    /// Returns the page range to repaint (old ∪ new extent)
    virtual Range move(double x, double y, DragModifiers mods) = 0;
    /// The undo action for the gesture; nullptr when nothing changed
    virtual UndoActionPtr finish() = 0;
    /// Puts the element back as it was at press; returns the range to repaint
    virtual Range cancel() = 0;
    /// Extra feedback over the page while dragging (Task 4: binding highlight). Default: nothing.
    virtual void paintFeedback(cairo_t* cr, double zoom) const;
};

class ElementInteraction {   // additions
    virtual SelectionLook selectionLook(const Element& e) const;          // default Frame
    virtual std::vector<ElementHandle> handles(const Element& e) const;   // default {}
    virtual std::unique_ptr<HandleDrag> beginHandleDrag(Element& e, const ElementHandle& h,
                                                        const HandleDragContext& ctx) const;  // default nullptr
};

// HitResult.h
enum class HitKind { None, Outline, Interior, Handle };
struct Hit { /* … */ std::size_t handle = 0; };   ///< index into the HandleSet's handles for HitKind::Handle

// PickAt.h
constexpr double HANDLE_HIT_RADIUS_PX = 10.0;      ///< screen pixels, divided by zoom
struct HandleSet { const Element* element; std::span<const ElementHandle> handles; };
struct PickOptions { bool interior = false; std::span<const HandleSet> handles = {}; };
}
```
- `pickAt` checks `options.handles` before any layer.
  - A handle within `HANDLE_HIT_RADIUS_PX / zoom` is a `Handle` hit.
  - Endpoint and Point handles outrank Midpoint handles whenever both are in range. Within one rank, the nearest handle wins.
  - The returned `Picked.element` is the handle set's element.
  - With no handle hit, the layer search runs as today.
- Registry: `interactionFor` keeps the `ElementType` switch, the one place that may switch on type. Shapes resolve through `constexpr std::array<const ElementInteraction*, SHAPE_KIND_COUNT>`:
  - Rectangle, Diamond and Ellipse map to `ClosedShapeInteraction`;
  - Line maps to `LineInteraction`;
  - Arrow maps to `ArrowInteraction`.

  A static_assert covers every `ShapeKind`.
- `EditSelection`:
  - `getSelectionTypeForPos`, `paint` and `getPaintBoundsInView` branch only on `SelectionLook`, never on element type.
  - For `Handles`:
    - `SelectionHandles::computeLayout` gets a variant that lays out only the delete button and the extent;
    - element handles are painted by role through one `SelectionHandles::paintHandleDot(cr, role, hovered)` painter (Endpoint: a 10 px white-faced dot with a `Selection`-role ring);
    - hits go through `pickAt(handles)` first, then the delete button, then `pickAt` on the element itself for `CURSOR_SELECTION_MOVE`;
    - anything else is `CURSOR_SELECTION_NONE`, so the press falls through to the page.
  - New `CURSOR_SELECTION_HANDLE`; `EditSelection` remembers which handle was pressed.
- Opacity 0: `xoj::shape::hitTest` returns `Hit::none()` for every purpose when `style.opacity == 0`. Lasso and box select still pick the shape (deferred phase-3 nit; ruling 12).
- `HitContext::tool` stays reserved; update its comment to say phase 5 may use it.

- [ ] **Step 1: Failing tests.**
  - `ElementInteraction.KindTable`: Rectangle, Diamond and Ellipse map to one implementation; Line and Arrow map to two different implementations, neither of them the closed one. Every `ShapeKind` has an entry.
  - `ElementInteraction.DefaultLookIsFrame`: stroke, text, image, TeX, link, rectangle, line and arrow give `Frame` and no handles (lines switch in Task 2).
  - `PickAt.HandleBeatsOutline`: a handle 3 px from the press and a stroke outline at 0 pt → the handle wins.
  - `PickAt.EndpointOutranksMidpoint`: an Endpoint at 8 px and a Midpoint at 2 px → the Endpoint wins (phase-5 guard).
  - `PickAt.HandleRadiusIsScreenPixels`: 9 px at zoom 2 hits; 11 px misses.
  - `ShapeHitTest.OpacityZeroIsNotClickable`: the outline, the fill and the label text all give None.
- [ ] **Step 2:** Confirm FAIL. **Step 3:** Implement.
- [ ] **Step 4:** Run unit tests, GTK tests, e2e `shape.`, `select.`, `selection_controls`, `text.` and `fork.`, and pyright. All PASS with no e2e changes.
- [ ] **Step 5:** Commit `refactor(select): per-kind interactions with selection look and handle API`.

### Task 2: Endpoint handles for lines and arrows; drag an end with undo

**Files:**
- Modify: `src/core/control/interaction/ShapeInteraction.{h,cpp}`: the linear base returns `SelectionLook::Handles`, one `Endpoint` handle per end, and an `EndpointDrag`.
- Create: `src/core/undo/ShapeGeometryUndoAction.{h,cpp}`, a generic before/after snapshot for N shapes. Task 3 adds bindings to the snapshot; phase 5 reuses it for bend points.
- Modify: `src/core/control/tools/EditSelection.{h,cpp}`:
  - `bake()` applies a pending transform to the contents without leaving the selection;
  - handle drag dispatch in `mouseDown`, `mouseMove` and `mouseUp`;
  - bounds are refreshed after a drag.
- Modify: `src/core/gui/inputdevices/PenInputHandler.cpp` only if the `CURSOR_SELECTION_HANDLE` press path needs it. Cursor: `pointer` on hover, `grabbing` while dragging.
- Test: `test/unit_tests/control/ShapeEditingTest.cpp`, a new `test/unit_tests/undo/ShapeGeometryUndoActionTest.cpp`, a new `test/gtk_tests/control/EndpointHandleTest.cpp`, e2e `test/e2e/scenarios_shape_endpoints.py`

**Interfaces:**
```cpp
struct ShapeGeometry {                     // model/ShapeTypes.h or ShapeGeometry.h
    xoj::shape::Frame frame;               // closed shapes
    std::vector<xoj::util::Point<double>> points;   // linear shapes
    bool operator==(const ShapeGeometry&) const = default;
};
// Shape
ShapeGeometry getGeometry() const;
void setGeometry(const ShapeGeometry& g);  // exact restore, no growth (replaces restoreFrame in Task 5)

class ShapeGeometryUndoAction: public UndoAction {
public:
    ShapeGeometryUndoAction(const PageRef& page, Layer* layer, std::string text);
    void add(Shape* s, ShapeGeometry before, ShapeGeometry after);
    bool empty() const;
};
```
- An endpoint drag on a single selected line, arrow or double arrow:
  - moves that point only; the other end and the label (re-laid out at the new midpoint) follow from the model;
  - Shift snaps the angle about the other end in 15° steps, as at creation (`placeLinear`);
  - grid snapping goes through `SnapToGridInputHandler`;
  - Alt has no effect;
  - Ctrl is reserved for Task 4.
- A drag of less than 1 screen pixel adds no undo step. Escape or a sequence cancel calls `HandleDrag::cancel`.
- Before a handle drag, and after every gesture of a `Handles`-look selection, `EditSelection::bake()` applies the pending transform. Element coordinates are then page coordinates, so handles are drawn exactly at the points.
  - During a body drag the handles are drawn through the live transform (Task 5's `SelectionTransform`; in this task, through the translation only).
  - `bake()` records nothing: the move or rotate undo action was already added on `mouseUp`.
- After the drag, the selection's box and `originalBounds` are recomputed from the element. The delete button follows the new bounding box.
- The box resize, rotate and keyboard scale paths are unchanged for `Frame` looks. Keyboard scale (`scaleSelection`) still works on a single line.

- [ ] **Step 1: Failing tests.**
  - `ShapeGeometryUndoAction.UndoRedoExact`: two arrows, both ends changed → undo restores both, redo re-applies, and `getText` is "Move end point".
  - GTK `EndpointHandle.SingleLineShowsTwoDotsNoFrame`: a selected line → look Handles, two handles at the points; `getSelectionTypeForPos` at a point gives HANDLE, at the body gives MOVE, inside the bbox off the line gives NONE.
  - GTK `EndpointHandle.MultiSelectionKeepsFrame`: a line plus a rectangle → Frame.
  - GTK `EndpointHandle.DragAfterUnfinalisedMove`: move the line (no finalise), then drag its end → the end lands under the pointer, and the other end is where the move put it.
  - e2e `shape.endpoint_drag_arrow` (also double arrow and line): drag the end dot → the saved points change and the start is unchanged; Ctrl+Z restores; Ctrl+Y re-applies.
  - e2e `shape.endpoint_press_off_line_falls_through`: with a selected diagonal line, a press inside its bbox but away from it starts a lasso (Smart Select) and the line does not move.
  - e2e `shape.endpoint_shift_snaps_angle`.
- [ ] **Step 2:** Confirm FAIL. **Step 3:** Implement.
- [ ] **Step 4:** Run unit tests, GTK tests, e2e `shape.`, `select.`, `selection_controls` and `fork.`, and pyright: PASS.
- [ ] **Step 5:** Commit `feat(select): drag the ends of lines and arrows`.

### Task 3: Bindings in the model, file format and clipboard; bound ends are derived

**Files:**
- Create: `src/core/model/ShapeBinding.{h,cpp}` (pure geometry, no GTK)
- Modify: `src/core/model/ShapeTypes.h` (`ShapeEnd`, `ShapeBinding`), `Shape.{h,cpp}` (bindings, copy constructor, `clone`, `serialize`, `readSerialized`)
- Modify: `ShapeGeometry` snapshot (Task 2) to include both bindings, so `ShapeGeometryUndoAction` restores them.
- Modify: `src/core/model/ShapeIds.{h,cpp}`: `assignFreshIds` becomes a batch remap.
- Modify: every caller of `assignFreshIds`:
  - `Control.cpp` (duplicate page ~836; clipboard paste ~2878/~2908, called once after the whole batch has been read);
  - `EditSelection::copySelection`;
  - `LayerController.cpp` (duplicate layer).
- Modify: `src/core/control/xojfile/XmlAttrs.h`, `XmlParser.cpp`, `LoadHandler.{h,cpp}` (resolve in `finalizeLayer`), `SaveHandler.cpp`
- Test: a new `test/unit_tests/model/ShapeBindingTest.cpp`, `ShapeTest.cpp`, `test/unit_tests/control/ShapeFileFormatTest.cpp`, `LegacyExportTest.cpp`, a new `test/unit_tests/model/ShapeIdsTest.cpp`, fixture `test/files/shapes-v7.xopp`

**Interfaces (produces):**
```cpp
enum class ShapeEnd : std::uint8_t { Start, End };
struct ShapeBinding {                      // room for a phase-6 fixed point / focus without a format change
    ShapeId target = 0;                    // 0 = unbound
    bool operator==(const ShapeBinding&) const = default;
};
// Shape (linear only; closed shapes always return {})
const ShapeBinding& getBinding(ShapeEnd end) const;
void setBinding(ShapeEnd end, ShapeBinding b);

namespace xoj::shape {
constexpr double BINDING_GAP = 4.0;        // pt beyond the outer edge of the target's stroke (ruling 1)
/// Where an end bound to `target` lies: on the ray from `from` towards the target's centre, where it crosses the
/// target's outline (flattened outline path, so rotation and round corners come for free), moved back towards
/// `from` by BINDING_GAP + target width / 2. If `from` lies inside the target, the crossing on the far side of the
/// centre from `from` is used; if `from` is the centre, `fallbackDir` gives the direction.
xoj::util::Point<double> boundPoint(const Shape& target, xoj::util::Point<double> from,
                                    xoj::util::Point<double> fallbackDir = {1, 0});
/// Finds binding targets by id. A layer scan by default; Task 6 adds one that also sees transformed selection clones.
class BindingTargets {
public:
    virtual ~BindingTargets() = default;
    virtual const Shape* find(ShapeId id) const = 0;   ///< nullptr = dormant
};
class LayerBindingTargets final: public BindingTargets { /* scans one layer's closed shapes with opacity > 0 */ };
/// Recomputes the bound ends of `linear` from its targets; returns whether a point changed
bool reroute(Shape& linear, const BindingTargets& targets);
/// reroute() for every linear shape on the layer; returns the union of the changed shapes' old and new extents
Range rerouteBindings(Layer& layer, const BindingTargets& targets);
/// Clears every binding of `shapes` whose target is not in `targets` (dormant), e.g. before copying
void dropDormant(const std::vector<Shape*>& shapes, const BindingTargets& targets);
/// Fresh ids for every shape in the batch. Bindings to shapes in the batch follow the new ids; bindings to
/// anything outside the batch are dropped. The single place ids are regenerated (replaces assignFreshIds).
void remapIds(const std::vector<Element*>& batch);
}
```
- Which point a bound end is computed from:
  - one end bound: the adjacent point (the other end; in phase 5, the neighbouring bend point);
  - both ends of a two-point shape bound: each end lies on the segment between the two target centres.

  So a bound end never depends on itself, and rerouting twice is a no-op (idempotent).
- A shape can't bind both of its ends to the same target (ruling 7). `setBinding` asserts it; the gestures (Task 4) never request it.
- File format: `<shape … start="<hex id>" end="<hex id>">`, in the same hex format as `id`.
  - Written only for a bound end whose target is on the same layer; a dormant binding is not written.
  - On load, `finalizeLayer` resolves bindings after the whole layer is read. A binding to a missing id, to a non-closed shape, to itself, or a second binding to the same target is dropped, and the end keeps its stored point.
  - Then `rerouteBindings` runs. The stored points are the last derived values, so a phase-3 reader still sees a sensible arrow.
- Clipboard: `serialize` and `readSerialized` carry both bindings (validated). Paste calls `remapIds` once on the whole pasted batch, as do Ctrl-drag duplicate, duplicate page and duplicate layer. Copy calls `dropDormant` on the copied shapes first.
- Legacy and `.xoj` export: unchanged. Shapes flatten to strokes at their stored points, and no binding is written. A test pins this.

- [ ] **Step 1: Failing tests.**
  - `ShapeBinding.RayHitsOutline`: for a rectangle, a diamond and an ellipse, each axis-aligned and rotated 30°, and `from` at four compass points → the point lies on the outline offset by gap + w/2 (±1e-6), on the segment from `from` to the centre.
  - `ShapeBinding.FromInsideAndAtCentre`.
  - `ShapeBinding.BothEndsUseCentres`: moving the start target changes only the points on the centre-to-centre segment; rerouting twice is a no-op.
  - `ShapeBinding.DormantKeepsPoint`: the target is missing → the point is unchanged and the binding is kept in memory.
  - `ShapeIds.RemapKeepsInternalBindings`: arrow and target in the batch → new ids, and the arrow is bound to the new target id.
  - `ShapeIds.RemapDropsExternal`: only the arrow → unbound.
  - `ShapeFileFormat.BindingRoundTrips`: start and end bound, a rotated target, a double arrow.
  - `ShapeFileFormat.BindingToMissingOrSelfDropped`.
  - `ShapeFileFormat.DormantNotWritten`.
  - `LegacyExport.BoundArrowFlattensAtStoredPoints`.
  - `Shape.BindingSurvivesCloneAndSerialize`.
- [ ] **Step 2:** Confirm FAIL. **Step 3:** Implement and update the fixture.
- [ ] **Step 4:** Run `test-units`, GTK tests, e2e `file.`, `shape.` and `fork.`: PASS.
- [ ] **Step 5:** Commit `feat(shapes): arrow and line bindings in the model, file format and clipboard`.

### Task 4: Bind while drawing and while dragging an end

**Files:**
- Modify: `src/core/control/interaction/HitResult.h` (`HitPurpose::Bind`), `ShapeInteraction.cpp` (closed shapes answer `Bind`; others return None)
- Create: `src/core/control/interaction/BindCandidate.{h,cpp}`: a thin wrapper over `pickAt` with `HitPurpose::Bind` on the current layer, excluding the dragged shape.
- Modify: `src/core/control/tools/ShapeToolHandler.{h,cpp}`, `src/core/view/overlays/ShapePreviewView.{h,cpp}`
- Modify: `EndpointDrag` in `ShapeInteraction.cpp`, which implements `paintFeedback`
- Create: `src/core/view/BindHighlight.{h,cpp}`, one painter shared by the Shape tool preview and the endpoint drag.
- Modify: `src/core/control/settings/CanvasColors.{h,cpp}` and `ThemePreset.cpp`: `CanvasRole::BindTarget` follows the accent and has no settings widget (`widgetId = nullptr`).
- Test: `test/unit_tests/control/PickAtTest.cpp`, `ShapeToolHandlerTest.cpp`, `test/gtk_tests/control/EndpointHandleTest.cpp`, e2e `test/e2e/scenarios_shape_binding.py`

**Interfaces:**
```cpp
namespace xoj::interaction {
constexpr double BIND_SNAP_PX = 10.0;   // screen pixels from the outline, divided by zoom (ruling 2)
struct BindCandidate { const Shape* target; xoj::util::Point<double> landing; };
/// The closed shape an end at (x, y) would bind to: pointer inside it, or within BIND_SNAP_PX of its outline.
/// Nearest outline wins, then topmost; an opaque fill hides shapes behind it (pickAt's occlusion rule).
std::optional<BindCandidate> findBindCandidate(const Layer& layer, double x, double y, double zoom,
                                               const Shape* exclude, ShapeId otherEndTarget,
                                               xoj::util::Point<double> adjacent);
}
```
- `HitPurpose::Bind` is answered by `ClosedShapeInteraction::hitTest`:
  - a hit when the point is inside the shape or within `BIND_SNAP_PX / zoom` of its outline;
  - `distance` = the distance to the outline, also when the point is inside, so the inner of two nested shapes wins;
  - opacity-0 shapes never bind.

  All other interactions return None for Bind. A future bindable kind implements this; no caller changes.
- Shape tool, Line / Arrow / Double arrow kinds:
  - the press point looks for a start candidate and each motion for an end candidate;
  - the preview shows the bound geometry live (`boundPoint`), with the highlight on each candidate;
  - on release the shape is inserted with its bindings and derived points, in the same `InsertUndoAction` as today;
  - Ctrl held at release, or during the motion, suppresses binding for the end being placed;
  - grid snapping applies only to an end with no candidate;
  - closed kinds never bind.
- Endpoint drag (Task 2's `EndpointDrag`):
  - a candidate binds the end (the bound point is shown live) and is highlighted;
  - with no candidate, or with Ctrl, the end is unbound at release;
  - an end that was bound and is dropped on the same target stays bound.
  - The snapshot in `ShapeGeometryUndoAction` holds the bindings, so one undo restores the point and the old binding together.
- Highlight (ruling 5):
  - the candidate's outline, expanded by the gap, is stroked 3 px wide on screen in `BindTarget` at 50 % alpha;
  - a 6 px dot is drawn at the landing point.

  Both are painted by `BindHighlight` in view pixels, so they look the same at every zoom.
- The shape recogniser's arrows and lines never bind (ruling 11).

- [ ] **Step 1: Failing tests.**
  - `PickAt.BindNearestOutlineNestedShapes`: a press inside a small box that sits inside a big box → the small box; 8 px outside a box → that box; 12 px outside → none; an opacity-0 box → none; a stroke or a text box → none.
  - `ShapeToolHandler.ArrowBindsBothEnds`: drag from inside box A to 5 px off box B → two bindings; the points lie on the outlines.
  - `ShapeToolHandler.CtrlSuppressesBinding`.
  - `ShapeToolHandler.SameTargetTwiceBindsOnce`.
  - GTK `EndpointHandle.DragOntoShapeBindsAndUndo`: drag a free end onto a box → bound; undo → free, at the old point.
  - GTK `EndpointHandle.DragAwayUnbinds`.
  - e2e `shape.bind_while_drawing` (screenshot shows the highlight mid-drag), `shape.bind_endpoint_drag`, `shape.bind_ctrl_suppresses`, `shape.line_binds_too`.
- [ ] **Step 2:** Confirm FAIL. **Step 3:** Implement.
- [ ] **Step 4:** Run unit tests, GTK tests, e2e `shape.`, `select.`, `canvas.` and `fork.`, and pyright: PASS.
- [ ] **Step 5:** Commit `feat(shapes): arrows and lines bind to shapes while drawing and editing`.

### Task 5: Selection transform — resize clamp, live label re-layout, double-click on a transformed selection

**Files:**
- Create: `src/core/control/tools/SelectionTransform.{h,cpp}` (no GTK)
- Modify: `src/core/control/tools/EditSelectionContents.{h,cpp}`:
  - `makeMoveEffective` applies a `SelectionTransform`;
  - vector preview clones during a resize.
- Modify: `src/core/control/tools/EditSelection.{h,cpp}`: clamp in `mouseMove` (both `scaleShift` calls) and in `scaleSelection`.
- Modify: `src/core/model/Shape.{h,cpp}`:
  - drop `unfittedHeight`, `getUnfittedHeight` and `restoreFrame` (replaced by `setGeometry`, Task 2);
  - `scale` works on the visible frame;
  - add `scaledFrame` and `labelFits`.
- Modify: `src/core/undo/ShapeLabelUndoAction.{h,cpp}` and `ShapeStyleUndoAction.{h,cpp}`: `Geometry` becomes `ShapeGeometry`.
- Modify: `src/core/control/tools/TextEditor.cpp`, `src/core/gui/PageView.cpp` (the double-click on a selection, ~940–952)
- Test: a new `test/unit_tests/control/SelectionTransformTest.cpp`; rewrite `ShapeLabelScaleUndoTest.cpp`; `ShapeTest.cpp`, `ShapeLabelUndoActionTest.cpp`, `ShapeStyleApplyTest.cpp`; GTK `test/gtk_tests/control/ShapeLabelEditTest.cpp`; e2e `scenarios_shape_labels.py`

**Interfaces:**
```cpp
/// What finalising the selection does to every element, as one value: move, then scale about (sx0, sy0) in the
/// selection's rotated frame, then rotate about (rx, ry). makeMoveEffective is apply() on each element.
struct SelectionTransform {
    double mx = 0, my = 0;
    bool scale = false; double sx0 = 0, sy0 = 0, fx = 1, fy = 1;
    bool rotate = false; double rx = 0, ry = 0, angle = 0;
    bool restoreLineWidth = false;
    void apply(Element& e) const;
    bool isIdentity() const;
};
SelectionTransform EditSelectionContents::transformFor(const Rectangle<double>& bounds,
                                                       const Rectangle<double>& snappedBounds) const;

// Shape (closed)
xoj::shape::Frame scaledFrame(double x0, double y0, double fx, double fy, double rotation) const;  // no growth
bool labelFits(const xoj::shape::Frame& f) const;   // true without a label

/// Clamps a resize factor so that every labelled closed shape keeps its label inside. `transformAt(f)` is the
/// transform for factor f on the dragged axis/axes. Bisection on |f| between the request and 1 (always fits, by the
/// grow-to-fit invariant), sign kept; 24 iterations.
double clampScaleForLabels(std::span<const Shape* const> labelled, double requested,
                           const std::function<SelectionTransform(double)>& transformAt);
```
- **Clamp (spec §6 phase-4 ruling).**
  - Every scale entry is clamped: corner and side drags, mirrored drags and keyboard `scaleSelection`. The handle stops where the most constraining labelled shape still fits.
  - Height is the constraint. Shrinking the width makes the text taller, so a width drag stops when the re-wrapped text no longer fits the height.
  - A labelled shape can't be mirrored through zero (ruling 13). A selection with no labelled closed shape is not clamped.
- **unfittedHeight decision.** It is **not persisted, and it is removed from the model.** With the clamp, scaling never forces growth, so `scale` by f and then by 1/f is exact on the visible frame.
  - The remaining growths, from a label edit or a row label size change, are undone by their own actions' `ShapeGeometry` snapshots.
  - This also removes the enlarge dead zone after a label grew the box.
  - `Shape::scale` keeps calling `growToFitLabel` as a safety net. If a path ever bypasses the clamp, the invariant holds and only that undo is approximate. Document this at `scale`.
- **Live label re-layout.** During a resize drag of a selection that holds a labelled shape and at most `PREVIEW_VECTOR_LIMIT = 256` elements, `EditSelectionContents::paint`:
  - draws clones of all selected elements with the current `SelectionTransform` applied (vector, rebuilt on each motion), instead of the stretched bitmap;
  - labels re-wrap exactly as they will on release.

  Moves, rotations and bigger selections keep the bitmap.
- **Double-click on a scaled or rotated selection that is not finalised yet.** `PageView` builds the transformed clones (`transformFor(...)` and `apply`), runs `pickAt` on them with `{.interior = true}`, and maps the found clone back to the original by index. This replaces the translation-only `origx/origy` correction.
- `makeMoveEffective` must give bit-identical results to today for strokes, text and images: a regression test compares both.

- [ ] **Step 1: Failing tests.**
  - `SelectionTransform.MatchesMakeMoveEffective`: random move + scale + rotate on a stroke, a text, a rectangle and an arrow → the same geometry as the old code path (±1e-9).
  - `SelectionTransform.ClampStopsAtLabel`: a 100×60 rectangle with a 3-line label, bottom handle dragged to f = 0.2 → clamped f, where `labelFits` is true at f and false at f − 1e-3. The same for a width drag, a corner drag, 30° rotated, and a two-shape multi-selection (the most constraining one wins).
  - `Shape.ScaleRoundTripExactAfterLabelGrowth`: the label grows h 20→52; scale ×1.5 → 78; scale ×1/1.5 → 52 (replaces the old held-open tests).
  - `ShapeLabelUndoAction` and `ShapeStyleApply` tests are updated to `ShapeGeometry`; their behaviour is unchanged.
  - GTK `ShapeLabelEdit.DoubleClickOnScaledUnfinalisedSelection`: scale a labelled shape ×2 (no finalise), then double-click inside its new area outside its old area → the label editor opens.
  - e2e `shape.resize_clamped_by_label`: drag the bottom handle far up → the saved height ≥ the label fit height, and a screenshot mid-drag shows wrapped, unsquashed text.
- [ ] **Step 2:** Confirm FAIL. **Step 3:** Implement.
- [ ] **Step 4:** Run unit tests, GTK tests, e2e `shape.`, `select.`, `selection_controls`, `shapestyle.`, `text.` and `fork.`, and pyright: PASS.
- [ ] **Step 5:** Commit `feat(select): labelled shapes resist shrinking below their label; live re-wrap while resizing`.

### Task 6: Bound ends follow live; release rules; undo consistency

**Files:**
- Create: `src/core/control/tools/BindingFollower.{h,cpp}`, the live follow during a selection gesture.
- Modify: `src/core/control/tools/EditSelection.{h,cpp}`:
  - collect followers on `mouseDown`;
  - update them on `mouseMove`, and in `moveSelection` for keyboard moves;
  - unbind rule on `mouseUp`;
  - reroute after `finalizeSelection`.
- Modify: `src/core/undo/UndoRedoHandler.cpp`: after `addUndoAction`, `undo` and `redo`, reroute the layers of `action.getPages()` and rerender the returned ranges. Builder's call: a small `UndoRedoHandler` post-action hook owned by `Control`, so `undo/` does not include view code.
- Modify: `src/core/control/tools/TextEditor.cpp` (label commit) and `EditSelectionContents::applyShapeStyleEdit` only if the hook does not already cover them; it should, since both add an undo action.
- Test: a new `test/unit_tests/control/BindingFollowTest.cpp`, a new `test/gtk_tests/control/BindingFollowGtkTest.cpp`, e2e `scenarios_shape_binding.py`

**Interfaces:**
```cpp
/// Bound shapes outside an active selection that must follow it live
class BindingFollower {
public:
    /// Followers: linear shapes on `layer`, not in the selection, with an end bound to a selected shape
    BindingFollower(Layer& layer, std::span<const Element* const> selected);
    /// Reroutes followers against clones of the selected targets transformed by `t`; returns the range to repaint
    Range update(const SelectionTransform& t);
    /// The selection left the page: followers return to their points at mouseDown (their targets are gone)
    Range restore();
    bool empty() const;
};
class SelectionBindingTargets final: public BindingTargets { /* layer + transformed clones of selected shapes */ };
```
- **Follow (spec §7).** Bound ends follow live during move, resize and rotate drags, and during keyboard moves:
  - the followers' points are written under the document lock on each motion, and only their old ∪ new ranges are rerendered;
  - the selection itself still paints from its bitmap or the Task-5 clones;
  - at finalize the reroute hook recomputes from the real geometry, which gives the same values.
  - Label growth, row style edits and undo/redo all follow through the hook.
  - Following adds **no undo record**: the ends are derived (see Architecture). One Ctrl+Z restores the target, and the reroute restores the arrow.
- **Release.**
  - (a) Dragging an end away is done in Task 4.
  - (b) When a move, scale or rotate of a selection (mouse or keyboard) contains a linear shape, each of its ends bound to a shape *outside* the selection is unbound on `mouseUp`. This is recorded as a `ShapeGeometryUndoAction` grouped with the Move/Scale/Rotate action (`GroupUndoAction`), so one undo rebinds it. An arrow selected together with its target stays bound and moves rigidly.
  - (c) Deleting, erasing, cutting, or moving the target to another layer or page leaves the binding **dormant**: the end stays where it was, undo brings the binding back with the target, and save and copy drop it (Task 3). No removal site changes (ruling 4).
- While the selection is dragged onto another page, followers `restore()` to their press points. If it is dropped there, their bindings are dormant.
- Bindings never cross layers or pages. `LayerBindingTargets` only sees the arrow's own layer.

- [ ] **Step 1: Failing tests.**
  - `BindingFollow.UndoRedoEverySequence`: arrow A→B. For each sequence of {move B, scale B, rotate B, label-grow B, row width B} followed by undo/redo in every order (generated, at most 4 steps), every bound end equals `boundPoint` (±0.01 pt) after each step.
  - `BindingFollow.BodyMoveUnbindsOneUndo`: move the arrow alone → both ends unbound; one undo → bound again and back in place.
  - `BindingFollow.ArrowWithTargetStaysBound`: select the arrow and A (not B) and move them → the end on A stays bound and the start on B is unbound.
  - `BindingFollow.DeleteTargetDormant`: delete B → the end point is unchanged and the binding is dormant; undo → active again; save → no `end=` attribute.
  - GTK `BindingFollowGtk.LiveDuringDrag`: during a synthetic move drag of the target (before mouseUp) the arrow's end is already on the moved outline.
  - e2e `shape.bind_follow_move`, `shape.bind_follow_resize_rotate`, `shape.bind_undo_redo`, `shape.bind_delete_target_keeps_end`, `shape.bind_copy_paste_both`, `shape.bind_copy_paste_arrow_only`, `shape.bind_ten_arrows_smoke`.
- [ ] **Step 2:** Confirm FAIL. **Step 3:** Implement.
- [ ] **Step 4:** Run unit tests, GTK tests, e2e `shape.`, `select.`, `selection_controls`, `labels`, `shapestyle.`, `file.`, `eraser` and `fork.`, and pyright: PASS.
- [ ] **Step 5:** Commit `feat(shapes): bound arrow ends follow their shapes, with undo`.

### Task 7: Docs and a full e2e sweep

**Files:**
- Modify: `README.md`, `CHANGELOG.md` (80 columns), `docs/superpowers/specs/2026-12-19-live-shapes-design.md`: record the owner's answers to the rulings below, replacing "(phase 4 default, to confirm)".
- Modify: `test/e2e`, only for flakes found by the sweep.

- [ ] **Step 1:** README: one sentence on dragging line and arrow ends, and binding to shapes (Ctrl to avoid).
- [ ] **Step 2:** CHANGELOG:
  - endpoint handles;
  - binding while drawing and editing; follow; dormant release;
  - resize clamp for labelled shapes and the live re-wrap;
  - opacity-0 shapes are no longer clickable;
  - the double-click fix on a scaled selection.
- [ ] **Step 3:** Full e2e run (split local / okucachy as in phase 3). Retry flakes alone, and record the counts in the ledger.
- [ ] **Step 4:** Commit `docs(shapes): phase 4 endpoint handles, binding and resize clamp`.

---

## Rulings to confirm with the owner

The spec is silent on these, or leaves them to the builder. The plan implements the recommended default; a different answer changes only the named task.

1. **Binding gap** — 4 pt beyond the outer edge of the target's stroke: 4 + half the target's stroke width, measured from the outline centreline. The gap is in page units, so it prints the same at any zoom. Excalidraw uses about 5 px at 100 %. (Task 3)
2. **Snap distance** — inside the shape, or within 10 screen pixels of its outline, at any zoom. With nested candidates, the nearest outline wins, then the topmost. (Task 4)
3. **Lines bind too, not only arrows** — yes, per spec Goal 4 and §7 ("linear shape"). Excalidraw binds only arrows; say so if you want arrows only. (Task 4)
4. **Deleted, erased, cut or moved-away target** — the end stays where it was, and the binding stays *dormant* while the target is gone.
   - Undo brings the binding back with the target.
   - A dormant binding is dropped on save, on copy, and when that end is dragged.
   - If the target comes back to the layer (undo, or moved back), the end re-attaches.

   The spec said the release is "recorded in that action's undo". The visible behaviour is the same except for move-away-and-back, and no delete or erase site needs binding code. (Task 6)
5. **Highlight look** — the target's outline, expanded by the gap, is stroked 3 px wide on screen in the accent colour (new `BindTarget` canvas role) at 50 % alpha, with a 6 px accent dot where the end will land. (Task 4)
6. **Aim** — a bound end aims at the target's centre (spec §7). With both ends bound, the arrow runs along the line between the two centres. Excalidraw's off-centre "focus" or fixed-point binding is deferred. (Task 3)
7. **Both ends on the same shape** — not allowed: the second end stays free. This needs curves to look right. (Tasks 3–4)
8. **Moving, scaling or rotating an arrow without its target** — both of its outside-bound ends unbind (spec rule (b) for a drag, extended to scale, rotate and keyboard moves). An arrow moved together with its target stays bound. (Task 6)
9. **Selected line or arrow look** — two white-faced endpoint dots with an accent ring, plus the usual delete button at the top-right of the line's bounding box. There is no box, no rotate handle and no resize handles. A press inside the bounding box but off the line falls through (it does not move the line). (Tasks 1–2)
10. **Endpoint-drag modifiers** — Shift snaps the angle about the other end in 15° steps; the grid snap applies; Ctrl suppresses binding. A candidate target beats the grid. (Tasks 2, 4)
11. **Shape recogniser arrows and lines** — they never bind; only the Shape tool and endpoint drags do. (Task 4)
12. **Opacity-0 shapes** — they can't be clicked and are never binding targets; lasso and box select still pick them. (Task 1)
13. **Resize clamp** — the label's height is the only constraint (width shrinking stops when the re-wrapped text no longer fits the height). A labelled shape can't be flipped by dragging through zero. In a multi-selection, the most constraining shape stops the whole selection. (Task 5)
14. **Live re-wrap preview cap** — a vector preview for resize drags of up to 256 selected elements when a labelled shape is among them. Above that, the old stretched bitmap is used. (Task 5)

Decided in this plan, not an owner question: **`unfittedHeight` is not persisted and is removed from the model** (Task 5). The clamp makes scaling exactly invertible on the visible frame. Label growth is undone by its own geometry snapshot. Reloaded files lose nothing.

## Deferred

To **phase 5** (curves):
- bend points, midpoint handles (`HandleRole::Point` / `Midpoint` are reserved), point removal;
- curved/sharp paths and the Path group in the style row;
- legacy export cutting the line around a linear label (phase-3 deferral): flattening is reworked for curves anyway;
- self-binding (both ends on one shape), which needs a curved path.

To **phase 6** (elbow arrows, optional):
- elbow routing between bound shapes;
- off-centre "focus" or fixed-point binding (ruling 6), which elbows need. `ShapeBinding` has room for it without a format version bump.

Not planned (spec non-goals or out of scope):
- binding to strokes, text, images or LaTeX;
- binding across layers or pages;
- bindings in the Lua plugin API;
- bindings in the legacy and `.xoj` exports (they flatten as today).

Folded into phase 4 from the phase-3 deferred list:
- the resize clamp, the live label re-layout and the `unfittedHeight` decision (Task 5);
- the per-kind selection look and handles, and the per-ShapeKind interaction table (Tasks 1–2);
- the opacity-0 outline click (Task 1);
- the double-click on an unapplied scaled or rotated selection (Task 5).
