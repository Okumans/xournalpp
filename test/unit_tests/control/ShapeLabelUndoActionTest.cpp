#include <memory>  // for make_unique, make_shared, unique_ptr
#include <string>  // for string

#include <config-test.h>
#include <gtest/gtest.h>

#include "control/Control.h"
#include "gui/GladeSearchpath.h"
#include "model/Font.h"
#include "model/Layer.h"
#include "model/PageRef.h"
#include "model/Shape.h"
#include "model/Text.h"
#include "model/TextAlignment.h"
#include "model/XojPage.h"
#include "undo/ShapeLabelUndoAction.h"

#include "DocumentEdit.h"
#include "filesystem.h"

namespace {
std::unique_ptr<Control> makeHeadlessControl() {
    GladeSearchpath paths;
    paths.addSearchDirectory(fs::path(PROJECT_BINARY_DIR) / "ui");
    paths.addSearchDirectory(fs::path(PROJECT_SOURCE_DIR) / "ui");
    return std::make_unique<Control>(nullptr, &paths);
}

std::unique_ptr<Text> label(const char* text) {
    auto t = std::make_unique<Text>();
    t->setFont(XojFont("Sans", 12));
    t->setAlignment(TextAlignment::CENTER);
    t->setText(text);
    return t;
}

constexpr const char* LONG_TEXT = "one two three four five six seven eight nine ten eleven twelve thirteen fourteen";

void expectGeometry(const Shape& s, const ShapeGeometry& g) {
    EXPECT_NEAR(s.getFrame().centre.x, g.frame.centre.x, 1e-9);
    EXPECT_NEAR(s.getFrame().centre.y, g.frame.centre.y, 1e-9);
    EXPECT_NEAR(s.getFrame().width, g.frame.width, 1e-9);
    EXPECT_NEAR(s.getFrame().height, g.frame.height, 1e-9);
    EXPECT_NEAR(s.getFrame().angle, g.frame.angle, 1e-12);
}

/// What TextEditor::writeBackLabel does: capture, set, capture, make the action
std::unique_ptr<ShapeLabelUndoAction> editLabel(const PageRef& page, Shape* shape, std::unique_ptr<Text> newLabel) {
    auto before = shape->getLabel() ? shape->getLabel()->cloneText() : nullptr;
    const auto beforeGeometry = shape->getGeometry();
    shape->setLabel(std::move(newLabel));
    auto after = shape->getLabel() ? shape->getLabel()->cloneText() : nullptr;
    return std::make_unique<ShapeLabelUndoAction>(page, shape, std::move(before), beforeGeometry, std::move(after),
                                                  shape->getGeometry());
}

std::unique_ptr<Shape> rectangle(double angle) {
    ShapeStyle style;
    style.corners = ShapeCorners::Sharp;
    return Shape::makeClosed(ShapeKind::Rectangle, {{200, 150}, 140, 40, angle}, Color(0xff0000U), style);
}
}  // namespace

TEST(ShapeLabelUndoAction, UndoAndRedoRestoreTheLabelAndTheGrownFrame) {
    auto control = makeHeadlessControl();
    auto page = std::make_shared<XojPage>(500.0, 500.0);
    auto* layer = page->getSelectedLayer();
    for (const double angle: {0.0, 0.6}) {
        auto owned = rectangle(angle);
        Shape* shape = owned.get();
        layer->addElement(xoj::test::writeTo(*layer), std::move(owned));
        const auto before = shape->getGeometry();

        auto action = editLabel(page, shape, label(LONG_TEXT));
        const auto after = shape->getGeometry();
        ASSERT_GT(after.frame.height, before.frame.height + 1);  // the label made the box grow

        ASSERT_TRUE(action->undo(control.get()));
        EXPECT_EQ(shape->getLabel(), nullptr);
        expectGeometry(*shape, before);

        ASSERT_TRUE(action->redo(control.get()));
        ASSERT_NE(shape->getLabel(), nullptr);
        EXPECT_EQ(shape->getLabel()->getText(), LONG_TEXT);
        expectGeometry(*shape, after);
    }
}

TEST(ShapeLabelUndoAction, UndoAfterScaleRestoresTheVisibleFrame) {
    auto control = makeHeadlessControl();
    auto page = std::make_shared<XojPage>(500.0, 500.0);
    auto* layer = page->getSelectedLayer();
    for (const double angle: {0.0, 0.6}) {
        ShapeStyle style;
        auto owned = Shape::makeClosed(ShapeKind::Rectangle, {{200, 150}, 140, 100, angle}, Color(0xff0000U), style);
        Shape* shape = owned.get();
        layer->addElement(xoj::test::writeTo(*layer), std::move(owned));
        shape->setLabel(label("short"));
        const auto original = shape->getGeometry();
        ASSERT_DOUBLE_EQ(original.frame.height, 100);

        shape->scale(200, 150, 1.0, 0.5, angle, false);
        const auto scaled = shape->getGeometry();
        ASSERT_NEAR(scaled.frame.height, 50, 1e-9);

        auto action = editLabel(page, shape, label(LONG_TEXT));
        const auto edited = shape->getGeometry();
        ASSERT_GT(edited.frame.height, scaled.frame.height + 1);

        ASSERT_TRUE(action->undo(control.get()));
        EXPECT_EQ(shape->getLabel()->getText(), "short");
        expectGeometry(*shape, scaled);

        // Undoing the scale afterwards lands exactly on the original frame
        shape->scale(200, 150, 1.0, 1.0 / 0.5, angle, false);
        expectGeometry(*shape, original);

        // ... and redoing both is exact too
        shape->scale(200, 150, 1.0, 0.5, angle, false);
        expectGeometry(*shape, scaled);
        ASSERT_TRUE(action->redo(control.get()));
        expectGeometry(*shape, edited);
    }
}

TEST(ShapeLabelUndoAction, RemovingALabelIsUndone) {
    auto control = makeHeadlessControl();
    auto page = std::make_shared<XojPage>(500.0, 500.0);
    auto* layer = page->getSelectedLayer();
    auto owned = rectangle(0);
    Shape* shape = owned.get();
    layer->addElement(xoj::test::writeTo(*layer), std::move(owned));
    shape->setLabel(label(LONG_TEXT));
    const auto withLabel = shape->getGeometry();

    auto action = editLabel(page, shape, nullptr);
    EXPECT_EQ(shape->getLabel(), nullptr);
    expectGeometry(*shape, withLabel);  // the box keeps its height

    ASSERT_TRUE(action->undo(control.get()));
    ASSERT_NE(shape->getLabel(), nullptr);
    EXPECT_EQ(shape->getLabel()->getText(), LONG_TEXT);
    expectGeometry(*shape, withLabel);
    ASSERT_TRUE(action->redo(control.get()));
    EXPECT_EQ(shape->getLabel(), nullptr);
}

TEST(ShapeLabelUndoAction, LinearShapesHaveNoFrameToRestore) {
    auto control = makeHeadlessControl();
    auto page = std::make_shared<XojPage>(500.0, 500.0);
    auto* layer = page->getSelectedLayer();
    ShapeStyle style;
    auto owned = Shape::makeLinear(ShapeKind::Arrow, {{100, 100}, {400, 100}}, Color(0xff0000U), style);
    Shape* shape = owned.get();
    layer->addElement(xoj::test::writeTo(*layer), std::move(owned));

    auto action = editLabel(page, shape, label("go"));
    ASSERT_TRUE(action->undo(control.get()));
    EXPECT_EQ(shape->getLabel(), nullptr);
    ASSERT_TRUE(action->redo(control.get()));
    ASSERT_NE(shape->getLabel(), nullptr);
    EXPECT_EQ(shape->getLabel()->getText(), "go");
}
