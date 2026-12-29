/*
 * Xournal++
 *
 * Which page a selection is on once it is let go of: the page its drag brought it to, never one that deselecting
 * picks by itself
 *
 * @license GNU GPLv2 or later
 */

#include <memory>
#include <string>
#include <vector>

#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "../gui/SidebarGtkFixture.h"
#include "control/PageBackgroundChangeController.h"
#include "control/tools/EditSelection.h"
#include "control/zoom/ZoomControl.h"
#include "gui/PageView.h"
#include "gui/XournalView.h"
#include "model/DocumentWrite.h"
#include "model/Stroke.h"
#include "undo/UndoRedoHandler.h"

namespace {
using namespace xoj::sidebar_test;

struct Look {
    int pagesPerRow;
    double zoom;
};

class SelectionDropGtk: public SidebarGtkFixture, public ::testing::WithParamInterface<Look> {
protected:
    void SetUp() override {
        SidebarGtkFixture::SetUp();
        if (IsSkipped() || HasFatalFailure()) {
            return;
        }
        Settings* settings = control->getSettings();
        settings->setSnapGrid(false);
        settings->setSnapRotation(false);
        control->setShowSidebar(false);
        while (control->getDocument()->getPageCount() < 4) {
            control->getPageBackgroundChangeController()->insertNewPage(control->getDocument()->getPageCount(), false);
        }
        control->setViewColumns(GetParam().pagesPerRow);
        control->getZoomControl()->setZoomFitMode(false);
        control->getZoomControl()->setZoom(GetParam().zoom);
        runMainLoop();
        control->getScrollHandler()->jumpToPage(1);
        control->firePageSelected(size_t{1});
        runMainLoop();
        control->getUndoRedoHandler()->clearContents();
    }

    XournalView* xournal() const { return window->getXournal(); }
    PageRef pageAt(size_t n) const { return control->getDocument()->getPage(n); }
    double zoom() const { return GetParam().zoom; }

    Stroke* addStroke(size_t pageNo, double x1, double y1, double x2, double y2) {
        auto stroke = std::make_unique<Stroke>();
        stroke->setWidth(2);
        stroke->addPoint(Point(x1, y1));
        stroke->addPoint(Point(x2, y2));
        Stroke* raw = stroke.get();
        edit([&](const DocumentWrite& write) {
            pageAt(pageNo)->getSelectedLayer()->addElement(write, std::move(stroke));
        });
        pageAt(pageNo)->firePageChanged();
        return raw;
    }

    EditSelection* select(size_t pageNo, const Element* element) {
        InsertionOrderRef refs;
        refs.emplace_back(element, pageAt(pageNo)->getSelectedLayer()->indexOf(element));
        auto selection = SelectionFactory::createFromElementsOnActiveLayer(
                control.get(), pageAt(pageNo), xournal()->getViewFor(pageNo), std::move(refs));
        EditSelection* raw = selection.get();
        xournal()->setSelection(selection.release());
        return raw;
    }

    void deselect() { control->clearSelectionEndText(); }

    /// Grabs the selection at (fromX, fromY) of its page and lets it go at (toX, toY) of the same page's coordinates
    void drag(EditSelection* selection, double fromX, double fromY, double toX, double toY) {
        selection->mouseDown(CURSOR_SELECTION_MOVE, fromX * zoom(), fromY * zoom());
        selection->mouseMove(toX * zoom(), toY * zoom(), false, false, false);
        selection->mouseUp();
    }

    /// The boxes of the elements of every page, rounded
    std::string where() const {
        std::string out;
        for (size_t i = 0; i < control->getDocument()->getPageCount(); ++i) {
            out += " p" + std::to_string(i + 1) + ":";
            for (const Element* e: pageAt(i)->getSelectedLayer()->getElementsView()) {
                const auto box = e->getBoundingBox();
                out += " [" + std::to_string(std::llround(box.x)) + "," + std::to_string(std::llround(box.y)) + "]";
            }
        }
        return out;
    }
};

// R7-1
TEST_P(SelectionDropGtk, aSelectionHangingOffItsPageStaysWhenDeselected) {
    Stroke* over = addStroke(1, 100, -40, 140, 60);    // above the top edge
    Stroke* below = addStroke(1, 100, 900, 180, 900);  // entirely below the page, as after cropping it
    const std::string before = where();
    for (const Stroke* s: {over, below}) {
        select(1, s);
        deselect();
        EXPECT_EQ(where(), before);
    }
    EXPECT_FALSE(control->getUndoRedoHandler()->canUndo());
}

TEST_P(SelectionDropGtk, aSelectionDraggedOverTheEdgeStaysThere) {
    Stroke* s = addStroke(1, 100, 60, 180, 120);
    const std::string before = where();
    drag(select(1, s), 170, 115, 170, 30);  // grabbed near its lower end: the pointer stays on the page
    deselect();
    const std::string after = where();
    EXPECT_NE(after.find("p2: [99,-26]"), std::string::npos) << after;

    select(1, s);
    deselect();
    EXPECT_EQ(where(), after) << "selected and deselected again";

    control->getUndoRedoHandler()->undo();
    EXPECT_EQ(where(), before);
    EXPECT_FALSE(control->getUndoRedoHandler()->canUndo()) << "one step for the drag";
}

TEST_P(SelectionDropGtk, aZoomChangeBetweenDropAndDeselectMovesNothing) {
    Stroke* s = addStroke(1, 100, 60, 180, 120);
    drag(select(1, s), 170, 115, 170, 30);
    control->getZoomControl()->setZoom(zoom() * 0.6);
    runMainLoop(50);
    deselect();
    EXPECT_NE(where().find("p2: [99,-26]"), std::string::npos) << where();
}

TEST_P(SelectionDropGtk, aDragToAnotherPageIsOneUndoStep) {
    for (size_t target: {0U, 2U}) {
        SCOPED_TRACE(target);
        Stroke* s = addStroke(1, 100, 100, 180, 100);
        const std::string before = where();
        const auto offset =
                xournal()->getViewFor(target)->getPixelPosition() - xournal()->getViewFor(1)->getPixelPosition();
        drag(select(1, s), 140, 100, 140 + offset.x / zoom(), 200 + offset.y / zoom());
        deselect();
        ASSERT_EQ(pageAt(1)->getSelectedLayer()->getElementsView().size(), 0U) << where();
        ASSERT_EQ(pageAt(target)->getSelectedLayer()->getElementsView().size(), 1U) << where();

        control->getUndoRedoHandler()->undo();
        EXPECT_EQ(where(), before);
        EXPECT_FALSE(control->getUndoRedoHandler()->canUndo());
        edit([&](const DocumentWrite& write) { pageAt(1)->getSelectedLayer()->removeElement(write, s); });
        control->getUndoRedoHandler()->clearContents();
    }
}

TEST_P(SelectionDropGtk, aDragToAnotherPageSnapsToTheLinesOfThatPage) {
    Settings* settings = control->getSettings();
    settings->setSnapGrid(true);
    settings->setSnapGridSize(14.17);
    settings->setSnapGridTolerance(1);
    edit([&](const DocumentWrite& write) {
        pageAt(1)->setBackgroundType(write, PageType("plain"));
        pageAt(2)->setBackgroundType(write, PageType("ruled", "r1=31"));
    });
    Stroke* s = addStroke(1, 100, 100, 180, 100);
    const auto offset = xournal()->getViewFor(2)->getPixelPosition() - xournal()->getViewFor(1)->getPixelPosition();

    EditSelection* selection = select(1, s);
    selection->mouseDown(CURSOR_SELECTION_MOVE, 140 * zoom(), 100 * zoom());
    selection->mouseMove(140 * zoom() + offset.x, 175 * zoom() + offset.y, false, false, false);  // to the next page
    selection->mouseMove(141 * zoom(), 175 * zoom(), false, false, false);                        // and on it
    selection->mouseUp();
    deselect();

    const auto elements = pageAt(2)->getSelectedLayer()->getElementsView();
    ASSERT_EQ(elements.size(), 1U) << where();
    EXPECT_NEAR((*elements.begin())->getSnappedBounds().y, 80 + 3 * 31, 1e-6) << "a line of the ruled page";
}

TEST_P(SelectionDropGtk, aDropBesideEveryPageGoesBack) {
    Stroke* s = addStroke(1, 100, 100, 180, 100);
    const std::string before = where();
    drag(select(1, s), 140, 100, -5000, 100);
    deselect();
    EXPECT_EQ(where(), before);
}

TEST_P(SelectionDropGtk, theKeyboardMovesAHangingSelectionWithoutChangingItsPage) {
    Stroke* s = addStroke(1, 100, -40, 140, 60);
    select(1, s)->moveSelection(0, 1, true);
    deselect();
    EXPECT_NE(where().find("p2: [99,-40]"), std::string::npos) << where();
}

TEST_P(SelectionDropGtk, theKeyboardStillMovesASelectionWhichLeftItsPageToTheNextOne) {
    Stroke* s = addStroke(1, 100, 100, 180, 100);
    const auto offset = xournal()->getViewFor(2)->getPixelPosition() - xournal()->getViewFor(1)->getPixelPosition();
    // (not to the very same place of the other page: such a move gets no undo step, a separate matter)
    select(1, s)->moveSelection(offset.x / zoom(), offset.y / zoom() + 10, true);
    deselect();
    EXPECT_EQ(pageAt(1)->getSelectedLayer()->getElementsView().size(), 0U) << where();
    EXPECT_EQ(pageAt(2)->getSelectedLayer()->getElementsView().size(), 1U) << where();
    control->getUndoRedoHandler()->undo();
    EXPECT_EQ(pageAt(1)->getSelectedLayer()->getElementsView().size(), 1U) << where();
}

TEST_P(SelectionDropGtk, turningASelectionByAHandleAboveThePageKeepsWhereItWasDraggedTo) {
    Stroke* s = addStroke(0, 100, 5, 180, 25);
    control->getScrollHandler()->jumpToPage(0);
    runMainLoop(50);
    EditSelection* selection = select(0, s);
    drag(selection, 140, 15, 170, 23);
    selection->mouseDown(CURSOR_SELECTION_ROTATE, 170 * zoom(), -30 * zoom());  // above the first page: on no page
    selection->mouseMove(205 * zoom(), -20 * zoom(), false, false, false);
    selection->mouseUp();
    deselect();
    const auto box = s->getBoundingBox();
    EXPECT_GT(box.height, 30) << "turned: " << where();
    EXPECT_NEAR(box.x + box.width / 2, 170, 2) << "the drag was taken back: " << where();
}

INSTANTIATE_TEST_SUITE_P(Layouts, SelectionDropGtk,
                         ::testing::Values(Look{1, 1.0}, Look{1, 0.6}, Look{2, 1.0}, Look{2, 0.6}),
                         [](const auto& info) {
                             return std::to_string(info.param.pagesPerRow) + "perRow" +
                                    std::to_string(static_cast<int>(info.param.zoom * 100));
                         });

}  // namespace
