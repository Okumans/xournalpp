#include <memory>   // for unique_ptr, make_unique
#include <string>   // for string, to_string
#include <utility>  // for move

#include <adwaita.h>
#include <config-test.h>
#include <gdk/gdkkeysyms.h>
#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "../TextEditorTestPeer.h"
#include "control/Control.h"
#include "control/ToolHandler.h"
#include "control/UndoRedoController.h"
#include "control/jobs/XournalScheduler.h"
#include "control/layer/LayerController.h"
#include "control/settings/Settings.h"
#include "control/shapestyle/ShapeStyleController.h"
#include "control/tools/EditSelection.h"
#include "control/tools/TextEditor.h"
#include "control/zoom/ZoomControl.h"
#include "gui/GladeSearchpath.h"
#include "gui/MainWindow.h"
#include "gui/PageView.h"
#include "gui/XournalView.h"
#include "gui/inputdevices/InputEvents.h"
#include "gui/inputdevices/PositionInputData.h"
#include "model/Font.h"
#include "model/Layer.h"
#include "model/Shape.h"
#include "model/Text.h"
#include "model/TextAlignment.h"
#include "model/XojPage.h"
#include "undo/UndoRedoHandler.h"

#include "filesystem.h"

namespace {

constexpr const char* LONG_TEXT = "one two three four five six seven eight nine ten eleven twelve thirteen fourteen";

std::unique_ptr<Text> label(const char* text) {
    auto t = std::make_unique<Text>();
    t->setFont(XojFont("Sans", 12));
    t->setAlignment(TextAlignment::CENTER);
    t->setText(text);
    return t;
}

class ShapeLabelEdit: public ::testing::Test {
protected:
    void SetUp() override {
        if (!gtk_init_check() || gdk_display_get_default() == nullptr) {
            GTEST_SKIP() << "Requires a GTK display";
        }
        adw_init();
        paths.addSearchDirectory(fs::path(PROJECT_BINARY_DIR) / "ui");
        paths.addSearchDirectory(fs::path(PROJECT_SOURCE_DIR) / "ui");
        static int appCounter = 0;
        const std::string appId = "com.github.xournalpp.ShapeLabelEditTest.t" + std::to_string(++appCounter);
        app = gtk_application_new(appId.c_str(), G_APPLICATION_NON_UNIQUE);
        GError* regErr = nullptr;
        ASSERT_TRUE(g_application_register(G_APPLICATION(app), nullptr, &regErr))
                << (regErr ? regErr->message : "unknown error");
        control = std::make_unique<Control>(G_APPLICATION(app), &paths);
        control->getSettings()->setAutosaveEnabled(false);
        control->getSettings()->setSnapGrid(false);
        control->getSettings()->setSnapRotation(false);
        control->getSettings()->setStrokeFilterEnabled(false);
        window = std::make_unique<MainWindow>(&paths, control.get(), app);
        control->initWindow(window.get(), true);
        window->populate(&paths);
        control->openFileWithoutSavingTheCurrentDocument({}, false, -1, [](bool) {});
        page = control->getCurrentPage();
        ASSERT_TRUE(page);
        window->show(nullptr);
        while (g_main_context_iteration(nullptr, false)) {}
        control->getZoomControl()->setZoom(1.0);
        control->getScheduler()->start();
        pageView = window->getXournal()->getViewFor(0);
        ASSERT_NE(pageView, nullptr);
        auto* display = gtk_widget_get_display(window->getXournal()->getWidget());
        device = DeviceId(gdk_seat_get_pointer(gdk_display_get_default_seat(display)));
    }

    void TearDown() override {
        if (control) {
            if (pageView) {
                pageView->endText();
            }
            control->clearSelection();
            control->getScheduler()->stop();
            while (g_main_context_iteration(nullptr, false)) {}
        }
        window.reset();
        while (g_main_context_iteration(nullptr, false)) {}
        control.reset();
        if (app) {
            g_object_unref(app);
            app = nullptr;
        }
        while (g_main_context_iteration(nullptr, false)) {}
    }

    PositionInputData pos(double x, double y) const {
        PositionInputData p{};
        p.x = x;
        p.y = y;
        p.pressure = Point::NO_PRESSURE;
        p.state = GdkModifierType(0);
        p.deviceId = device;
        return p;
    }

    /// A whole double-click as the input handler delivers it: press, release, press, double-press, release
    void doubleClick(double x, double y) {
        const auto p = pos(x, y);
        pageView->onButtonPressEvent(p);
        pageView->onButtonReleaseEvent(p);
        pageView->onButtonPressEvent(p);
        pageView->onButtonDoublePressEvent(p);
        pageView->onButtonReleaseEvent(p);
        while (g_main_context_iteration(nullptr, false)) {}
    }

    /// Hollow rectangle with the frame centred on (200, 150), 200 x 100
    Shape* addRectangle(double height = 100) {
        ShapeStyle style;
        style.corners = ShapeCorners::Sharp;
        auto shape = Shape::makeClosed(ShapeKind::Rectangle, {{200, 150}, 200, height, 0}, Color(0xff0000ffU), style);
        Shape* raw = shape.get();
        page->getSelectedLayer()->addElement(std::move(shape));
        return raw;
    }

    size_t count(ElementType type) const {
        size_t n = 0;
        for (const auto* e: page->getSelectedLayer()->getElementsView()) {
            n += e->getType() == type;
        }
        return n;
    }

    TextEditor* editor() const { return pageView->getTextEditor(); }

    GladeSearchpath paths;
    GtkApplication* app = nullptr;
    std::unique_ptr<Control> control;
    std::unique_ptr<MainWindow> window;
    PageRef page;
    XojPageView* pageView = nullptr;
    DeviceId device;
};

}  // namespace

TEST_F(ShapeLabelEdit, DoubleClickOpensEditorOnUnselectedShape) {
    for (const auto tool: {TOOL_SMART_SELECT, TOOL_SELECT_RECT, TOOL_SELECT_REGION, TOOL_SELECT_OBJECT}) {
        SCOPED_TRACE(int(tool));
        control->selectTool(tool);
        Shape* shape = addRectangle();
        // The hollow centre: a single click there selects nothing, the double-click edits the label
        doubleClick(200, 150);
        ASSERT_NE(editor(), nullptr);
        EXPECT_EQ(editor()->getLabelShape(), shape);
        EXPECT_TRUE(shape->isLabelInEditing());
        EXPECT_EQ(window->getXournal()->getSelection(), nullptr) << "the label edit leaves nothing selected";
        pageView->endText();
        EXPECT_FALSE(shape->isLabelInEditing());

        // On the outline: the first click selects the shape, the double-click still edits its label
        doubleClick(200, 100);
        ASSERT_NE(editor(), nullptr);
        EXPECT_EQ(editor()->getLabelShape(), shape);
        EXPECT_EQ(window->getXournal()->getSelection(), nullptr);
        pageView->endText();
        EXPECT_FALSE(control->getUndoRedoHandler()->canUndo()) << "opening and closing adds no undo step";
        page->getSelectedLayer()->clearNoFree();  // frees the shape
    }
}

TEST_F(ShapeLabelEdit, CommitAddsOneUndoAndUndoRestoresFrame) {
    control->selectTool(TOOL_SMART_SELECT);
    Shape* shape = addRectangle(40);
    doubleClick(200, 150);
    ASSERT_NE(editor(), nullptr);
    TextEditorTestPeer::commitString(editor(), LONG_TEXT);
    // Esc commits
    ASSERT_TRUE(pageView->onKeyPressEvent(KeyEvent{GDK_KEY_Escape, GdkModifierType(0), nullptr}));
    ASSERT_EQ(editor(), nullptr);

    ASSERT_NE(shape->getLabel(), nullptr);
    EXPECT_EQ(shape->getLabel()->getText(), LONG_TEXT);
    EXPECT_EQ(static_cast<TextAlignment::Value>(shape->getLabel()->getAlign()), TextAlignment::CENTER);
    EXPECT_EQ(shape->getLabel()->getColor(), Color(0xff0000ffU));
    const double grown = shape->getFrame().height;
    EXPECT_GT(grown, 41) << "the box grows on commit";
    EXPECT_NEAR(shape->getFrame().centre.y, 150, 1e-9) << "about its centre";

    auto* undo = control->getUndoRedoHandler();
    ASSERT_TRUE(undo->canUndo());
    undo->undo();
    EXPECT_EQ(shape->getLabel(), nullptr);
    EXPECT_DOUBLE_EQ(shape->getFrame().height, 40);
    EXPECT_DOUBLE_EQ(shape->getUnfittedHeight(), 40);
    EXPECT_FALSE(undo->canUndo()) << "one undo step";
    undo->redo();
    ASSERT_NE(shape->getLabel(), nullptr);
    EXPECT_EQ(shape->getLabel()->getText(), LONG_TEXT);
    EXPECT_DOUBLE_EQ(shape->getFrame().height, grown);
}

TEST_F(ShapeLabelEdit, EmptyClearsLabel) {
    control->selectTool(TOOL_SMART_SELECT);
    Shape* shape = addRectangle();
    shape->setLabel(label("Hello"));
    doubleClick(200, 150);
    ASSERT_NE(editor(), nullptr);
    editor()->selectAtCursor(TextEditor::SelectType::ALL);
    editor()->deleteFromCursor(GTK_DELETE_CHARS, 1);
    ASSERT_TRUE(editor()->bufferEmpty());
    pageView->endText();
    EXPECT_EQ(shape->getLabel(), nullptr);

    auto* undo = control->getUndoRedoHandler();
    ASSERT_TRUE(undo->canUndo());
    undo->undo();
    ASSERT_NE(shape->getLabel(), nullptr);
    EXPECT_EQ(shape->getLabel()->getText(), "Hello");
}

TEST_F(ShapeLabelEdit, NoChangeNoUndo) {
    control->selectTool(TOOL_SMART_SELECT);
    Shape* shape = addRectangle();
    shape->setLabel(label("short"));
    // Shrink so the label holds the box open: the unfitted height differs from the frame height
    shape->scale(200, 150, 1.0, 0.2, 0, false);
    const auto frame = shape->getFrame();
    const double unfitted = shape->getUnfittedHeight();
    ASSERT_GT(frame.height, unfitted + 1);

    doubleClick(200, 150);
    ASSERT_NE(editor(), nullptr);
    EXPECT_EQ(editor()->getLabelShape(), shape);
    pageView->endText();

    EXPECT_FALSE(control->getUndoRedoHandler()->canUndo());
    EXPECT_DOUBLE_EQ(shape->getFrame().height, frame.height);
    EXPECT_DOUBLE_EQ(shape->getUnfittedHeight(), unfitted) << "an unchanged label is not set again";
    EXPECT_FALSE(shape->isLabelInEditing());
}

TEST_F(ShapeLabelEdit, PenDoubleTapDrawsDots) {
    control->selectTool(TOOL_PEN);
    Shape* shape = addRectangle();
    doubleClick(200, 150);
    EXPECT_EQ(editor(), nullptr);
    EXPECT_FALSE(shape->isLabelInEditing());
    EXPECT_GE(count(ELEMENT_STROKE), 1U) << "the pen draws where it taps";
    EXPECT_EQ(shape->getLabel(), nullptr);
}

TEST_F(ShapeLabelEdit, TextBoxOnTopWins) {
    control->selectTool(TOOL_SMART_SELECT);
    Shape* shape = addRectangle();
    auto text = std::make_unique<Text>();
    text->setText("On top");
    text->setFont(XojFont("Sans", 14));
    text->move(180, 140);
    page->getSelectedLayer()->addElement(std::move(text));
    doubleClick(185, 147);
    ASSERT_NE(editor(), nullptr);
    EXPECT_EQ(editor()->getLabelShape(), nullptr) << "the text box is edited, not the label";
    EXPECT_FALSE(shape->isLabelInEditing());
}

TEST_F(ShapeLabelEdit, ArrowLabel) {
    control->selectTool(TOOL_SMART_SELECT);
    ShapeStyle style;
    auto owned = Shape::makeLinear(ShapeKind::Arrow, {{100, 300}, {400, 300}}, Color(0x000000ffU), style);
    Shape* arrow = owned.get();
    page->getSelectedLayer()->addElement(std::move(owned));
    doubleClick(250, 300);
    ASSERT_NE(editor(), nullptr);
    EXPECT_EQ(editor()->getLabelShape(), arrow);
    TextEditorTestPeer::commitString(editor(), "go");
    pageView->endText();
    ASSERT_NE(arrow->getLabel(), nullptr);
    EXPECT_EQ(arrow->getLabel()->getText(), "go");

    // The line is cut around the label; a double-click on the label text still edits it
    const auto box = arrow->getLabel()->getBoundingBox();
    doubleClick(box.x + box.width / 2, box.y + 1);
    ASSERT_NE(editor(), nullptr);
    EXPECT_EQ(editor()->getLabelShape(), arrow);
}

// Review fix round 1: whatever ends the label editor, the label is committed first and nothing outlives it

TEST_F(ShapeLabelEdit, ToolChangeToTextCommitsTheLabel) {
    control->selectTool(TOOL_SMART_SELECT);
    Shape* shape = addRectangle();
    doubleClick(200, 150);
    ASSERT_NE(editor(), nullptr);
    TextEditorTestPeer::commitString(editor(), "x");
    // The Text tool used to keep the editor open; going back to a select tool then turned the freed label copy into
    // a selection
    control->selectTool(TOOL_TEXT);
    EXPECT_EQ(editor(), nullptr);
    ASSERT_NE(shape->getLabel(), nullptr);
    EXPECT_EQ(shape->getLabel()->getText(), "x");
    EXPECT_FALSE(shape->isLabelInEditing());
    control->selectTool(TOOL_SMART_SELECT);
    EXPECT_EQ(window->getXournal()->getSelection(), nullptr);
    EXPECT_EQ(count(ELEMENT_TEXT), 0U) << "the label never becomes a text box";
    EXPECT_EQ(shape->getLabel()->getText(), "x");
}

TEST_F(ShapeLabelEdit, ToolChangeToPenCommitsTheLabel) {
    control->selectTool(TOOL_SELECT_RECT);
    Shape* shape = addRectangle();
    doubleClick(200, 150);
    ASSERT_NE(editor(), nullptr);
    TextEditorTestPeer::commitString(editor(), "pen");
    control->selectTool(TOOL_PEN);
    EXPECT_EQ(editor(), nullptr);
    ASSERT_NE(shape->getLabel(), nullptr);
    EXPECT_EQ(shape->getLabel()->getText(), "pen");
    EXPECT_FALSE(shape->isLabelInEditing());
}

TEST_F(ShapeLabelEdit, UndoWhileEditingCommitsThenUndoes) {
    control->selectTool(TOOL_SMART_SELECT);
    Shape* shape = addRectangle();
    doubleClick(200, 150);
    ASSERT_NE(editor(), nullptr);
    TextEditorTestPeer::commitString(editor(), "typed");
    UndoRedoController::undo(control.get());
    EXPECT_EQ(editor(), nullptr);
    EXPECT_EQ(shape->getLabel(), nullptr);
    EXPECT_FALSE(shape->isLabelInEditing());
    UndoRedoController::redo(control.get());
    ASSERT_NE(shape->getLabel(), nullptr);
    EXPECT_EQ(shape->getLabel()->getText(), "typed");
}

TEST_F(ShapeLabelEdit, DeletingTheLayerWhileEditing) {
    control->selectTool(TOOL_SMART_SELECT);
    control->getLayerController()->addNewLayer(false);
    addRectangle();
    doubleClick(200, 150);
    ASSERT_NE(editor(), nullptr);
    TextEditorTestPeer::commitString(editor(), "gone");
    // The shape goes away with its layer: the editor is ended (and writes the label) before that
    control->getLayerController()->deleteCurrentLayer();
    EXPECT_EQ(editor(), nullptr);
    EXPECT_EQ(count(ELEMENT_SHAPE), 0U);
    // Undo brings back the layer with the shape and its label
    UndoRedoController::undo(control.get());
    while (g_main_context_iteration(nullptr, false)) {}
    const Shape* back = nullptr;
    for (const auto* l: page->getLayers()) {
        for (const auto* e: l->getElementsView()) {
            if (e->getType() == ELEMENT_SHAPE) {
                back = static_cast<const Shape*>(e);
            }
        }
    }
    ASSERT_NE(back, nullptr);
    ASSERT_NE(back->getLabel(), nullptr);
    EXPECT_EQ(back->getLabel()->getText(), "gone");
}

TEST_F(ShapeLabelEdit, MultiLayerToolsReachShapesOnOtherLayers) {
    Shape* shape = addRectangle();  // on layer 1
    control->getLayerController()->addNewLayer(false);
    ASSERT_EQ(page->getSelectedLayerId(), 2U);

    control->selectTool(TOOL_SELECT_RECT);
    doubleClick(200, 150);
    EXPECT_EQ(editor(), nullptr) << "a single-layer tool only sees the active layer";

    control->selectTool(TOOL_SELECT_MULTILAYER_RECT);
    doubleClick(200, 150);
    ASSERT_NE(editor(), nullptr);
    EXPECT_EQ(editor()->getLabelShape(), shape);
    EXPECT_EQ(page->getSelectedLayerId(), 1U) << "the shape's layer becomes the active one";
}

TEST_F(ShapeLabelEdit, DoubleClickInsideAnOpenLabelSelectsAWord) {
    for (const auto tool: {TOOL_SELECT_RECT, TOOL_SELECT_REGION, TOOL_SELECT_OBJECT, TOOL_SMART_SELECT}) {
        SCOPED_TRACE(int(tool));
        control->selectTool(tool);
        Shape* shape = addRectangle();
        shape->setLabel(label("Hello world"));
        doubleClick(200, 150);
        TextEditor* first = editor();
        ASSERT_NE(first, nullptr);
        const auto box = shape->getLabel()->getBoundingBox();
        doubleClick(box.x + 4, box.y + box.height / 2);
        EXPECT_EQ(editor(), first) << "the editor stays open (it is not ended and reopened)";
        EXPECT_TRUE(gtk_text_buffer_get_has_selection(TextEditorTestPeer::buffer(editor())))
                << "the double-click selects the word under it";
        pageView->endText();
        EXPECT_EQ(shape->getLabel()->getText(), "Hello world");
        page->getSelectedLayer()->clearNoFree();  // frees the shape
    }
}

TEST_F(ShapeLabelEdit, StyleRowCannotReachALabelThatIsBeingEdited) {
    // The Text group of the style row is hidden while a label is edited, and its edits are dropped (see
    // ShapeStyleController::labelEditorOpen). In the app the situation cannot even arise: opening the label editor
    // clears the selection, and selecting something ends the editor first. This pins both down.
    control->selectTool(TOOL_SMART_SELECT);
    Shape* edited = addRectangle();
    auto other = Shape::makeClosed(ShapeKind::Rectangle, {{500, 400}, 100, 60, 0}, Color(0xff00ff00U), {});
    other->setLabel(label("other"));
    Shape* otherRaw = other.get();
    page->getSelectedLayer()->addElement(std::move(other));

    auto* controller = control->getShapeStyleController();
    ASSERT_NE(controller, nullptr);

    // No editor: the Text group applies to a selected labelled shape
    {
        auto selected = SelectionFactory::createFromElementOnActiveLayer(control.get(), page, pageView, otherRaw);
        window->getXournal()->setSelection(selected.release());
        EXPECT_EQ(controller->state().mode, xoj::shapestyle::RowMode::Selection);
        EXPECT_TRUE(controller->state().summary.hasLabel);
        control->clearSelection();
    }

    // Editor open: nothing is selected, so the row is hidden and an edit goes nowhere
    doubleClick(200, 150);
    ASSERT_NE(editor(), nullptr);
    ASSERT_EQ(editor()->getLabelShape(), edited);
    EXPECT_EQ(controller->state().mode, xoj::shapestyle::RowMode::Hidden);
    xoj::shapestyle::ShapeStyleEdit edit;
    edit.labelSize = 40;
    controller->apply(edit);
    EXPECT_EQ(edited->getLabel(), nullptr) << "the label being edited is not touched";
    EXPECT_TRUE(edited->isLabelInEditing());
    ASSERT_NE(editor(), nullptr);

    // Selecting a shape while editing commits the editor first
    TextEditorTestPeer::commitString(editor(), "typed");
    auto selected = SelectionFactory::createFromElementOnActiveLayer(control.get(), page, pageView, otherRaw);
    window->getXournal()->setSelection(selected.release());
    EXPECT_EQ(editor(), nullptr);
    ASSERT_NE(edited->getLabel(), nullptr);
    EXPECT_EQ(edited->getLabel()->getText(), "typed");
    EXPECT_FALSE(edited->isLabelInEditing());
    control->clearSelection();
}
