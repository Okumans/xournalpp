# Live Shapes — Phase 1 Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Shapes drawn with a new Shape tool stay editable `Shape` objects (rectangle, diamond, ellipse, line, arrow, double arrow), are saved in `.xopp` format 7, and can be exported to a legacy format-6 `.xopp` as plain strokes.

**Architecture:** A new element type `ELEMENT_SHAPE` (`model/Shape`) stores what the shape is (kind, frame or points, style, id) and derives a cached flattened outline from pure geometry functions (`model/ShapeGeometry`). A new `TOOL_SHAPE` with its own settings replaces the pen's rectangle/ellipse/arrow/line drawing types; a `ShapeToolHandler` creates shapes. Every element-type switch in the code gains a shape case.

**Tech Stack:** C++20, GTK 4.10+ / libadwaita 1.4+, Cairo, CMake/Ninja, GoogleTest, Python e2e harness (`scripts/e2e/run-e2e.sh`, strict pyright).

**Spec:** `docs/superpowers/specs/2026-12-19-live-shapes-design.md` (phase 1 = §1–§5, §9, §11 and the phase-1 bullet of "Phases"). Read it before starting.

## Global Constraints

- PRs go to `Okumans/xournalpp`, base `dev` (`gh pr create --repo Okumans/xournalpp --base dev`). Never upstream, never `master`.
- GTK ≥ 4.10, libadwaita ≥ 1.4; libadwaita ≥ 1.6 APIs need `ADW_CHECK_VERSION` **and** a runtime `adw_get_minor_version()` guard.
- Windows ARM builds with libc++: include every std header you use.
- `DEV_FILE_FORMAT_VERSION` goes 6 → 7; the legacy export writes 6.
- No plain-stroke fallback is stored alongside shapes in format 7.
- Cursors: standard CSS cursor names only (#165). Canvas colours: add roles to `CanvasColors.h`, never hard-code (#163).
- All e2e Python passes `npx -y pyright test/e2e` (strict).
- clang-format every touched C/C++ file (CI checks it).
- Build/test: `cmake --build build && ./build/test/test-units` (ENABLE_GTEST=ON is already set in `build`); e2e: `scripts/e2e/run-e2e.sh build <filter> --plain --no-video --allow-fail --out /tmp/claude-1000/e2e-<name>`.
- Out of scope for phase 1: style row, labels, endpoint handles, binding, curves (later phases). Do not stub UI for them.

## Review Focus

1. **Old settings with the pen in rectangle/arrow mode** (and stylus-button configs set to a shape drawing type): first launch must not crash, the pen draws freehand, the Shape tool starts on that kind. → test in Task 6.
2. **Opening a format-6 file** (every existing user file) loads exactly as before, no shapes, no warnings. → test in Task 4.
3. **Copy-paste a shape twice into the same document**: the two pastes get different ids, and saving then loading keeps three distinct shapes. → test in Task 7.
4. **Selecting shapes together with strokes and changing colour / size / line style / fill from the existing toolbar**: both kinds change, one undo step reverts both. → test in Task 7.
5. **Zero-size shape** (click without drag with the Shape tool): nothing is inserted, no undo step. → test in Task 8.

---

### Task 1: Shape value types and outline geometry

**Files:**
- Create: `src/core/model/ShapeTypes.h`, `src/core/model/ShapeTypes.cpp`
- Create: `src/core/model/ShapeGeometry.h`, `src/core/model/ShapeGeometry.cpp`
- Test: `test/unit_tests/model/ShapeGeometryTest.cpp`

**Interfaces:**
- Produces (`ShapeTypes.h`, global namespace like the rest of `model/`):
  ```cpp
  enum class ShapeKind : uint8_t { Rectangle, Diamond, Ellipse, Line, Arrow };
  enum class ShapeCorners : uint8_t { Sharp, Round };
  enum class ArrowHead : uint8_t { None, Arrow, Triangle, Dot, Bar };
  using ShapeId = uint64_t;            // 0 = unassigned
  struct ShapeStyle {
      double width = 1.41;
      LineStyle lineStyle{};           // model/LineStyle.h
      std::optional<Color> fill;       // nullopt = no fill; alpha = fill opacity
      ShapeCorners corners = ShapeCorners::Round;
      ArrowHead startHead = ArrowHead::None;
      ArrowHead endHead = ArrowHead::None;
      bool operator==(const ShapeStyle&) const = default;
  };
  constexpr bool isClosedKind(ShapeKind k);   // Rectangle, Diamond, Ellipse
  std::string_view toString(ShapeKind); std::optional<ShapeKind> shapeKindFromString(std::string_view);
  std::string_view toString(ShapeCorners); std::optional<ShapeCorners> shapeCornersFromString(std::string_view);
  std::string_view toString(ArrowHead); std::optional<ArrowHead> arrowHeadFromString(std::string_view);
  ShapeId newShapeId();                // random non-zero 64-bit (std::mt19937_64 seeded from std::random_device, function-local static)
  ```
  String values (also the file-format values): `rectangle diamond ellipse line arrow`, `sharp round`, `none arrow triangle dot bar`.
- Produces (`ShapeGeometry.h`, `namespace xoj::shape`):
  ```cpp
  using P = xoj::util::Point<double>;
  struct Frame { P centre; double width = 0, height = 0, angle = 0; };   // angle in radians, closed shapes
  struct OutlinePath { std::vector<P> pts; bool closed = false; bool fillable = false; };
  auto closedOutline(ShapeKind, const Frame&, ShapeCorners) -> OutlinePath;            // closed=true, fillable=true
  auto linearOutline(const std::vector<P>& pts, ArrowHead start, ArrowHead end, double strokeWidth)
          -> std::vector<OutlinePath>;   // [0] = body (open), then one path per head
  auto frameCorners(const Frame&) -> std::array<P, 4>;   // TL, TR, BR, BL after rotation
  auto fitFrame(const std::array<P, 4>& corners) -> Frame;  // inverse of frameCorners; skew is dropped
  double distanceToOutline(const std::vector<OutlinePath>&, P p);
  bool containsPoint(const OutlinePath& closedPath, P p);   // even-odd
  ```

- [ ] **Step 1: Write the failing tests** (`ShapeGeometryTest.cpp`, GoogleTest)

```cpp
TEST(ShapeGeometry, RectangleSharpHasFourCornersAtFrame) {
    auto o = xoj::shape::closedOutline(ShapeKind::Rectangle, {{100, 50}, 40, 20, 0}, ShapeCorners::Sharp);
    ASSERT_EQ(o.pts.size(), 4u); EXPECT_TRUE(o.closed); EXPECT_TRUE(o.fillable);
    EXPECT_NEAR(o.pts[0].x, 80, 1e-9); EXPECT_NEAR(o.pts[0].y, 40, 1e-9);
    EXPECT_NEAR(o.pts[2].x, 120, 1e-9); EXPECT_NEAR(o.pts[2].y, 60, 1e-9);
}
TEST(ShapeGeometry, RoundRectangleStaysInsideFrame)   // every pt within [80,120]x[40,60] ± 1e-9, more than 4 pts
TEST(ShapeGeometry, DiamondVerticesAreEdgeMidpoints)  // 4 pts: (100,40) (120,50) (100,60) (80,50) for Sharp
TEST(ShapeGeometry, EllipsePointsLieOnEllipse)        // ((x-100)/20)^2 + ((y-50)/10)^2 ≈ 1 (±1e-6) for all pts, ≥ 32 pts
TEST(ShapeGeometry, RotatedFrameRotatesOutline)       // angle = π/2, Sharp rectangle: pts[0] == (110, 30)
TEST(ShapeGeometry, FitFrameInvertsFrameCorners)      // fitFrame(frameCorners(f)) == f for f = {{3,4}, 10, 6, 0.7}
TEST(ShapeGeometry, ArrowHasBodyAndOneHead)           // linearOutline({{0,0},{100,0}}, None, Arrow, 2): size 2; head tip at (100,0)
TEST(ShapeGeometry, DoubleArrowHasTwoHeads)           // start=Arrow,end=Arrow → size 3
TEST(ShapeGeometry, TriangleAndDotHeadsAreFillable)   // head paths fillable && closed for Triangle and Dot; Arrow/Bar not fillable
TEST(ShapeGeometry, DistanceToOutline)                // rectangle above: distance from (100,40) is 0, from (100,30) is 10
TEST(ShapeGeometry, ContainsPoint)                    // (100,50) inside, (130,50) outside
TEST(ShapeTypes, StringRoundTrip)                     // every enum value: fromString(toString(v)) == v; fromString("bogus") == nullopt
TEST(ShapeTypes, NewShapeIdIsNonZeroAndVaries)        // 100 ids, none 0, all distinct
```

- [ ] **Step 2: Run to verify failure**

Run: `cmake --build build 2>&1 | tail -5`
Expected: compile errors, `ShapeGeometry.h` not found.

- [ ] **Step 3: Implement** `ShapeTypes.{h,cpp}` and `ShapeGeometry.{h,cpp}` with the signatures above.
  - Round corners: radius = `min(width, height) * 0.25`, quarter circles flattened at 8 segments each (rectangle); diamond round = corners cut by the same ratio with a quadratic arc flattened at 6 segments.
  - Ellipse: 64 points.
  - Arrowhead size and opening angle: move the four-regime algorithm out of `ArrowHandler::createShape` (`src/core/control/tools/ArrowHandler.cpp:22-55`) into a file-local `headSize(lineLength, strokeWidth, doubleEnded)` and reuse it unchanged. `Arrow` = open two-leg polyline, `Triangle` = closed filled triangle, `Dot` = closed circle of diameter `3*strokeWidth` (16 pts), `Bar` = segment perpendicular to the line, length `4*strokeWidth`.
  - Distance = min over all segments of point-segment distance.

- [ ] **Step 4: Run tests**

Run: `cmake --build build && ./build/test/test-units --gtest_filter='ShapeGeometry.*:ShapeTypes.*'`
Expected: all PASS.

- [ ] **Step 5: Commit** `feat(model): shape value types and outline geometry`

---

### Task 2: `Shape` element

**Files:**
- Create: `src/core/model/Shape.h`, `src/core/model/Shape.cpp`
- Modify: `src/core/model/Element.h:34` (add `ELEMENT_SHAPE` after `ELEMENT_LINK`)
- Test: `test/unit_tests/model/ShapeTest.cpp`

**Interfaces:**
- Consumes: Task 1 types.
- Produces:
  ```cpp
  class Shape: public Element, public AudioContent {
  public:
      Shape();   // ELEMENT_SHAPE, kind Rectangle, empty; used by deserialisation and the loader
      static auto makeClosed(ShapeKind, const xoj::shape::Frame&, Color, const ShapeStyle&) -> std::unique_ptr<Shape>;
      static auto makeLinear(ShapeKind, std::vector<xoj::util::Point<double>> pts, Color, const ShapeStyle&) -> std::unique_ptr<Shape>;
      // both factories assign newShapeId()
      ShapeKind getKind() const;  bool isClosed() const;
      ShapeId getId() const;      void setId(ShapeId);
      const xoj::shape::Frame& getFrame() const;  void setFrame(const xoj::shape::Frame&);        // closed only (xoj_assert)
      const std::vector<xoj::util::Point<double>>& getPoints() const;  void setPoints(std::vector<xoj::util::Point<double>>);  // linear only
      const ShapeStyle& getStyle() const;  void setStyle(const ShapeStyle&);
      void setColor(Color) override;
      auto getOutline() const -> const std::vector<xoj::shape::OutlinePath>&;   // cached, rebuilt lazily after any setter
      // Element overrides:
      const xoj::util::Point<double>& getOrigin() const override;   // closed: frame centre; linear: first point
      void move(double dx, double dy) override;
      void scale(double x0, double y0, double fx, double fy, double rotation, bool restoreLineWidth) override;
      void rotate(double x0, double y0, double th) override;
      double distanceTo(double x, double y) const override;   // filled closed shape: 0 inside
      bool isInSelection(ShapeContainer*) const override;      // all outline points contained
      auto clone() const -> ElementPtr override;               // keeps the id (undo and selection rely on identity)
      void serialize(ObjectOutputStream&) const override;      // object name "Shape"
      void readSerialized(ObjectInputStream&) override;
  protected:
      void calcSize() const override;   // bounding box = outline bounds padded by width/2
  };
  ```
  The kind for a double arrow is `Arrow` with `startHead = endHead = Arrow`.

- [ ] **Step 1: Write the failing tests**

```cpp
TEST(Shape, ClosedBoundsIncludeHalfWidth)       // rect {{100,50},40,20,0}, width 2 → bbox (79,39)-(121,61)
TEST(Shape, MoveShiftsFrameAndPoints)           // closed centre +dx,+dy; linear every point +dx,+dy
TEST(Shape, RotateAboutPointRotatesFrame)       // rotate(100,50,π/2): angle += π/2, centre unchanged
TEST(Shape, ScaleUnrotatedChangesWidthHeight)   // scale(80,40, 2, 3, 0, false): width 80, height 60, centre (120,70); style.width scaled as Stroke::scale does
TEST(Shape, ScaleRotatedShapeNeverSkews)        // shape angle π/6, scale fx=2 fy=1 rotation 0: result is a Frame (fitFrame), width/height > 0
TEST(Shape, RestoreLineWidthKeepsWidth)         // restoreLineWidth=true → style.width unchanged
TEST(Shape, DistanceUnfilledInsideIsPositive)   // unfilled rect: distanceTo(100,50) == 10; filled: 0
TEST(Shape, CloneKeepsIdAndState)               // clone has same id, kind, frame, style, colour
TEST(Shape, SerializeRoundTrip)                 // ObjectOutputStream → ObjectInputStream: closed and linear (with heads, fill, dashed lineStyle, audio ts) equal field by field
TEST(Shape, SettersInvalidateOutline)           // getOutline() before/after setFrame differ
```

- [ ] **Step 2: Run to verify failure** — `cmake --build build` fails: `Shape.h` not found.
- [ ] **Step 3: Implement** with the interface above.
  - `scale`: map the four `frameCorners` through the selection transform (scale `fx, fy` about `(x0, y0)` in the frame rotated by `rotation`), then `fitFrame`. Linear: map every point. Line width scaling follows `Stroke::scale` exactly (`src/core/model/Stroke.cpp`, the `restoreLineWidth` branch).
  - `serialize`: `writeObject("Shape")`, then `Element::serialize`, `AudioContent` fields as `Stroke::serialize` does, then id, kind, frame or points, style; `endObject()`.
- [ ] **Step 4: Run** `./build/test/test-units --gtest_filter='Shape.*'` → PASS.
- [ ] **Step 5: Commit** `feat(model): Shape element`

---

### Task 3: Rendering

**Files:**
- Create: `src/core/view/ShapeView.h`, `src/core/view/ShapeView.cpp`
- Modify: `src/core/view/ElementView.cpp` (add `case ELEMENT_SHAPE`)
- Test: `test/unit_tests/view/ShapeViewTest.cpp`

**Interfaces:**
- Consumes: `Shape::getOutline()`, `Shape::getStyle()`, `Element::getColor()`.
- Produces: `class xoj::view::ShapeView { explicit ShapeView(const Shape*); void draw(const Context&) const; }` (same shape as `StrokeView`).

- [ ] **Step 1: Write the failing test** — render onto a 200×100 `CAIRO_FORMAT_ARGB32` image surface with an identity `Context`:
  - `ShapeView.DrawsStrokeColourOnOutline`: red rectangle `{{100,50},100,50,0}`, width 4, no fill → pixel (50,50) is red (±10 per channel), pixel (100,50) is transparent.
  - `ShapeView.FillsWithFillColour`: same with `fill = 0x800000ff` (half-opaque blue) → pixel (100,50) has blue > 100 and alpha ≈ 128 (±10).
  - `ShapeView.DashedLineStyleLeavesGaps`: horizontal `Line` (0,50)-(200,50), width 4, dashed `LineStyle` → along y=50 both coloured and transparent pixels exist.
- [ ] **Step 2: Run** → fails (no `ShapeView`).
- [ ] **Step 3: Implement** `ShapeView::draw`: fill fillable closed paths first (fill colour incl. alpha), then stroke every path with round caps/joins, `style.width`, dashes from `style.lineStyle` (use the same dash application helper `StrokeView` uses, `StrokeViewHelper`), colour = element colour. Fillable head paths (Triangle, Dot) are filled with the stroke colour. Add the `ELEMENT_SHAPE` case to `ElementView::drawElement`.
- [ ] **Step 4: Run** `--gtest_filter='ShapeView.*'` → PASS.
- [ ] **Step 5: Commit** `feat(view): draw shapes`

---

### Task 4: File format 7 — save and load

**Files:**
- Modify: `CMakeLists.txt:339` (`DEV_FILE_FORMAT_VERSION 7`)
- Modify: `src/core/control/xojfile/XmlTags.h` (add `SHAPE` before `ENUMERATOR_COUNT`, name `u8"shape"` at the matching index)
- Modify: `src/core/control/xojfile/XmlAttrs.h` (add `ID_STR "id"`, `KIND_STR "kind"`, `CORNERS_STR "corners"`, `HEADS_STR "heads"`, `ANGLE_STR "angle"`, `W_STR "w"`, `H_STR "h"`; reuse existing `COLOR_STR`, `WIDTH_STR`, `STYLE_STR`, `FILL_STR`, `X_COORD_STR`, `Y_COORD_STR`, `TIMESTAMP`/`AUDIO_FILENAME` attrs)
- Modify: `src/core/control/xojfile/SaveHandler.{h,cpp}` (new `virtual void visitShape(XmlNode* layer, const Shape* s);`, called from `visitLayer` for `ELEMENT_SHAPE`; new `virtual int fileFormatVersion() const { return FILE_FORMAT_VERSION; }` used at `SaveHandler.cpp:87`)
- Modify: `src/core/control/xojfile/DocumentBuilderInterface.h`, `XmlParser.{h,cpp}`, `LoadHandler.{h,cpp}`
- Test: `test/unit_tests/control/ShapeFileFormatTest.cpp`; fixture `shapes-v7.xopp` in the directory `GET_TESTFILE` resolves to.

**Interfaces:**
- Format (one element per shape, inside `<layer>`):
  - closed: `<shape id="<16 hex digits>" kind="rectangle" color="#rrggbbaa" width="1.41" [style="<StrokeStyle::formatStyle>"] [fill="#rrggbbaa"] corners="round" x="<centre x>" y="<centre y>" w="…" h="…" angle="<radians>" [ts="…" fn="…"]/>`
  - linear: `<shape id="…" kind="arrow" color="…" width="…" [style] heads="none arrow">x0 y0 x1 y1 …</shape>` (points as text content, like `<stroke>`).
- Builder:
  ```cpp
  virtual void addShape(std::unique_ptr<Shape> shape) = 0;           // shape fully built except linear points
  virtual void setShapePoints(std::vector<xoj::util::Point<double>> pts) = 0;
  virtual void finalizeShape() = 0;
  ```
- Loader rules: unknown `kind` → `g_warning` and skip the element; missing `id` → `newShapeId()`; linear shape with < 2 points → skip with `g_warning`.

- [ ] **Step 1: Write the failing tests**
  - `ShapeFileFormat.SaveLoadRoundTrip`: a document with one page, one layer holding a filled round rectangle, a sharp diamond, an ellipse, a dashed line, an arrow, and a double arrow; save with `SaveHandler` to a temp `.xopp`, load with `LoadHandler`; every shape equals the original (kind, id, frame/points within 1e-6, style, colour).
  - `ShapeFileFormat.WritesVersion7`: the saved XML's root has `fileversion="7"`.
  - `ShapeFileFormat.LoadsFixture`: `shapes-v7.xopp` (hand-written, one of each kind) loads to 6 `ELEMENT_SHAPE` elements.
  - `ShapeFileFormat.Version6FileUnchanged` (Review Focus 2): load the existing `test1.xoj`-style fixtures already used by `LoadHandlerTest.cpp`; element count and types are identical to before the change, and no shape elements appear.
  - `ShapeFileFormat.UnknownKindSkipped`: `kind="hexagon"` → layer has 0 elements, load succeeds.
- [ ] **Step 2: Run** → fail.
- [ ] **Step 3: Implement** save (`visitShape`) and load (`XmlParser::parseShapeTag`, text content via the same point parser strokes use, `LoadHandler` implementing the three builder methods by adding to the current layer).
- [ ] **Step 4: Run** `--gtest_filter='ShapeFileFormat.*:LoadHandler*'` → PASS.
- [ ] **Step 5: Commit** `feat(xojfile): save and load shapes, format version 7`

---

### Task 5: Legacy export

**Files:**
- Create: `src/core/control/xojfile/LegacyXoppExportHandler.{h,cpp}`
- Create: `src/core/model/ShapeFlatten.{h,cpp}`
- Modify: `src/core/control/jobs/ExportParameters.h` (add `EXPORT_XOPP_LEGACY` after `EXPORT_XOJ`)
- Modify: `src/core/control/jobs/CustomExportJob.cpp` (branch like `EXPORT_XOJ`, using `LegacyXoppExportHandler`)
- Modify: `src/core/gui/dialog/ExportDialog.cpp` (`readFormat` case 4), `ui/exportSettings.ui` (5th item of `cbtExportFormat`: "Xournal++ legacy (shapes as strokes)"), `src/core/control/Control.cpp` (`getFileType`: `EXPORT_XOPP_LEGACY` → `xoj::FileTypes::XOPP`; also the switch near `Control.cpp:2423`)
- Test: `test/unit_tests/control/LegacyExportTest.cpp`

**Interfaces:**
- `auto xoj::shape::flattenToElements(const Shape&) -> std::vector<ElementPtr>;` — order: for a filled closed shape, first a filled closed `Stroke` (tool PEN, colour = fill colour with alpha 255, `fill` = fill alpha, width = `min(style.width, 0.5)`), then one `Stroke` per outline path in the element colour, `style.width`, `style.lineStyle`; fillable head paths get `fill = 255`. Audio fields copied to the first stroke. (Phase 3 adds the label → `Text`.)
- `class LegacyXoppExportHandler: public SaveHandler` overrides `fileFormatVersion()` → `6` and `visitShape` → for each element of `flattenToElements`, call `visitStroke` (via a new `XmlPointNode` added to the layer).

- [ ] **Step 1: Write the failing tests**
  - `LegacyExport.FlattenUnfilledRectangleIsOneClosedStroke`: 1 element, `ELEMENT_STROKE`, first point == last point.
  - `LegacyExport.FlattenFilledShapeIsFillThenOutline`: 2 strokes, first has `getFill() == fillAlpha` and colour = fill RGB.
  - `LegacyExport.FlattenArrowIsBodyPlusHead`: 2 strokes.
  - `LegacyExport.WritesVersion6WithoutShapeTags`: export a doc with each kind; XML root `fileversion="6"`, no `<shape`, stroke count = sum of flatten sizes; reloading gives only strokes.
- [ ] **Step 2: Run** → fail.
- [ ] **Step 3: Implement.**
- [ ] **Step 4: Run** `--gtest_filter='LegacyExport.*'` → PASS.
- [ ] **Step 5: Commit** `feat(export): legacy .xopp export with shapes flattened to strokes`

---

### Task 6: The Shape tool (model, settings, actions, migration)

**Files:**
- Modify: `src/core/control/ToolEnums.h/.cpp`: `TOOL_SHAPE = 27` before `TOOL_END_ENTRY`; `TOOL_SPECS` entry `{TOOL_SHAPE, "shape", N_("Shape"), TOOL_CAP_COLOR | TOOL_CAP_SIZE | TOOL_CAP_FILL | TOOL_CAP_LINE_STYLE, Colors::black, PEN_THICKNESS, false, false, false, false, true, true, true, false, true}` (isDrawing, singlePage, supportsTapFilter); remove `TOOL_CAP_RULER | TOOL_CAP_RECTANGLE | TOOL_CAP_ELLIPSE | TOOL_CAP_ARROW | TOOL_CAP_DOUBLE_ARROW` from `PEN_CAPS` and `HIGHLIGHTER_CAPS`. Update `ui/mainmenubar.xml` targets if it enumerates tool numbers (comment at `ToolEnums.h:65`).
- Create: `src/core/control/ShapeToolKind.h` — 
  ```cpp
  enum class ShapeToolKind : uint8_t { Rectangle, Diamond, Ellipse, Line, Arrow, DoubleArrow };
  struct ShapeToolKindSpec { ShapeToolKind kind; ShapeKind shape; ArrowHead start, end; std::string_view name; const char* label; const char* icon; Action action; };
  const ShapeToolKindSpec& getShapeToolKindSpec(ShapeToolKind);
  std::optional<ShapeToolKind> shapeToolKindFromString(std::string_view);
  ```
  Names `rectangle diamond ellipse line arrow doubleArrow`; icons `draw-rect draw-diamond draw-ellipse draw-line draw-arrow draw-double-arrow`; actions `TOOL_DRAW_RECTANGLE`, `TOOL_DRAW_DIAMOND` (new), `TOOL_DRAW_ELLIPSE`, `TOOL_DRAW_LINE`, `TOOL_DRAW_ARROW`, `TOOL_DRAW_DOUBLE_ARROW`.
- Modify: `src/core/control/Tool.h/.cpp` (fields used only by `TOOL_SHAPE`: `ShapeToolKind shapeKind = Rectangle; ShapeCorners shapeCorners = Round; std::optional<Color> shapeFillColor;`)
- Modify: `src/core/control/ToolHandler.{h,cpp}`: `void setShapeKind(ShapeToolKind); ShapeToolKind getShapeKind() const; ShapeStyle currentShapeStyle() const;` (style from the Shape tool: thickness, line style, fill = `shapeFillColor` or tool colour, with `fillAlpha` when fill enabled, corners, heads from the kind); persist `shapeKind`, `shapeCorners`, `shapeFillColor` in the existing settings block (`ToolHandler.cpp:360-460`).
- Modify: `src/core/enums/Action.enum.h` (add `TOOL_DRAW_DIAMOND` next to `TOOL_DRAW_RECTANGLE`), `src/core/control/actions/ActionProperties.h` (replace `ActionPropDrawingTypes` for the six shape actions with `ActionPropShapeKind<ShapeToolKind>`: callback = `ctrl->selectTool(TOOL_SHAPE)` + `setShapeKind`; state = active tool is `TOOL_SHAPE` and kind matches; keep `ActionPropDrawingTypes` for recogniser, coordinate system, spline), `src/core/control/Control.cpp:1303-1316` (enable/state logic for the six actions follows the Shape tool), `BareKeyShortcuts.cpp` and the default shortcut table (diamond gets no default key), `ActionBackwardCompatibilityLayer.cpp` (keep old names mapping).
- Modify: settings load path for migration (in `ToolHandler::loadSettings`, after reading the pen/highlighter `drawingType`): a pen or highlighter whose drawing type is `RECTANGLE/ELLIPSE/ARROW/DOUBLE_ARROW/LINE` → set its drawing type to `DRAWING_TYPE_DEFAULT` and, if this is the first such tool found, `setShapeKind` to the matching kind. Stylus-button configs (`ButtonConfig`) with those drawing types: switch their tool to `TOOL_SHAPE` if `ButtonConfig` can hold it, else reset to default drawing type (builder's call, logged with `g_message`).
- Delete: `RectangleHandler.*`, `EllipseHandler.*`, `ArrowHandler.*`, `RulerHandler.*` after Task 8 replaces them (do it in Task 8's commit).
- Test: `test/unit_tests/control/ShapeToolTest.cpp` (extend `ToolEnumsTest.cpp` only for the spec table assertion).

- [ ] **Step 1: Write the failing tests**
  - `ShapeTool.SpecHasDrawingCaps`: `getToolSpec(TOOL_SHAPE)` has COLOR, SIZE, FILL, LINE_STYLE, `isDrawing`.
  - `ShapeTool.PenLostShapeCaps`: pen and highlighter caps lack RECTANGLE/ELLIPSE/ARROW/DOUBLE_ARROW/RULER, still have SPLINE, RECOGNIZER.
  - `ShapeTool.KindPersists`: set kind `Diamond`, corners `Sharp`, fill colour; save settings, load into a fresh `ToolHandler`; values equal.
  - `ShapeTool.MigratesPenRectangleMode` (Review Focus 1): settings XML with pen `drawingType="rectangle"` → pen drawing type DEFAULT, Shape kind Rectangle, no crash. Same for highlighter `arrow` → kind Arrow when pen had none.
  - `ShapeTool.CurrentStyleForDoubleArrow`: kind DoubleArrow → `startHead == endHead == Arrow`.
  - `ShapeTool.ColourIsIndependentOfPen`: set colour while Shape tool active; pen colour unchanged.
- [ ] **Step 2: Run** → fail.
- [ ] **Step 3: Implement.** Add `xopp-draw-diamond.svg` to all four icon themes in `ui/icons*/hicolor/scalable/actions/`, drawn to match the neighbouring `xopp-draw-rect.svg` of each theme (same stroke width, viewBox, colours).
- [ ] **Step 4: Run** `--gtest_filter='ShapeTool.*:ToolEnums*'` and full unit suite → PASS.
- [ ] **Step 5: Commit** `feat(tools): dedicated Shape tool with its own settings`

---

### Task 7: Shapes through selection, clipboard, undo, eraser and the rest

**Files (each gets an explicit `ELEMENT_SHAPE` case):**
- Modify: `src/core/control/tools/EditSelectionContents.cpp` (`setSize`, `setColor`, `setFill`, `setLineStyle` and the `ELEMENT_TEXT || ELEMENT_STROKE` check near line 265)
- Create: `src/core/undo/ShapeStyleUndoAction.{h,cpp}`
- Modify: `src/core/control/Control.cpp` (clipboard paste factory near line 2816: `name == "Shape"`; paste and `duplicatePage` reassign ids)
- Create: `src/core/model/ShapeIds.{h,cpp}`
- Modify: `src/core/control/tools/EraseHandler.cpp` (shapes deleted whole)
- Modify: `src/core/plugin/luapi_application.h` (element type name `"shape"`, no crash)
- Check and add a case or a commented no-op to every other hit of `grep -rn "ELEMENT_STROKE\|ELEMENT_TEXT\b\|ELEMENT_LINK\|dynamic_cast<Stroke\*>\|dynamic_cast<Text\*>" src/core` (including `ClipboardHandler.cpp`, `SearchControl.cpp`, `XournalView.cpp`, `PageView.cpp`, `GeometryToolInputHandler.cpp`, `undo/*`). A shape must never hit an `xoj_assert(false)` or silently become something else.
- Test: `test/unit_tests/control/ShapeEditingTest.cpp`

**Interfaces:**
- `void xoj::shape::assignFreshIds(const std::vector<Element*>& elements);` — gives every `Shape` in `elements` a new `newShapeId()`. (Phase 4 extends it to remap bindings among the same set; keep it the single place ids are regenerated.)
- `class ShapeStyleUndoAction: public UndoAction { ShapeStyleUndoAction(const PageRef&, Layer*); void add(Shape*, ShapeStyle before, ShapeStyle after); }` — undo/redo swap styles and repaint.
- `EditSelectionContents::setSize/setFill/setLineStyle` return a `GroupUndoAction` when both strokes and shapes changed, otherwise the single action. Size for shapes uses the **Shape tool's** thickness for the chosen `ToolSize` (from Task 6: `ToolHandler::getTool(TOOL_SHAPE).getThickness(size)`). Fill for shapes: `fill = enabled ? Color(currentColour with alpha = fillAlpha) : nullopt`.
- Eraser: a shape whose `distanceTo(x, y) <= eraserHalfSize` is removed whole, recorded the way `ERASER_TYPE_DELETE_STROKE` records whole-stroke deletion (`EraseHandler.cpp:80`), for every eraser type that goes through `EraseHandler`.

- [ ] **Step 1: Write the failing tests**
  - `ShapeEditing.MixedSelectionColourOneUndo` (Review Focus 4): selection with a stroke and a shape; `setColor(red)` changes both; one undo restores both.
  - `ShapeEditing.MixedSelectionSizeAndLineStyleOneUndo`: same for `setSize(TOOL_SIZE_THICK)` and dashed `setLineStyle`.
  - `ShapeEditing.FillOnShape`: `setFill(128)` gives `style.fill->alpha == 128`; undo → `nullopt`.
  - `ShapeEditing.PasteTwiceGivesDistinctIds` (Review Focus 3): serialise a selection with one shape, paste twice through the same code path `Control` uses (extract the per-element loop into `static std::vector<ElementPtr> readPastedElements(ObjectInputStream&)` in `Control.cpp`, or test via `assignFreshIds`); three shapes, three distinct ids; save→load keeps three.
  - `ShapeEditing.EraserDeletesWholeShape`: erase at a point on the outline → layer no longer contains the shape, no stroke added; undo restores the same shape object id.
- [ ] **Step 2: Run** → fail.
- [ ] **Step 3: Implement.**
- [ ] **Step 4: Run** `--gtest_filter='ShapeEditing.*'` and the full `./build/test/test-units` → PASS.
- [ ] **Step 5: Commit** `feat: shapes work with selection styling, clipboard, undo and eraser`

---

### Task 8: Creating shapes on the canvas

**Files:**
- Create: `src/core/control/tools/ShapeToolHandler.{h,cpp}` (replaces `BaseShapeHandler` subclasses for these kinds)
- Create: `src/core/view/overlays/ShapeToolView.{h,cpp}` — if the name clashes with the existing `xoj::view::ShapeToolView` used by `BaseShapeHandler`, name the new one `ShapePreviewView`.
- Modify: `src/core/gui/PageView.cpp:611-650` (dispatch `TOOL_SHAPE` → `ShapeToolHandler`; remove the pen cases for LINE/RECTANGLE/ELLIPSE/ARROW/DOUBLE_ARROW)
- Modify: `src/core/control/shaperecognizer/ShapeRecognizer.{h,cpp}`, `src/core/control/tools/StrokeHandler.cpp:268`
- Delete: `RectangleHandler.*`, `EllipseHandler.*`, `ArrowHandler.*`, `RulerHandler.*` (and their CMake/source-list entries if not globbed)
- Test: `test/unit_tests/control/ShapeToolHandlerTest.cpp` (pure placement helper) + e2e `test/e2e/scenarios_shapes.py`, registered in `test/e2e/runner/worker.py` `SCENARIO_MODULES`

**Interfaces:**
- Pure helper (testable, in `ShapeToolHandler.h`):
  ```cpp
  struct ShapeDrag { xoj::util::Point<double> press, current; bool shift = false, alt = false, ctrl = false; };
  auto xoj::shape::placeClosed(const ShapeDrag&) -> xoj::shape::Frame;           // Shift = square/circle; Alt or Ctrl = from centre
  auto xoj::shape::placeLinear(const ShapeDrag&) -> std::array<xoj::util::Point<double>, 2>;  // Shift = 45° steps; Alt = from centre; Ctrl = no effect in phase 1 (reserved for "don't bind", phase 4)
  ```
  Snap-to-grid is applied to `press`/`current` before these, through `SnapToGridInputHandler` as `BaseShapeHandler` does.
- `ShapeToolHandler : InputHandler` builds the shape from `ToolHandler::getShapeKind()` and `currentShapeStyle()`, shows a live preview, and on release inserts via `InsertUndoAction` + `layer->addElement` exactly as `BaseShapeHandler::onButtonReleaseEvent` (`BaseShapeHandler.cpp:118-148`). Drags shorter than 1 page unit in both axes (closed) or length < 1 (linear) insert nothing (Review Focus 5). The tool stays active.
- Recogniser: `ShapeRecognizer` exposes `enum class RecognizedKind { None, Line, Triangle, Rectangle, Circle, Other }; RecognizedKind lastKind() const;` set by `recognizePatterns`. In `StrokeHandler`, when the tool is the **pen** and `lastKind()` is Rectangle (4 corners → `fitFrame`), Circle (→ `Ellipse` frame, width = height = diameter) or Line (2 points → `Line`), insert a `Shape` in the pen's colour/width/line style (fill: stroke colour at the pen's fill alpha if pen fill enabled) instead of the recognised stroke. Highlighter and other kinds keep today's stroke result.

- [ ] **Step 1: Write the failing unit tests**
  - `ShapePlacement.ClosedFromCorner`: press (10,10), current (50,30) → centre (30,20), w 40, h 20.
  - `ShapePlacement.ShiftMakesSquare`: same with shift → w == h == 40.
  - `ShapePlacement.AltFromCentre`: alt → centre (10,10), w 80, h 40.
  - `ShapePlacement.LinearShiftSnaps45`: press (0,0), current (100,10), shift → end y == 0.
  - `ShapePlacement.LinearCtrlHasNoEffect`: ctrl → same as no modifiers.
- [ ] **Step 2: Run** → fail.
- [ ] **Step 3: Implement** handler, preview view, dispatch, recogniser mapping; delete the four old handlers.
- [ ] **Step 4: Run** unit tests → PASS.
- [ ] **Step 5: Write e2e scenarios** in `test/e2e/scenarios_shapes.py` (follow `scenarios_tools.py`; extend `e2elib.py`'s saved-document parser with `d.shapes`: id, kind, frame or points, colour, fill, heads):
  - `shape.rectangle_saved`: select Shape tool (action `tool-draw-rectangle`), drag (300,200)→(500,300); save; exactly one `<shape kind="rectangle">`, frame within 4 pt; pixels on its outline drawn.
  - `shape.each_kind`: draw diamond, ellipse, line, arrow, double arrow; saved kinds and heads match.
  - `shape.five_in_a_row`: five drags without touching anything else produce five shapes (anti-goal).
  - `shape.click_inserts_nothing`: a click without drag → zero shapes, undo stack unchanged.
  - `shape.pen_unaffected`: with the pen, drawing gives a `<stroke>`; changing colour on the Shape tool leaves the pen colour unchanged.
  - `shape.recognizer_rectangle`: pen + shape recogniser, draw a rough rectangle → one `<shape kind="rectangle">`.
  - `shape.legacy_export`: draw a filled rectangle and an arrow, export via the export dialog as legacy; the file has `fileversion="6"`, no `<shape`, ≥ 3 `<stroke>`.
- [ ] **Step 6: Run** `scripts/e2e/run-e2e.sh build shape. --plain --no-video --allow-fail --out /tmp/claude-1000/e2e-shapes` → all PASS; `npx -y pyright test/e2e` → 0 errors.
- [ ] **Step 7: Commit** `feat(tools): create live shapes with the Shape tool`

---

### Task 9: Toolbar — `SHAPE` item and trimmed `DRAW`

**Files:**
- Create: `src/core/gui/toolbarMenubar/ShapeKindComboToolButton.{h,cpp}` (modelled on `DrawingTypeComboToolButton`: main button selects `TOOL_SHAPE` with the current kind, shows that kind's icon; ⌄ popover lists the six kinds from `getShapeToolKindSpec`)
- Modify: `src/core/gui/toolbarMenubar/DrawingTypeComboToolButton.cpp:27-44` (entries only: default/recogniser, coordinate system, spline)
- Modify: `src/core/gui/toolbarMenubar/ToolMenuHandler.cpp:397-406` (register `SHAPE` combo; register `SHAPE_RECTANGLE`, `SHAPE_DIAMOND`, `SHAPE_ELLIPSE`, `SHAPE_LINE`, `SHAPE_ARROW`, `SHAPE_DOUBLE_ARROW` as toggle items on the six actions; keep the old ids `DRAW_RECTANGLE`, `DRAW_ELLIPSE`, `DRAW_ARROW`, `DRAW_DOUBLE_ARROW`, `RULER` as aliases of the new ones so custom layouts keep working)
- Modify: `ui/toolbar.ini` (in "Keyboard" and "Keyboard (more tools)": `DRAW` → `SHAPE,DRAW`)
- Modify: toolbar-layout loading (where custom `toolbar.ini` sections are parsed): a layout that contains `DRAW` but no `SHAPE` gets `SHAPE` inserted right before `DRAW` on load.
- Modify: command palette / shortcut sheet grouping if they are built from tool categories (list the six actions under "Shape").
- Test: e2e in `test/e2e/scenarios_shapes.py`

- [ ] **Step 1: Write the failing e2e scenarios**
  - `shape.toolbar_combo`: the header shows the Shape button; picking "Diamond" from its ⌄ makes the next drag a diamond, and the button icon changes to the diamond icon (pixel diff of the button region before/after).
  - `shape.draw_combo_trimmed`: the DRAW ⌄ lists exactly default, coordinate system, spline and recogniser entries.
  - `shape.custom_layout_gets_shape`: start with a custom toolbar layout containing `DRAW` only → the Shape button is present.
- [ ] **Step 2: Run** them → FAIL.
- [ ] **Step 3: Implement.**
- [ ] **Step 4: Run** `scripts/e2e/run-e2e.sh build shape. …` and the whole e2e suite (`scripts/e2e/run-e2e.sh build '' …`) → all PASS; pyright clean.
- [ ] **Step 5: Commit** `feat(toolbar): Shape tool button; DRAW keeps pen modes only`

---

### Task 10: Docs and PR

**Files:**
- Modify: `README.md` (feature bullet for live shapes + the Shape tool), `CHANGELOG.md` (entry), help/shortcut docs that mention "Draw Rectangle" as a pen mode.
- Commit the spec and this plan with the PR.

- [ ] **Step 1:** Full verification: `cmake --build build && ./build/test/test-units` (all pass), full e2e suite (all pass), `npx -y pyright test/e2e` (0 errors), clang-format check on touched files (no diff).
- [ ] **Step 2:** Commit `docs: live shapes phase 1`.
- [ ] **Step 3:** Push branch `feat/live-shapes-phase1`, open the PR with `gh pr create --repo Okumans/xournalpp --base dev`, screenshots/GIF attached with `gh pr create --attach` (no pr-assets branch).
