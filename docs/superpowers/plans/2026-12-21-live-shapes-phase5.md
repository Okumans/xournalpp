# Live Shapes — Phase 5 (Curves, Bend Points, Midpoint Handles, Path Group) Implementation Plan

**Goal:** Lines and arrows gain bend points, midpoint insertion handles, smooth centripetal Catmull-Rom curves (with a `Sharp` / `Curved` `Path` group in the style row), bend-point removal (double-click or `Delete` on hover), 3-point self-binding loops, and legacy `.xopp` linear label clipping.

**Spec:** [2026-12-19-live-shapes-design.md](../specs/2026-12-19-live-shapes-design.md) (§1, §3, §4, §6, §7, §10, Phases #5).
**Branch:** `feat/excalidraw-shapes` (`origin` = `Okumans/xournalpp`, base `c2530ea2b`).

## Adopted Phase 5 Rulings

1. **Curve interpolation:** Centripetal Catmull-Rom ($\alpha = 0.5$) converted to cubic Bézier segments with reflected phantom endpoints `p_{-1} = 2*p_0 - p_1` and `p_n = 2*p_{n-1} - p_{n-2}`. Zero cusps or overshoot loops on unevenly spaced points.
2. **Default path mode:** `PathMode::Curved`. For 2-point lines/arrows, `Curved` and `Sharp` produce identical straight segments, preserving exact parity for existing v7 files while giving immediate Excalidraw curves when a midpoint is dragged.
3. **Rendering vs hit-testing:** `ShapeView` paints `Curved` paths (`>= 3` points) with native `cairo_curve_to` for crisp high-zoom and PDF output; `ShapeGeometry::linearOutline()` produces the matching flattened polyline (adaptive de Casteljau, tolerance `0.25`, max depth `8`) for hit-testing, bounds, and label midpoints.
4. **Midpoint visibility:** Hide midpoint handles on segments whose screen length between adjacent control points is `< 28 px` (in both painting and picking via `EditSelection::getFrameHandles()`).
5. **Bend-point removal:** Double-click a bend point (runs `removeHandleAt` before `activate()`, cancelling the 2nd press's `BendPointDrag`) or press `Delete` while hovering a bend point (`removeHoveredHandle()`). Both are undoable (`Remove bend point`).
6. **Self-binding:** Allowed on linear shapes with `>= 3` points across `setBinding()`, `EndpointDrag`, `remapIds()`, serialization, and `LoadHandler`. Collapsing a self-bound 3-point shape back to 2 points automatically clears `ShapeEnd::End` binding (restored together on undo).
7. **Legacy export:** Flattened linear shapes with a non-empty label are clipped against `labelHole` (`label->getBoundingBox()` padded by `LINEAR_LABEL_GAP`, matching `ShapeView::draw()`) using Liang-Barsky segment-vs-AABB clipping; arrow heads remain unclipped.
8. **Style row `Path` group:** Shown for all linear shapes (`Line`, `Arrow`, `DoubleArrow`) in both Tool and Selection mode right before `Heads`. `Heads` remains hidden for plain `Line` in Tool mode (`showHeads` split from `allLinear`).

## Global Constraints

- Work, commit, and push on `feat/excalidraw-shapes` (`origin` = `Okumans/xournalpp`); never `master`, never upstream.
- File format stays version 7 (optional `path="sharp"|"curved"` attribute on linear `<shape>`).
- GTK ≥ 4.10, libadwaita ≥ 1.4. libc++: include every std header used.
- `test/CMakeLists.txt` lacks `CONFIGURE_DEPENDS`: run `cmake build` whenever adding a new `.cpp` test file.
- `clang-format --dry-run --Werror` on every touched C/C++ file; `npx -y pyright test/e2e` (0 errors).
- Always delete `/tmp/claude-1000/e2e-*` immediately after reading results.
- No `if (type == ...)` or `isClosed()` switches in `EditSelection`.

## Tasks

1. **Task 1 — Curve model, Catmull-Rom geometry, rendering, XML & self-binding:** `PathMode`, `CubicBezier`, `catmullRomSegments()`, `evalCubicBezier()`, `cubicBezierMidpoint()`, `flattenCubicBezier()`, `linearOutline()` curved mode, `ShapeView` native Bézier draw, XML `path` attr, 3-point self-binding.
2. **Task 2 — Bend points, midpoint insertion handles & point removal:** `HandleDrag::activeHandle()`, `ElementInteraction::removeHandle()`, distinct `Midpoint` styling, `BendPointDrag`, `MidpointInsertDrag`, `EndpointDrag` 3-point self-binding, `< 28 px` midpoint filter, double-click & `Delete` removal, unit/GTK/e2e tests.
3. **Task 3 — Style row `Path` group & Shape tool persistence:** `Tool::shapePathMode`, `ShapeStyleEdit::pathMode`, `ShapeStyleSummary::showHeads`, `StyleGroup::Path`, `preview::newPathMode()`, `ShapeStyleBar::buildPath()`, unit/GTK/e2e tests.
4. **Task 4 — Legacy export linear label clipping:** Liang-Barsky clip of flattened linear body against `labelHole` in `ShapeFlatten.cpp`, unit tests.
5. **Task 5 — Docs, whole-phase review, polish & full E2E sweep:** `README.md`, `CHANGELOG.md` (≤ 80 cols), spec rulings, read-only whole-phase review, any polish fixes, full `test-units` + `test-gtk-integration` + complete E2E sweep (100% of `--list` scenarios).

## Review Focus

1. Centripetal Catmull-Rom math, interpolation, $C^1$ continuity, collinearity, and degenerate/duplicate point safety.
2. Native Cairo Bézier draw parity with flattened hit-test / bounds / label midpoint / clipping.
3. Midpoint insert / bend move / bend remove undo, redo, `< 1 px` click restore, and cancel/Escape safety.
4. Self-binding 3-point loop persistence, clipboard remap, live follow, and collapse-to-2-point auto-unbind + undo.
5. Style row `Path` group visibility (`Line` Tool mode hides `Heads`, shows `Path`), mixed state, overflow, and zero page jump.
6. Legacy export linear label clipping accuracy on both straight and curved arrows.
