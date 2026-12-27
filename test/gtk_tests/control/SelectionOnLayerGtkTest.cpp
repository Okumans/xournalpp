/*
 * Xournal++
 *
 * This file is part of the Xournal UnitTests
 *
 * The selected elements stay on their layer. What takes one of them away ends the selection, also during a drag
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "control/layer/LayerController.h"
#include "model/DocumentWrite.h"
#include "model/Shape.h"
#include "model/ShapeBinding.h"
#include "undo/EditRecorder.h"
#include "undo/UndoRedoHandler.h"

#include "ToolFixture.h"

namespace {

class SelectionOnLayerGtk: public ::testing::Test, public ToolFixture {
protected:
    void SetUp() override {
        if (!gtk_init_check() || gdk_display_get_default() == nullptr) {
            GTEST_SKIP() << "Requires a GTK display";
        }
        setUp();
        prepare();
    }
    void TearDown() override {
        if (control) {
            tearDown();
        }
    }

    /// Two strokes, a rectangle, and an arrow which is bound to it
    void prepare() {
        control->clearSelection();
        Layer* layer = page->getSelectedLayer();
        edit([&](const DocumentWrite& write) {
            layer->clearNoFree(write);
            for (const double y: {300., 340.}) {
                auto s = std::make_unique<Stroke>();
                s->setWidth(2);
                s->addPoint(Point(100, y));
                s->addPoint(Point(200, y));
                layer->addElement(write, std::move(s));
            }
            auto box = Shape::makeClosed(ShapeKind::Rectangle, {{150, 420}, 80, 60, 0.0}, Color(0U), ShapeStyle{});
            box->setId(7);
            auto arrow = Shape::makeLinear(ShapeKind::Arrow, {{400, 420}, {190, 420}}, Color(0U), ShapeStyle{});
            arrow->setId(8);
            arrow->setBinding(ShapeEnd::End, {7});
            layer->addElement(write, std::move(box));
            layer->addElement(write, std::move(arrow));
            xoj::shape::rerouteBindings(*layer, xoj::shape::LayerBindingTargets(*layer));
        });
        elements.clear();
        for (const auto& e: layer->getElements()) {
            elements.push_back(e.get());
        }
        control->getUndoRedoHandler()->clearContents();
    }

    /// The first stroke and the rectangle
    EditSelection* select() {
        xournal->setSelection(SelectionFactory::createFromElementsOnActiveLayer(
                                      control.get(), page, view,
                                      {InsertionPositionRef(elements[0], 0), InsertionPositionRef(elements[2], 2)})
                                      .release());
        return xournal->getSelection();
    }

    std::vector<const Element*> onLayer() const { return page->getSelectedLayer()->getElementsView().clone(); }

    std::vector<Element*> elements;
};
}  // namespace

TEST_F(SelectionOnLayerGtk, theElementsStayWhereTheyAre) {
    const std::vector<const Element*> all(elements.begin(), elements.end());
    EditSelection* selection = select();
    EXPECT_EQ(onLayer(), all);
    const auto before = elements[0]->getBoundingBox();
    selection->mouseDown(CURSOR_SELECTION_MOVE, 150, 340);
    selection->mouseMove(250, 380, false, false);
    EXPECT_EQ(onLayer(), all);
    EXPECT_EQ(elements[0]->getBoundingBox(), before) << "the release moves it";
    selection->mouseUp();
    EXPECT_EQ(onLayer(), all);
    EXPECT_NEAR(elements[0]->getBoundingBox().x, before.x + 100, 1e-9);
    control->clearSelection();
    EXPECT_EQ(onLayer(), all);
}

TEST_F(SelectionOnLayerGtk, whatTakesAnElementAwayEndsTheSelection) {
    Document* doc = control->getDocument();
    std::vector<ElementPtr> kept;
    std::optional<EditRecorder> recorder;
    const std::vector<std::pair<const char*, std::function<void()>>> ways = {
            {"its layer",
             [&] {
                 edit([&](const DocumentWrite& write) {
                     kept.push_back(page->getSelectedLayer()->removeElement(write, elements[0]).e);
                 });
             }},
            {"the recorder",
             [&] { recorder->remove(page, *page->getSelectedLayer(), std::vector<const Element*>{elements[2]}); }},
            {"the end of the layer",
             [&] {
                 Layer* layer = page->getSelectedLayer();
                 recorder->removeLayer(page, *layer);  // The command ends the selection first
             }},
    };
    for (const auto& [name, take]: ways) {
        for (const bool dragging: {false, true}) {
            SCOPED_TRACE(std::string(name) + (dragging ? ", during a drag" : ""));
            prepare();
            const auto* arrow = static_cast<const Shape*>(elements[3]);
            const auto route = arrow->getPoints();
            const auto place = elements[2]->getBoundingBox();
            EditSelection* selection = select();
            if (dragging) {
                selection->mouseDown(CURSOR_SELECTION_MOVE, 150, 340);
                selection->mouseMove(250, 440, false, false);
                EXPECT_NE(arrow->getPoints(), route) << "it follows";
            }
            recorder.emplace(*doc);
            const bool layerGoes = std::string(name) == "the end of the layer";
            take();
            if (selection = xournal->getSelection(); selection) {
                EXPECT_EQ(selection->getElementsView().size(), 0U);
                EXPECT_FALSE(selection->isMoving());
                // Whatever comes before the main loop runs again finds nothing to do
                selection->mouseMove(300, 500, false, false);
                selection->mouseUp();
                EXPECT_EQ(control->getUndoRedoHandler()->canUndo(), false);
            }
            pump();
            EXPECT_EQ(xournal->getSelection(), nullptr);
            if (!layerGoes) {
                EXPECT_EQ(onLayer().size(), 3U);
                EXPECT_EQ(elements[2]->getBoundingBox(), place);
                EXPECT_EQ(arrow->getPoints(), route) << "the arrow is back";
            }
            recorder->rollback();  // while its layer is there
        }
    }
}

/// The drag of an end works on a copy: nothing is left of it, and nothing refers to the arrow which is gone
TEST_F(SelectionOnLayerGtk, theDraggedArrowGoes) {
    xournal->setSelection(
            SelectionFactory::createFromElementOnActiveLayer(control.get(), page, view, elements[3]).release());
    EditSelection* selection = xournal->getSelection();
    selection->mouseDown(CURSOR_SELECTION_HANDLE, 400, 420);
    ASSERT_TRUE(selection->hasHandleDrag());
    selection->mouseMove(450, 500, false, false);
    EXPECT_NEAR(static_cast<const Shape*>(selection->getShownElement())->getPoints()[0].x, 450, 1e-6);
    edit([&](const DocumentWrite& write) {
        page->getSelectedLayer()->removeElement(write, elements[3]);
    });  // and deleted
    EXPECT_FALSE(selection->hasHandleDrag());
    selection->mouseUp();
    pump();
    EXPECT_EQ(xournal->getSelection(), nullptr);
}
