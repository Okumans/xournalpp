/*
 * Xournal++
 *
 * "Align Selection" in a window: what the commands do to the document, undo, and when they can be used
 *
 * @license GNU GPLv2 or later
 */

#include <memory>
#include <shared_mutex>
#include <string>
#include <vector>

#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "control/UndoRedoController.h"
#include "control/align/AlignController.h"
#include "control/xojfile/SaveHandler.h"
#include "gui/TextFieldKeys.h"
#include "model/Shape.h"
#include "model/ShapeBinding.h"
#include "model/Text.h"
#include "undo/UndoRedoHandler.h"
#include "util/OutputStream.h"

#include "ToolFixture.h"

namespace {

using P = xoj::util::Point<double>;
using xoj::align::AlignEdge;
using xoj::align::AlignTo;

class AlignSelectionGtk: public ::testing::Test, public ToolFixture {
protected:
    void SetUp() override {
        if (!gtk_init_check() || gdk_display_get_default() == nullptr) {
            GTEST_SKIP() << "Requires a GTK display";
        }
        setUp();
    }
    void TearDown() override {
        if (control) {
            tearDown();
        }
    }

    template <class T>
    T* add(std::unique_ptr<T> element) {
        T* ptr = element.get();
        edit([&](const DocumentWrite& write) { page->getSelectedLayer()->addElement(write, std::move(element)); });
        page->firePageChanged();
        return ptr;
    }

    Shape* box(double x, double y, double w = 40, double h = 30) {
        ShapeStyle style;
        style.width = 2;
        return add(Shape::makeClosed(ShapeKind::Rectangle, {{x + w / 2, y + h / 2}, w, h, 0}, Color(0U), style));
    }

    void selectAll() {
        control->selectAllOnPage();
        pump();
    }

    bool enabled(Action a) const { return control->getActionDatabase()->isActionEnabled(a); }

    void align(AlignEdge edge) {
        ASSERT_TRUE(enabled(Action::ALIGN_SELECTION));
        gtk_widget_activate_action(GTK_WIDGET(window->getWindow()), "win.align-selection", "t",
                                   static_cast<guint64>(edge));
        pump();
    }

    void alignTo(AlignTo target) {
        gtk_widget_activate_action(GTK_WIDGET(window->getWindow()), "win.align-to", "t", static_cast<guint64>(target));
        pump();
    }

    AlignTo target() const {
        GVariant* state = g_action_get_state(G_ACTION(control->getActionDatabase()->getAction(Action::ALIGN_TO).get()));
        const auto result = static_cast<AlignTo>(g_variant_get_uint64(state));
        g_variant_unref(state);
        return result;
    }

    size_t selectionSize() const {
        const EditSelection* sel = xournal->getSelection();
        return sel ? sel->getElementsView().size() : 0;
    }

    /// The elements as they would be saved
    std::string saved() const {
        struct StringOutput: OutputStream {
            std::string data;
            void write(const char* d, size_t n) override { data.append(d, n); }
            void close() override {}
        } out;
        {
            std::shared_lock lock(*control->getDocument());
            SaveHandler handler;
            handler.prepareSave(control->getDocument(), fs::path(g_get_tmp_dir()) / "xoj-align.xopp");
            handler.saveTo(&out);
        }
        const size_t from = out.data.find("<layer");
        return out.data.substr(from, out.data.rfind("</layer>") - from);
    }

    UndoRedoHandler& undoStack() const { return *control->getUndoRedoHandler(); }
};

TEST_F(AlignSelectionGtk, oneStepWhichUndoAndRedoTakeBackByteForByte) {
    Shape* a = box(100.3, 100);
    Shape* b = box(220.7, 170.2);
    Stroke* s = addStroke(300.1);
    const std::string before = saved();
    selectAll();
    undoStack().clearContents();

    align(AlignEdge::LEFT);
    EXPECT_NEAR(a->getSnappedBounds().x, 60, 1e-9);
    EXPECT_NEAR(b->getSnappedBounds().x, 60, 1e-9);
    EXPECT_NEAR(s->getSnappedBounds().x, 60, 1e-9);
    EXPECT_DOUBLE_EQ(b->getSnappedBounds().y, 170.2);
    EXPECT_EQ(undoStack().undoDescription(), "Undo: Align");
    EXPECT_EQ(selectionSize(), 3U) << "the same objects stay selected";
    EXPECT_NEAR(xournal->getSelection()->getSnappedBounds().x, 60, 1e-9) << "with the new frame";
    const std::string after = saved();

    UndoRedoController::undo(control.get());
    EXPECT_EQ(saved(), before);
    EXPECT_FALSE(undoStack().canUndo()) << "one step";
    EXPECT_EQ(selectionSize(), 3U);
    UndoRedoController::redo(control.get());
    EXPECT_EQ(saved(), after);
}

TEST_F(AlignSelectionGtk, whatIsInPlaceAlreadyLeavesTheDocumentUnchanged) {
    box(100, 100);
    box(100, 200, 80);
    selectAll();
    undoStack().clearContents();
    undoStack().documentSaved(undoStack().captureState());
    const bool changed = undoStack().isChanged();
    const std::string before = saved();

    align(AlignEdge::LEFT);
    EXPECT_FALSE(undoStack().canUndo());
    EXPECT_EQ(undoStack().isChanged(), changed);
    EXPECT_EQ(saved(), before);
    EXPECT_EQ(selectionSize(), 2U);
}

TEST_F(AlignSelectionGtk, attachedArrowsAreLedToTheirShapesAndStayAttached) {
    Shape* a = box(100, 100);
    Shape* b = box(300, 250);
    a->setBindingId(11);
    b->setBindingId(12);
    ShapeStyle style;
    style.width = 2;
    auto made = Shape::makeLinear(ShapeKind::Arrow, {P{140, 115}, P{300, 265}}, Color(0U), style);
    made->setBinding(ShapeEnd::Start, {11});
    made->setBinding(ShapeEnd::End, {12});
    Shape* arrow = add(std::move(made));
    // As any step which moves a shape leaves it
    edit([&](const DocumentWrite&) {
        xoj::shape::rerouteBindings(*page->getSelectedLayer(),
                                    xoj::shape::LayerBindingTargets(*page->getSelectedLayer()));
    });
    const std::string before = saved();
    const auto pointsBefore = arrow->getPoints();
    selectAll();

    align(AlignEdge::TOP);
    EXPECT_NEAR(b->getSnappedBounds().y, 100, 1e-9);
    EXPECT_EQ(arrow->getBinding(ShapeEnd::Start).target, 11U);
    EXPECT_EQ(arrow->getBinding(ShapeEnd::End).target, 12U);
    EXPECT_NEAR(arrow->getPoints()[1].y, 115, 0.5) << "it follows its shape";
    const std::string after = saved();

    UndoRedoController::undo(control.get());
    EXPECT_EQ(saved(), before);
    EXPECT_EQ(arrow->getPoints(), pointsBefore);
    UndoRedoController::redo(control.get());
    EXPECT_EQ(saved(), after);
}

TEST_F(AlignSelectionGtk, strokesOfAWordMoveTogether) {
    Stroke* one = addStroke(100);
    Stroke* two = addStroke(108);
    Shape* b = box(20, 300);
    selectAll();
    align(AlignEdge::LEFT);
    EXPECT_NEAR(one->getSnappedBounds().x, 20, 1e-9);
    EXPECT_NEAR(two->getSnappedBounds().x, 20, 1e-9);
    EXPECT_DOUBLE_EQ(two->getSnappedBounds().y - one->getSnappedBounds().y, 8);
    EXPECT_DOUBLE_EQ(b->getSnappedBounds().x, 20);
}

TEST_F(AlignSelectionGtk, oneObjectIsAlignedToThePage) {
    Shape* a = box(100, 100);
    selectAll();
    EXPECT_EQ(target(), AlignTo::PAGE);
    alignTo(AlignTo::SELECTION);
    EXPECT_EQ(target(), AlignTo::PAGE) << "there is nothing else to line up with";
    align(AlignEdge::BOTH);
    EXPECT_NEAR(a->getSnappedBounds().x, (page->getWidth() - 40) / 2, 1e-9);
    EXPECT_NEAR(a->getSnappedBounds().y, (page->getHeight() - 30) / 2, 1e-9);
}

TEST_F(AlignSelectionGtk, thePageStaysChosenUntilTheSelectionEnds) {
    Shape* a = box(100, 100);
    Shape* b = box(300, 200);
    selectAll();
    EXPECT_EQ(target(), AlignTo::SELECTION);
    alignTo(AlignTo::PAGE);
    align(AlignEdge::LEFT);
    EXPECT_NEAR(a->getSnappedBounds().x, 0, 1e-9);
    EXPECT_NEAR(b->getSnappedBounds().x, 0, 1e-9);
    EXPECT_EQ(target(), AlignTo::PAGE);
    UndoRedoController::undo(control.get());
    pump();
    EXPECT_EQ(target(), AlignTo::PAGE);

    control->clearSelection();
    pump();
    selectAll();
    EXPECT_EQ(target(), AlignTo::SELECTION);
}

TEST_F(AlignSelectionGtk, theCommandsAreOffWhenThereIsNothingToAlign) {
    EXPECT_FALSE(enabled(Action::ALIGN_SELECTION));
    EXPECT_FALSE(enabled(Action::ALIGN_TO));
    Shape* a = box(100, 100);
    a->setBindingId(11);
    ShapeStyle style;
    auto arrow = Shape::makeLinear(ShapeKind::Arrow, {P{140, 115}, P{300, 300}}, Color(0U), style);
    arrow->setBinding(ShapeEnd::Start, {11});
    Shape* attached = add(std::move(arrow));
    xournal->setSelection(
            SelectionFactory::createFromElementOnActiveLayer(control.get(), page, view, attached).release());
    pump();
    EXPECT_FALSE(enabled(Action::ALIGN_SELECTION)) << "attached arrows follow their shapes";
    selectAll();
    EXPECT_TRUE(enabled(Action::ALIGN_SELECTION));
    control->clearSelection();
    pump();
    EXPECT_FALSE(enabled(Action::ALIGN_SELECTION));
}

TEST_F(AlignSelectionGtk, theKeysStayWithTextFields) {
    for (guint key: {GDK_KEY_a, GDK_KEY_h, GDK_KEY_d, GDK_KEY_w, GDK_KEY_v, GDK_KEY_s, GDK_KEY_b}) {
        EXPECT_TRUE(xoj::keys::textFieldKeepsAccelerator(app, key, GDK_ALT_MASK)) << gdk_keyval_name(key);
    }
    char** accels = gtk_application_get_accels_for_action(app, "win.align-selection(uint64 4)");
    EXPECT_STREQ(accels[0], "<Alt>v");
    g_strfreev(accels);
}

}  // namespace
