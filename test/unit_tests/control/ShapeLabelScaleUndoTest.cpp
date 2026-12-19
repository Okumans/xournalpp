#include <cmath>   // for abs
#include <memory>  // for make_unique, make_shared
#include <vector>  // for vector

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
#include "undo/ScaleUndoAction.h"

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
}  // namespace

TEST(ShapeLabelScaleUndo, UndoAndRedoRestoreTheExactFrame) {
    auto control = makeHeadlessControl();
    auto page = std::make_shared<XojPage>(500.0, 500.0);
    auto* layer = page->getSelectedLayer();

    for (const double angle: {0.0, 0.5}) {
        ShapeStyle style;
        style.corners = ShapeCorners::Sharp;
        auto shape = Shape::makeClosed(ShapeKind::Rectangle,
                                       {{
                                                200,
                                                150,
                                        },
                                        140,
                                        100,
                                        angle},
                                       Color(0xff0000U), style);
        shape->setLabel(label("one two three four five six seven eight nine ten"));
        Shape* raw = shape.get();
        layer->addElement(std::move(shape));
        const auto before = raw->getFrame();
        ASSERT_DOUBLE_EQ(before.height, 100);

        // EditSelectionContents creates the action with the gesture's factors, the elements are scaled for real
        // afterwards
        std::vector<Element*> elems{raw};
        ScaleUndoAction action(page, &elems, 150, 100, 1.0, 0.2, angle, false);
        raw->scale(150, 100, 1.0, 0.2, angle, false);
        const auto after = raw->getFrame();
        ASSERT_GT(after.height, 100 * 0.2 + 1);  // the label holds the box open

        ASSERT_TRUE(action.undo(control.get()));
        EXPECT_NEAR(raw->getFrame().height, before.height, 1e-9);
        EXPECT_NEAR(raw->getFrame().width, before.width, 1e-9);
        EXPECT_NEAR(raw->getFrame().centre.x, before.centre.x, 1e-9);
        EXPECT_NEAR(raw->getFrame().centre.y, before.centre.y, 1e-9);
        EXPECT_NEAR(raw->getFrame().angle, before.angle, 1e-12);

        ASSERT_TRUE(action.redo(control.get()));
        EXPECT_NEAR(raw->getFrame().height, after.height, 1e-9);
        EXPECT_NEAR(raw->getFrame().width, after.width, 1e-9);
        EXPECT_NEAR(raw->getFrame().centre.x, after.centre.x, 1e-9);
        EXPECT_NEAR(raw->getFrame().centre.y, after.centre.y, 1e-9);
    }
}
