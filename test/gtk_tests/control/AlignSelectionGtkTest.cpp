/*
 * Xournal++
 *
 * "Align Selection" in a window: what the commands do to the document, undo, and when they can be used
 *
 * @license GNU GPLv2 or later
 */

#include <memory>
#include <optional>
#include <shared_mutex>
#include <string>
#include <vector>

#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "control/UndoRedoController.h"
#include "control/actions/ActionDatabase.h"
#include "control/align/AlignController.h"
#include "control/stylebar/StyleBarController.h"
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
using xoj::align::SpaceAxis;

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

    void space(SpaceAxis axis) {
        ASSERT_TRUE(enabled(Action::SPACE_SELECTION));
        gtk_widget_activate_action(GTK_WIDGET(window->getWindow()), "win.space-selection", "t",
                                   static_cast<guint64>(axis));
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

    /// A click on the selection, as the devices make it (see SelectionPressGtkTest)
    void click(double x, double y) {
        control->getAlignController().clickAt(x, y);
        pump();
    }
    void next() {
        ASSERT_TRUE(enabled(Action::ALIGN_TO_NEXT));
        gtk_widget_activate_action(GTK_WIDGET(window->getWindow()), "win.align-to-next", nullptr);
        pump();
    }
    std::optional<xoj::util::Rectangle<double>> pinned() const {
        const EditSelection* sel = xournal->getSelection();
        return sel ? sel->getPinned() : std::nullopt;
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

TEST_F(AlignSelectionGtk, undoAndRedoDoNotTakeTheSelectionFromTheStyleBar) {
    box(100, 100);
    box(200, 150);
    selectAll();
    align(AlignEdge::LEFT);

    // What closes an open popover: another kind of target, or another selection
    auto* styleBar = control->getStyleBarController();
    const auto before = styleBar->state();
    ASSERT_EQ(before.kind, xoj::stylebar::ContextKind::Selection);
    int told = 0;
    styleBar->setStateListener([&] {
        ++told;
        const auto now = styleBar->state();
        EXPECT_EQ(now.kind, before.kind);
        EXPECT_EQ(now.targetKey, before.targetKey);
    });
    UndoRedoController::undo(control.get());
    EXPECT_GE(told, 1);
    told = 0;
    UndoRedoController::redo(control.get());
    EXPECT_GE(told, 1);
    styleBar->setStateListener({});
}

/// By the commands, as the keys and the buttons do it
TEST_F(AlignSelectionGtk, theUndoAndRedoCommandsKeepTheSelectionAndTheChosenObject) {
    box(100, 100);
    box(200, 150);
    selectAll();
    gtk_widget_activate_action(GTK_WIDGET(window->getWindow()), "win.align-to-next", nullptr);
    pump();
    ASSERT_TRUE(window->getXournal()->getSelection()->getPinned());
    align(AlignEdge::LEFT);

    for (const char* command: {"win.undo", "win.redo", "win.undo", "win.redo"}) {
        SCOPED_TRACE(command);
        ASSERT_TRUE(gtk_widget_activate_action(GTK_WIDGET(window->getWindow()), command, nullptr));
        pump();
        const EditSelection* selection = window->getXournal()->getSelection();
        ASSERT_TRUE(selection);
        EXPECT_EQ(selection->getElementsView().size(), 2U);
        EXPECT_TRUE(selection->getPinned());
    }
}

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

TEST_F(AlignSelectionGtk, equalSpacesAreOneStepOfTheirOwn) {
    Shape* a = box(20, 100);
    Shape* b = box(80, 200);
    Shape* c = box(300, 150, 60);
    const std::string before = saved();
    selectAll();
    undoStack().clearContents();
    alignTo(AlignTo::PAGE);  // it has no effect on the spaces

    space(SpaceAxis::ACROSS);
    EXPECT_NEAR(a->getSnappedBounds().x, 20, 1e-9);
    EXPECT_NEAR(b->getSnappedBounds().x, 160, 1e-9);
    EXPECT_NEAR(c->getSnappedBounds().x, 300, 1e-9);
    EXPECT_NEAR(b->getSnappedBounds().y, 200, 1e-9);
    EXPECT_EQ(undoStack().undoDescription(), "Undo: Space evenly");
    EXPECT_EQ(selectionSize(), 3U);
    const std::string after = saved();

    space(SpaceAxis::ACROSS);  // equal already
    EXPECT_EQ(saved(), after);
    UndoRedoController::undo(control.get());
    EXPECT_EQ(saved(), before);
    EXPECT_FALSE(undoStack().canUndo()) << "one step";
    UndoRedoController::redo(control.get());
    EXPECT_EQ(saved(), after);

    space(SpaceAxis::DOWN);
    EXPECT_NEAR(c->getSnappedBounds().y, 150, 1e-9);
    EXPECT_FALSE(undoStack().canRedo());
}

TEST_F(AlignSelectionGtk, equalSpacesTakeThreeObjectsWhichCanMove) {
    box(20, 100);
    box(80, 200);
    selectAll();
    EXPECT_TRUE(enabled(Action::ALIGN_SELECTION));
    EXPECT_FALSE(enabled(Action::SPACE_SELECTION));

    auto mark = std::make_unique<Stroke>();  // as the PDF text tool makes it
    mark->setToolType(StrokeTool::HIGHLIGHTER);
    mark->setStrokeCapStyle(StrokeCapStyle::BUTT);
    mark->setWidth(10);
    mark->addPoint(Point(200, 50));
    mark->addPoint(Point(280, 50));
    Stroke* m = add(std::move(mark));
    control->clearSelection();
    selectAll();
    EXPECT_FALSE(enabled(Action::SPACE_SELECTION)) << "a mark on PDF text is no third object";

    Shape* c = box(300, 330);
    control->clearSelection();
    selectAll();
    space(SpaceAxis::DOWN);
    EXPECT_DOUBLE_EQ(m->getSnappedBounds().y, 50) << "it stays";
    EXPECT_NEAR(c->getSnappedBounds().y, 330, 1e-9);
    control->clearSelection();
    pump();
    EXPECT_FALSE(enabled(Action::SPACE_SELECTION));
}

TEST_F(AlignSelectionGtk, theStyleBarIsToldWhatTheActionsAreAndSeesTheSameObjectsThroughout) {
    auto& bar = *control->getStyleBarController();
    const auto offer = [&]() { return bar.state().align.value_or(xoj::align::AlignOffer{}); };
    EXPECT_FALSE(bar.state().align.has_value()) << "nothing is selected";
    box(20, 100);
    Shape* b = box(80, 200);
    Shape* c = box(300, 150, 60);
    selectAll();
    EXPECT_TRUE(offer().align);
    EXPECT_TRUE(offer().space);
    EXPECT_EQ(offer().target, AlignTo::SELECTION);

    // As the bar does it. A popover closes when the target is another one
    std::vector<xoj::stylebar::StyleBarState> seen;
    const size_t key = bar.state().targetKey;
    bar.setStateListener([&]() { seen.push_back(bar.state()); });
    bar.apply({.align = SpaceAxis::ACROSS});
    pump();
    EXPECT_NEAR(b->getSnappedBounds().x, 160, 1e-9);
    bar.apply({.align = AlignTo::PAGE});
    pump();
    ASSERT_FALSE(seen.empty());
    EXPECT_EQ(seen.back().align->target, AlignTo::PAGE);
    EXPECT_EQ(target(), AlignTo::PAGE);
    align(AlignEdge::RIGHT);  // as a key does it
    EXPECT_NEAR(c->getSnappedBounds().x, page->getWidth() - 60, 1e-9);
    for (const auto& st: seen) {
        EXPECT_EQ(st.kind, xoj::stylebar::ContextKind::Selection);
        EXPECT_EQ(st.targetKey, key);
    }

    // The menu tells the bar too, and nothing goes past an action which is off
    seen.clear();
    alignTo(AlignTo::SELECTION);
    ASSERT_FALSE(seen.empty());
    EXPECT_EQ(seen.back().align->target, AlignTo::SELECTION);
    const std::string before = saved();
    control->getActionDatabase()->setBlocked(true);
    bar.apply({.align = AlignEdge::LEFT});
    EXPECT_EQ(saved(), before);
    control->getActionDatabase()->setBlocked(false);
    bar.setStateListener({});
}

TEST_F(AlignSelectionGtk, theOthersLineUpWithTheChosenObject) {
    Shape* a = box(100, 100);
    Shape* b = box(300, 200, 80);
    Shape* c = box(200, 330);
    selectAll();
    undoStack().clearContents();
    EXPECT_FALSE(enabled(Action::ALIGN_TO_CHOSEN));
    EXPECT_FALSE(pinned());

    click(340, 215);  // inside b, which is hollow
    EXPECT_EQ(target(), AlignTo::CHOSEN);
    EXPECT_TRUE(enabled(Action::ALIGN_TO_CHOSEN));
    EXPECT_FALSE(undoStack().canUndo());
    ASSERT_TRUE(pinned());
    EXPECT_EQ(pinned()->x, b->getSelectionBounds().x);

    align(AlignEdge::RIGHT);
    EXPECT_NEAR(b->getSnappedBounds().x, 300, 1e-9) << "it stays";
    EXPECT_NEAR(a->getSnappedBounds().x, 340, 1e-9);
    EXPECT_NEAR(c->getSnappedBounds().x, 340, 1e-9);
    EXPECT_EQ(target(), AlignTo::CHOSEN);
    ASSERT_TRUE(pinned()) << "on the selection which was made anew";
    const std::string after = saved();
    UndoRedoController::undo(control.get());
    pump();
    EXPECT_FALSE(undoStack().canUndo()) << "one step";
    EXPECT_EQ(target(), AlignTo::CHOSEN);
    EXPECT_TRUE(pinned());
    UndoRedoController::redo(control.get());
    pump();
    EXPECT_EQ(saved(), after);
    EXPECT_EQ(target(), AlignTo::CHOSEN);

    click(340, 215);
    EXPECT_EQ(target(), AlignTo::SELECTION);
    EXPECT_FALSE(enabled(Action::ALIGN_TO_CHOSEN));
    EXPECT_FALSE(pinned());
}

TEST_F(AlignSelectionGtk, withoutAChosenObjectTheTargetIsWhatItWasBefore) {
    box(100, 100);
    box(300, 200);
    selectAll();
    alignTo(AlignTo::PAGE);
    click(120, 115);
    EXPECT_EQ(target(), AlignTo::CHOSEN);
    click(320, 215);  // another one
    EXPECT_EQ(target(), AlignTo::CHOSEN);
    EXPECT_NEAR(pinned()->x, 299, 1e-9);
    click(320, 215);
    EXPECT_EQ(target(), AlignTo::PAGE);

    // The target can be another one while an object is chosen, and come back to it
    click(120, 115);
    alignTo(AlignTo::SELECTION);
    EXPECT_FALSE(pinned()) << "it would not stay now";
    EXPECT_TRUE(enabled(Action::ALIGN_TO_CHOSEN));
    alignTo(AlignTo::CHOSEN);
    EXPECT_NEAR(pinned()->x, 99, 1e-9);
    alignTo(AlignTo::PAGE);
    click(120, 115);
    EXPECT_EQ(target(), AlignTo::CHOSEN) << "a click chooses what is not the target";
}

TEST_F(AlignSelectionGtk, theChoiceEndsWithTheSelectionOrWhenOneObjectIsLeft) {
    Shape* a = box(100, 100);
    box(300, 200);
    Shape* c = box(100, 300);
    selectAll();
    click(120, 115);
    ASSERT_TRUE(pinned());

    const auto select = [&](std::vector<Shape*> shapes) {
        InsertionOrderRef order;
        for (Shape* s: shapes) {
            order.emplace_back(s);
        }
        xournal->setSelection(
                SelectionFactory::createFromElementsOnActiveLayer(control.get(), page, view, order).release());
        pump();
    };
    select({a, c});
    EXPECT_TRUE(pinned()) << "it is still selected, with another one";
    select({a});
    EXPECT_FALSE(pinned());
    EXPECT_FALSE(enabled(Action::ALIGN_TO_NEXT));
    select({a, c});
    EXPECT_FALSE(pinned()) << "it was forgotten";

    click(120, 115);
    ASSERT_TRUE(pinned());
    control->clearSelection();
    pump();
    selectAll();
    EXPECT_FALSE(pinned());
    EXPECT_EQ(target(), AlignTo::SELECTION);
}

TEST_F(AlignSelectionGtk, theStatusLineSaysThatAClickAligns) {
    const auto hint = [&] { return std::string(gtk_label_get_text(GTK_LABEL(window->get("statusHint")))); };
    box(100, 100);
    selectAll();
    EXPECT_EQ(hint(), "Del delete · arrows nudge");
    box(300, 200);
    selectAll();
    EXPECT_EQ(hint(), "Del delete · arrows nudge · click again: align to it");
    control->clearSelection();
    pump();
    EXPECT_EQ(hint(), "Ctrl+K commands · ? shortcuts");
}

TEST_F(AlignSelectionGtk, aWordIsChosenAsAWhole) {
    Stroke* one = addStroke(100);
    Stroke* two = addStroke(108);
    Shape* b = box(300, 300);
    selectAll();
    click(100, 108);
    ASSERT_TRUE(pinned());
    EXPECT_NEAR(pinned()->y, 98, 1e-9) << "both strokes are in the frame";
    EXPECT_NEAR(pinned()->y + pinned()->height, 110, 1e-9);
    align(AlignEdge::TOP);
    EXPECT_DOUBLE_EQ(one->getSnappedBounds().y, 100);
    EXPECT_DOUBLE_EQ(two->getSnappedBounds().y, 108);
    EXPECT_NEAR(b->getSnappedBounds().y, 100, 1e-9);
    click(100, 100);  // the other stroke of the word
    EXPECT_FALSE(pinned());
}

TEST_F(AlignSelectionGtk, attachedArrowsAreClickedThroughAndMarksOnPdfTextCanBeChosen) {
    Shape* a = box(100, 100);
    Shape* b = box(300, 100, 100, 100);
    a->setBindingId(11);
    ShapeStyle style;
    style.width = 2;
    auto made = Shape::makeLinear(ShapeKind::Arrow, {P{140, 115}, P{350, 150}}, Color(0U), style);
    made->setBinding(ShapeEnd::Start, {11});
    Shape* arrow = add(std::move(made));
    auto mark = std::make_unique<Stroke>();
    mark->setToolType(StrokeTool::HIGHLIGHTER);
    mark->setStrokeCapStyle(StrokeCapStyle::BUTT);
    mark->setWidth(10);
    mark->addPoint(Point(200, 250));
    mark->addPoint(Point(280, 250));
    Stroke* m = add(std::move(mark));
    selectAll();

    const auto& points = arrow->getPoints();
    const auto onArrow = [&](double f) {
        return P{points[0].x + f * (points[1].x - points[0].x), points[0].y + f * (points[1].y - points[0].y)};
    };
    click(onArrow(0.4).x, onArrow(0.4).y);  // between the boxes
    EXPECT_FALSE(pinned());
    click(onArrow(0.95).x, onArrow(0.95).y);  // over the inside of b
    ASSERT_TRUE(pinned());
    EXPECT_NEAR(pinned()->x, b->getSelectionBounds().x, 1e-9);

    click(240, 250);
    EXPECT_NEAR(pinned()->x, m->getSelectionBounds().x, 1e-9);
    align(AlignEdge::BOTTOM);
    EXPECT_NEAR(a->getSnappedBounds().y + 30, m->getSnappedBounds().y + m->getSnappedBounds().height, 1e-9);
}

TEST_F(AlignSelectionGtk, altNGoesThroughTheObjectsInReadingOrderAndThenToNone) {
    box(300, 200);
    box(300, 100);
    box(100, 105);
    selectAll();
    undoStack().clearContents();
    char** accels = gtk_application_get_accels_for_action(app, "win.align-to-next");
    EXPECT_STREQ(accels[0], "<Alt>n");
    g_strfreev(accels);
    EXPECT_TRUE(xoj::keys::textFieldKeepsAccelerator(app, GDK_KEY_n, GDK_ALT_MASK));
    for (int round = 0; round < 2; ++round) {
        for (const auto& [x, y]: {P{100, 105}, P{300, 100}, P{300, 200}}) {
            next();
            ASSERT_TRUE(pinned());
            EXPECT_NEAR(pinned()->x, x - 1, 1e-9);
            EXPECT_NEAR(pinned()->y, y - 1, 1e-9);
            EXPECT_EQ(target(), AlignTo::CHOSEN);
        }
        next();
        EXPECT_FALSE(pinned());
        EXPECT_EQ(target(), AlignTo::SELECTION);
    }
    EXPECT_FALSE(undoStack().canUndo());
    control->clearSelection();
    pump();
    EXPECT_FALSE(enabled(Action::ALIGN_TO_NEXT));
}

/// The mark goes with its object while the selection is dragged, resized and turned, and is right after the release
TEST_F(AlignSelectionGtk, theFrameFollowsTheObject) {
    Shape* a = box(100, 100, 60, 40);
    box(300, 250);
    selectAll();
    click(120, 115);
    const auto expectAround = [&](const char* when) {
        const auto& b = a->getSelectionBounds();
        ASSERT_TRUE(pinned()) << when;
        EXPECT_NEAR(pinned()->x, b.x, 1e-6) << when;
        EXPECT_NEAR(pinned()->y, b.y, 1e-6) << when;
        EXPECT_NEAR(pinned()->width, b.width, 1e-6) << when;
        EXPECT_NEAR(pinned()->height, b.height, 1e-6) << when;
    };
    EditSelection* sel = xournal->getSelection();
    const auto before = sel->getPaintBoundsInView();
    sel->mouseDown(CURSOR_SELECTION_MOVE, 120, 115);
    sel->mouseMove(160, 145, true, false);
    // The bounds have the handles too, which look different meanwhile
    EXPECT_NEAR(sel->getPaintBoundsInView().minX, before.minX + 40, 3) << "during the drag";
    sel->mouseUp();
    expectAround("moved");
    const auto r = sel->getRect();
    sel->mouseDown(CURSOR_SELECTION_ROTATE, r.x + r.width / 2, r.y - 20);
    sel->mouseMove(r.x + r.width + 50, r.y + 20, true, false);
    sel->mouseUp();
    EXPECT_NE(sel->getRotation(), 0);
    expectAround("turned");
    EXPECT_EQ(target(), AlignTo::CHOSEN);
}

TEST_F(AlignSelectionGtk, theKeysStayWithTextFields) {
    for (guint key: {GDK_KEY_a, GDK_KEY_h, GDK_KEY_d, GDK_KEY_w, GDK_KEY_v, GDK_KEY_s, GDK_KEY_b}) {
        EXPECT_TRUE(xoj::keys::textFieldKeepsAccelerator(app, key, GDK_ALT_MASK)) << gdk_keyval_name(key);
    }
    for (guint key: {GDK_KEY_h, GDK_KEY_v}) {
        const auto modifiers = static_cast<GdkModifierType>(GDK_ALT_MASK | GDK_SHIFT_MASK);
        EXPECT_TRUE(xoj::keys::textFieldKeepsAccelerator(app, key, modifiers)) << gdk_keyval_name(key);
    }
    char** accels = gtk_application_get_accels_for_action(app, "win.align-selection(uint64 4)");
    EXPECT_STREQ(accels[0], "<Alt>v");
    g_strfreev(accels);
}

}  // namespace
