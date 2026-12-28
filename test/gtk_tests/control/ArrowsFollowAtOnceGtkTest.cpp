/*
 * Xournal++
 *
 * Whoever reads the document after a change finds the bound arrows at their shapes, also before the undo step is there
 *
 * @license GNU GPLv2 or later
 */

#include <memory>
#include <shared_mutex>
#include <string>
#include <utility>

#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "../Onlooker.h"
#include "../TextEditorTestPeer.h"
#include "control/ToolEnums.h"
#include "control/tools/EditSelection.h"
#include "model/Shape.h"
#include "model/ShapeBinding.h"
#include "undo/ElementSteps.h"
#include "undo/UndoRedoHandler.h"

#include "ToolFixture.h"

namespace {

using P = xoj::util::Point<double>;

class ArrowsFollowAtOnceGtk: public ::testing::Test, protected ToolFixture {
protected:
    void SetUp() override {
        if (!gtk_init_check() || gdk_display_get_default() == nullptr) {
            GTEST_SKIP() << "Requires a GTK display";
        }
        setUp();
        ShapeStyle style;
        style.width = 2.0;
        auto a = Shape::makeClosed(ShapeKind::Rectangle, {{120, 150}, 80, 60, 0.0}, Color(0x000000U), style);
        a->setId(101);
        auto b = Shape::makeClosed(ShapeKind::Rectangle, {{300, 400}, 80, 60, 0.0}, Color(0x000000U), style);
        b->setId(102);
        this->below = b.get();
        auto arrow = Shape::makeLinear(ShapeKind::Arrow, {P{120, 180}, P{300, 370}}, Color(0x000000U), style);
        arrow->setBinding(ShapeEnd::Start, {101});
        arrow->setBinding(ShapeEnd::End, {102});
        for (Shape* shape: {a.release(), b.release(), arrow.release()}) {
            xoj::undo::insertAsStep(*control->getDocument(), *control->getUndoRedoHandler(), page,
                                    *page->getSelectedLayer(), ElementPtr(shape));
        }
        ASSERT_EQ(arrows(), "at their shapes");
    }
    void TearDown() override { tearDown(); }

    /// As a save would find them
    std::string arrows() const {
        std::shared_lock lock(*control->getDocument());
        const std::unique_ptr<Layer> copy(page->getSelectedLayer()->clone());
        lock.unlock();
        return xoj::shape::rerouteBindings(*copy).isValid() ? "beside their shapes" : "at their shapes";
    }

    /// Everybody who was told of something found them right
    static void expectAtTheirShapes(const xoj::test::Onlooker& onlooker) {
        EXPECT_FALSE(onlooker.seen.empty());
        for (const std::string& seen: onlooker.seen) {
            EXPECT_EQ(seen, "at their shapes");
        }
    }

    Shape* below = nullptr;
};

TEST_F(ArrowsFollowAtOnceGtk, whenSpaceIsMadeBetweenTheShapes) {
    choose(TOOL_VERTICAL_SPACE);
    const double y = below->getBoundingBox().y;
    view->onButtonPressEvent(pos(20, 300));
    view->onMotionNotifyEvent(pos(20, 380));
    {
        xoj::test::Onlooker onlooker(*control, [this] { return arrows(); });
        view->onButtonReleaseEvent(pos(20, 380));
        expectAtTheirShapes(onlooker);
    }
    EXPECT_NEAR(below->getBoundingBox().y, y + 80, 1);
    control->getUndoRedoHandler()->undo();
    EXPECT_EQ(arrows(), "at their shapes");
}

TEST_F(ArrowsFollowAtOnceGtk, whenTheLinesOfAShapeGetThicker) {
    xournal->setSelection(SelectionFactory::createFromElementOnActiveLayer(control.get(), page, view, below).release());
    ASSERT_NE(xournal->getSelection(), nullptr);
    auto step = xournal->getSelection()->setSize(1, 1, 1, 30);
    ASSERT_NE(step, nullptr);
    EXPECT_EQ(arrows(), "at their shapes") << "before the step is in the history";
    control->getUndoRedoHandler()->addUndoAction(std::move(step));
    EXPECT_EQ(arrows(), "at their shapes");
}

TEST_F(ArrowsFollowAtOnceGtk, whenALabelMakesTheShapeGrow) {
    choose(TOOL_TEXT);
    const double height = below->getFrame().height;
    ASSERT_TRUE(view->startShapeLabel(below->getElementId(), 300, 400));
    TextEditorTestPeer::commitString(view->getTextEditor(), "one\ntwo\nthree\nfour\nfive\nsix\nseven\neight");
    {
        xoj::test::Onlooker onlooker(*control, [this] { return arrows(); });
        view->endText();
        expectAtTheirShapes(onlooker);
    }
    EXPECT_GT(below->getFrame().height, height);
}

}  // namespace
