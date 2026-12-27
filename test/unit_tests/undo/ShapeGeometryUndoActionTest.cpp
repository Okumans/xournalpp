/*
 * Xournal++
 *
 * This file is part of the Xournal UnitTests
 *
 * Undo of a geometry change of live shapes
 *
 * @license GNU GPLv2 or later
 */

#include <memory>   // for make_shared, make_unique, unique_ptr
#include <utility>  // for move

#include <config-test.h>
#include <gtest/gtest.h>

#include "control/Control.h"
#include "gui/GladeSearchpath.h"
#include "model/Layer.h"
#include "model/PageRef.h"
#include "model/Shape.h"
#include "model/ShapeGeometry.h"
#include "model/XojPage.h"
#include "undo/ShapeGeometryUndoAction.h"

#include "DocumentEdit.h"
#include "filesystem.h"

namespace {
std::unique_ptr<Control> makeHeadlessControl() {
    GladeSearchpath paths;
    paths.addSearchDirectory(fs::path(PROJECT_BINARY_DIR) / "ui");
    paths.addSearchDirectory(fs::path(PROJECT_SOURCE_DIR) / "ui");
    return std::make_unique<Control>(nullptr, &paths);
}

using P = xoj::util::Point<double>;
}  // namespace

TEST(ShapeGeometryUndoAction, UndoRedoExact) {
    auto control = makeHeadlessControl();
    auto page = std::make_shared<XojPage>(500.0, 500.0);
    auto* layer = page->getSelectedLayer();

    auto a = Shape::makeLinear(ShapeKind::Arrow, {{10, 10}, {110, 10}}, Color(0x000000U), ShapeStyle{});
    auto b = Shape::makeLinear(ShapeKind::Line, {{20, 200}, {220, 260}}, Color(0x000000U), ShapeStyle{});
    Shape* arrow = a.get();
    Shape* line = b.get();
    layer->addElement(xoj::test::writeTo(*layer), std::move(a));
    layer->addElement(xoj::test::writeTo(*layer), std::move(b));

    const ShapeGeometry arrowBefore = arrow->getGeometry();
    const ShapeGeometry lineBefore = line->getGeometry();
    arrow->setPoints({{10, 10}, {150, 70}});
    line->setPoints({{33.5, 201.25}, {220, 260}});
    const ShapeGeometry arrowAfter = arrow->getGeometry();
    const ShapeGeometry lineAfter = line->getGeometry();
    ASSERT_FALSE(arrowBefore == arrowAfter);

    ShapeGeometryUndoAction action(page, "Move end point");
    EXPECT_TRUE(action.empty());
    action.add(arrow, arrowBefore, arrowAfter);
    action.add(line, lineBefore, lineAfter);
    EXPECT_FALSE(action.empty());
    EXPECT_EQ(action.getText(), "Move end point");

    ASSERT_TRUE(action.undo(control.get()));
    EXPECT_EQ(arrow->getGeometry(), arrowBefore);
    EXPECT_EQ(line->getGeometry(), lineBefore);
    EXPECT_EQ(arrow->getPoints().back(), (P{110, 10}));

    ASSERT_TRUE(action.redo(control.get()));
    EXPECT_EQ(arrow->getGeometry(), arrowAfter);
    EXPECT_EQ(line->getGeometry(), lineAfter);

    // And again: the snapshots are not consumed
    ASSERT_TRUE(action.undo(control.get()));
    EXPECT_EQ(arrow->getGeometry(), arrowBefore);
}

TEST(ShapeGeometryUndoAction, ClosedShapeRoundTripsFrame) {
    auto control = makeHeadlessControl();
    auto page = std::make_shared<XojPage>(500.0, 500.0);
    auto* layer = page->getSelectedLayer();
    auto owned = Shape::makeClosed(ShapeKind::Rectangle, {{200, 150}, 100, 40, 0.3}, Color(0x000000U), ShapeStyle{});
    Shape* rect = owned.get();
    layer->addElement(xoj::test::writeTo(*layer), std::move(owned));

    const ShapeGeometry before = rect->getGeometry();
    EXPECT_DOUBLE_EQ(before.frame.height, 40);
    EXPECT_TRUE(before.points.empty());
    rect->setFrame({{210, 160}, 120, 60, 0.3});
    const ShapeGeometry after = rect->getGeometry();

    ShapeGeometryUndoAction action(page, "Change");
    action.add(rect, before, after);
    ASSERT_TRUE(action.undo(control.get()));
    EXPECT_EQ(rect->getGeometry(), before);
    ASSERT_TRUE(action.redo(control.get()));
    EXPECT_EQ(rect->getGeometry(), after);
}

TEST(ShapeGeometryUndoAction, UndoRedoRestoresTheBindingsToo) {
    auto control = makeHeadlessControl();
    auto page = std::make_shared<XojPage>(500.0, 500.0);
    auto* layer = page->getSelectedLayer();

    auto target = Shape::makeClosed(ShapeKind::Rectangle, {{200, 100}, 60, 40, 0}, Color(0x000000U), ShapeStyle{});
    auto a = Shape::makeLinear(ShapeKind::Arrow, {{10, 10}, {110, 10}}, Color(0x000000U), ShapeStyle{});
    const ShapeId targetId = target->getId();
    Shape* arrow = a.get();
    layer->addElement(xoj::test::writeTo(*layer), std::move(target));
    layer->addElement(xoj::test::writeTo(*layer), std::move(a));

    // Free before, bound to the target after: one undo gives back the point and the binding together
    const ShapeGeometry before = arrow->getGeometry();
    arrow->setPoints({{10, 10}, {165, 100}});
    arrow->setBinding(ShapeEnd::End, {targetId});
    const ShapeGeometry after = arrow->getGeometry();
    ASSERT_FALSE(before == after);

    ShapeGeometryUndoAction action(page, "Move end point");
    action.add(arrow, before, after);

    ASSERT_TRUE(action.undo(control.get()));
    EXPECT_EQ(arrow->getBinding(ShapeEnd::End).target, 0U);
    EXPECT_EQ(arrow->getGeometry(), before);
    ASSERT_TRUE(action.redo(control.get()));
    EXPECT_EQ(arrow->getBinding(ShapeEnd::End).target, targetId);
    EXPECT_EQ(arrow->getGeometry(), after);
}
