/*
 * Xournal++
 *
 * Undo of resizing and moving a selection gives back exactly what was there
 *
 * @license GNU GPLv2 or later
 */

#include <cmath>
#include <memory>
#include <string>
#include <vector>

#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "control/PageBackgroundChangeController.h"
#include "control/ScrollHandler.h"
#include "control/tools/EditSelection.h"
#include "model/DocumentWrite.h"
#include "model/Stroke.h"
#include "undo/UndoRedoHandler.h"

#include "ToolFixture.h"

namespace {

struct Handle {
    CursorSelectionType type;
    double x, y;  ///< where on the frame, as a fraction of it
};
constexpr Handle HANDLES[] = {
        {CURSOR_SELECTION_TOP_LEFT, 0, 0}, {CURSOR_SELECTION_TOP, .5, 0},         {CURSOR_SELECTION_TOP_RIGHT, 1, 0},
        {CURSOR_SELECTION_RIGHT, 1, .5},   {CURSOR_SELECTION_LEFT, 0, .5},        {CURSOR_SELECTION_BOTTOM_LEFT, 0, 1},
        {CURSOR_SELECTION_BOTTOM, .5, 1},  {CURSOR_SELECTION_BOTTOM_RIGHT, 1, 1},
};

class SelectionUndoGtk: public ::testing::Test, protected ToolFixture {
protected:
    void SetUp() override {
        if (!gtk_init_check() || gdk_display_get_default() == nullptr) {
            GTEST_SKIP() << "Requires a GTK display";
        }
        setUp();
    }
    void TearDown() override {
        if (control) {
            control->clearSelectionEndText();
            tearDown();
        }
    }

    Stroke* addLine(double x1, double y1, double x2, double y2) {
        auto stroke = std::make_unique<Stroke>();
        stroke->setWidth(5);
        stroke->addPoint(Point(x1, y1));
        stroke->addPoint(Point(x2, y2));
        Stroke* raw = stroke.get();
        edit([&](const DocumentWrite& write) { page->getSelectedLayer()->addElement(write, std::move(stroke)); });
        return raw;
    }

    EditSelection* select(const Element* element) {
        InsertionOrderRef refs;
        refs.emplace_back(element, page->getSelectedLayer()->indexOf(element));
        auto selection = SelectionFactory::createFromElementsOnActiveLayer(control.get(), page, view, std::move(refs));
        EditSelection* raw = selection.get();
        xournal->setSelection(selection.release());
        return raw;
    }

    static std::string look(const Stroke* s) {
        std::string out = "width " + std::to_string(std::llround(s->getWidth() * 1000));
        for (size_t i = 0; i < s->getPointCount(); ++i) {
            const Point p = s->getPoint(i);
            out += " (" + std::to_string(std::llround(p.x * 1000)) + "," + std::to_string(std::llround(p.y * 1000)) +
                   ")";
        }
        return out;
    }

    /// Drags each handle of the frame around the line, and undoes and redoes it
    void resizeAndUndo(double x2, double y2) {
        for (const bool restoreLineWidth: {false, true}) {
            control->getSettings()->setRestoreLineWidthEnabled(restoreLineWidth);
            for (const Handle& handle: HANDLES) {
                SCOPED_TRACE("handle " + std::to_string(handle.type) + (restoreLineWidth ? ", width kept" : ""));
                Stroke* s = addLine(100, 100, x2, y2);
                control->getUndoRedoHandler()->clearContents();
                const std::string before = look(s);

                EditSelection* selection = select(s);
                const auto frame = selection->getRect();
                const double z = control->getZoomControl()->getZoom();
                const double x = (frame.x + handle.x * frame.width) * z;
                const double y = (frame.y + handle.y * frame.height) * z;
                selection->mouseDown(handle.type, x, y);
                selection->mouseMove(x + (handle.x - .5) * 80, y + (handle.y - .5) * 60, false, false, false);
                selection->mouseUp();
                control->clearSelectionEndText();
                const std::string after = look(s);
                if (!restoreLineWidth) {  // (else a flat line can stay as it is, resized across itself)
                    ASSERT_NE(after, before) << "the drag did nothing";
                }

                control->getUndoRedoHandler()->undo();
                EXPECT_EQ(look(s), before) << "undo of " << after;
                control->getUndoRedoHandler()->redo();
                EXPECT_EQ(look(s), after);
                edit([&](const DocumentWrite& write) { page->getSelectedLayer()->removeElement(write, s); });
            }
        }
    }
};

// R9-9
TEST_F(SelectionUndoGtk, resizingAHorizontalLineCanBeUndone) { resizeAndUndo(220, 100); }
TEST_F(SelectionUndoGtk, resizingAVerticalLineCanBeUndone) { resizeAndUndo(100, 220); }
TEST_F(SelectionUndoGtk, resizingASlantedLineCanBeUndone) { resizeAndUndo(220, 170); }

// R9-9: the same with the frame turned first
TEST_F(SelectionUndoGtk, resizingATurnedHorizontalLineCanBeUndone) {
    Stroke* s = addLine(100, 100, 220, 100);
    control->getUndoRedoHandler()->clearContents();
    const std::string before = look(s);
    EditSelection* selection = select(s);
    const double z = control->getZoomControl()->getZoom();
    const auto frame = selection->getRect();
    const double cx = (frame.x + frame.width / 2) * z, cy = (frame.y + frame.height / 2) * z;
    selection->mouseDown(CURSOR_SELECTION_ROTATE, cx, cy - 40);
    selection->mouseMove(cx + 30, cy - 30, false, false, false);
    selection->mouseUp();
    // the lower right corner, where it is seen
    const double a = selection->getRotation();
    const double hx = frame.width / 2 * z, hy = frame.height / 2 * z;
    const double x = cx + hx * std::cos(a) - hy * std::sin(a), y = cy + hx * std::sin(a) + hy * std::cos(a);
    selection->mouseDown(CURSOR_SELECTION_BOTTOM_RIGHT, x, y);
    selection->mouseMove(x + 30, y + 50, false, false, false);
    selection->mouseUp();
    control->clearSelectionEndText();
    const std::string after = look(s);

    while (control->getUndoRedoHandler()->canUndo()) {
        control->getUndoRedoHandler()->undo();
    }
    EXPECT_EQ(look(s), before) << "undo of " << after;
    while (control->getUndoRedoHandler()->canRedo()) {
        control->getUndoRedoHandler()->redo();
    }
    EXPECT_EQ(look(s), after);
}

// R9-9: the keyboard resizes about the middle
TEST_F(SelectionUndoGtk, resizingWithTheKeyboardCanBeUndone) {
    for (const double y2: {100.0, 170.0}) {
        Stroke* s = addLine(100, 100, 220, y2);
        control->getUndoRedoHandler()->clearContents();
        const std::string before = look(s);
        ASSERT_TRUE(select(s)->scaleSelection(1.5));
        control->clearSelectionEndText();
        const std::string after = look(s);
        control->getUndoRedoHandler()->undo();
        EXPECT_EQ(look(s), before) << "undo of " << after;
        control->getUndoRedoHandler()->redo();
        EXPECT_EQ(look(s), after);
        edit([&](const DocumentWrite& write) { page->getSelectedLayer()->removeElement(write, s); });
    }
}

// R9-10
TEST_F(SelectionUndoGtk, aMoveToTheSamePlaceOfAnotherPageCanBeUndone) {
    control->getPageBackgroundChangeController()->insertNewPage(1, false);
    pump();
    control->getScrollHandler()->scrollToPage(size_t{0});
    pump();
    control->firePageSelected(size_t{0});
    pump();
    Stroke* s = addLine(100, 100, 220, 170);
    control->getUndoRedoHandler()->clearContents();
    const PageRef other = control->getDocument()->getPage(1);
    const auto offset = xournal->getViewFor(1)->getPixelPosition() - xournal->getViewFor(0)->getPixelPosition();
    const double z = control->getZoomControl()->getZoom();

    EditSelection* selection = select(s);
    selection->moveSelection(offset.x / z, offset.y / z, true);
    control->clearSelectionEndText();
    ASSERT_EQ(other->getSelectedLayer()->indexOf(s), 0) << "not on the other page";

    ASSERT_TRUE(control->getUndoRedoHandler()->canUndo());
    control->getUndoRedoHandler()->undo();
    EXPECT_EQ(page->getSelectedLayer()->indexOf(s), 0);
    control->getUndoRedoHandler()->redo();
    EXPECT_EQ(other->getSelectedLayer()->indexOf(s), 0);
}

}  // namespace
