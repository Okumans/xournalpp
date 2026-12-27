#include <algorithm>  // for max
#include <clocale>    // for setlocale
#include <memory>     // for unique_ptr, make_unique
#include <mutex>      // for lock_guard
#include <string>     // for string, to_string
#include <utility>    // for move
#include <vector>     // for vector

#include <adwaita.h>
#include <config-test.h>
#include <gdk/gdkkeysyms.h>
#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "../PageViewTestPeer.h"
#include "../TextEditorTestPeer.h"
#include "control/Control.h"
#include "control/ToolHandler.h"
#include "control/UndoRedoController.h"
#include "control/actions/ActionDatabase.h"
#include "control/files/DocumentOpener.h"
#include "control/jobs/XournalScheduler.h"
#include "control/layer/LayerController.h"
#include "control/settings/Settings.h"
#include "control/stylebar/StyleBarController.h"
#include "control/tools/EditSelection.h"
#include "control/tools/TextEditor.h"
#include "control/toolstyle/ToolController.h"  // for ToolController
#include "control/zoom/ZoomControl.h"
#include "gui/GladeSearchpath.h"
#include "gui/MainWindow.h"
#include "gui/PageView.h"
#include "gui/XournalView.h"
#include "gui/dialog/LinkDialog.h"
#include "gui/inputdevices/InputEvents.h"
#include "gui/inputdevices/PositionInputData.h"
#include "model/Font.h"
#include "model/Layer.h"
#include "model/Shape.h"
#include "model/Text.h"
#include "model/TextAlignment.h"
#include "model/XojPage.h"
#include "undo/UndoRedoHandler.h"
#include "util/Range.h"
#include "util/Rectangle.h"
#include "util/matrix/RectangleMultiply.h"
#include "view/Repaintable.h"
#include "view/overlays/TextEditionView.h"

#include "DocumentEdit.h"
#include "filesystem.h"

/// Reads the page view's pending rerender rectangles (a friend of XojPageView)
namespace {

/// Records the regions a TextEditionView asks to repaint
class RecordingRepaintable final: public xoj::view::Repaintable {
public:
    Range getVisiblePart() const override { return Range(0, 0, 10000, 10000); }
    double getZoom() const override { return 1.0; }
    ZoomControl* getZoomControl() const override { return nullptr; }
    double getWidth() const override { return 10000; }
    double getHeight() const override { return 10000; }
    xoj::util::Point<double> toWidgetCoordinates(const xoj::util::Point<double>& p) const override { return p; }
    xoj::util::Rectangle<double> toWidgetCoordinates(const xoj::util::Rectangle<double>& r) const override { return r; }
    void flagDirtyRegion(const Range& rg) const override { dirty = dirty.unite(rg); }
    void drawAndDeleteToolView(xoj::view::ToolView* v, const Range& rg) override {
        dirty = dirty.unite(rg);
        delete v;  // what the page view does: the view must not outlive its pool
    }
    void deleteOverlayView(xoj::view::OverlayView*, Range) override {}
    cairo_operator_t getHighlighterOperator() const override { return CAIRO_OPERATOR_MULTIPLY; }

    mutable Range dirty;  ///< Union of everything flagged since the last reset
};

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
        control->getDocumentOpener().openFileWithoutSavingTheCurrentDocument({}, false, -1, [](bool) {});
        page = control->getCurrentPage();
        ASSERT_TRUE(page);
        window->show(nullptr);
        while (g_main_context_iteration(nullptr, false)) {}
        control->getZoomControl()->setZoomFitMode(false);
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

    /// Changes a shown document with it locked
    template <class Change>
    void edit(Change&& change) {
        xoj::test::editDocument(*control, change);
    }

    /// Hollow rectangle with the frame centred on (200, 150), 200 x 100
    Shape* addRectangle(double height = 100) {
        ShapeStyle style;
        style.corners = ShapeCorners::Sharp;
        auto shape = Shape::makeClosed(ShapeKind::Rectangle, {{200, 150}, 200, height, 0}, Color(0xff0000ffU), style);
        Shape* raw = shape.get();
        edit([&](const DocumentWrite& write) { page->getSelectedLayer()->addElement(write, std::move(shape)); });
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
    /// Whether the page view leaves the label of this shape out, as an editor draws it
    bool labelHidden(const Shape* shape) const {
        const auto hidden = pageView->hiddenElements();
        return hidden && hidden->hidesTextOf(shape);
    }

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
        control->getToolController().selectTool(tool);
        Shape* shape = addRectangle();
        // The hollow centre: a single click there selects nothing, the double-click edits the label
        doubleClick(200, 150);
        ASSERT_NE(editor(), nullptr);
        EXPECT_EQ(editor()->getLabelShape(), shape);
        EXPECT_TRUE(labelHidden(shape));
        EXPECT_EQ(window->getXournal()->getSelection(), nullptr) << "the label edit leaves nothing selected";
        pageView->endText();
        EXPECT_FALSE(labelHidden(shape));

        // On the outline: the first click selects the shape, the double-click still edits its label
        doubleClick(200, 100);
        ASSERT_NE(editor(), nullptr);
        EXPECT_EQ(editor()->getLabelShape(), shape);
        EXPECT_EQ(window->getXournal()->getSelection(), nullptr);
        pageView->endText();
        EXPECT_FALSE(control->getUndoRedoHandler()->canUndo()) << "opening and closing adds no undo step";
        edit([&](const DocumentWrite& write) { page->getSelectedLayer()->clearNoFree(write); });  // frees the shape
    }
}

TEST_F(ShapeLabelEdit, NewLabelTextAndLinkStartWithTheSettingsFont) {
    ASSERT_EQ(control->getSettings()->getFont().getName(), "Excalifont") << "a fresh configuration";

    control->getToolController().selectTool(TOOL_SMART_SELECT);
    Shape* shape = addRectangle();
    doubleClick(200, 150);
    ASSERT_NE(editor(), nullptr);
    TextEditorTestPeer::commitString(editor(), "label");
    pageView->endText();
    ASSERT_NE(shape->getLabel(), nullptr);
    EXPECT_EQ(shape->getLabel()->getFontName(), "Excalifont");

    control->getToolController().selectTool(TOOL_TEXT);
    pageView->startText(400, 400);
    ASSERT_NE(editor(), nullptr);
    TextEditorTestPeer::commitString(editor(), "text");
    pageView->endText();
    const Element* last = page->getSelectedLayer()->getElementsView().back();
    ASSERT_EQ(last->getType(), ELEMENT_TEXT);
    EXPECT_EQ(static_cast<const Text*>(last)->getFontName(), "Excalifont");

    LinkDialog dialog(control.get(), [](LinkDialog*) {}, []() {});
    EXPECT_EQ(dialog.getFont().getName(), "Excalifont");
    EXPECT_DOUBLE_EQ(dialog.getFont().getSize(), 12);
}

/// The dialog builds its font from the settings: the size must not pick up the locale's decimal comma
TEST_F(ShapeLabelEdit, NewLinkKeepsTheFontWithADecimalComma) {
    const std::string before = std::setlocale(LC_NUMERIC, nullptr);
    if (!std::setlocale(LC_NUMERIC, "de_DE.UTF-8") && !std::setlocale(LC_NUMERIC, "fr_FR.UTF-8")) {
        GTEST_SKIP() << "No locale with a decimal comma on this machine";
    }
    control->getSettings()->setFont(XojFont("Excalifont", 12.5));
    LinkDialog dialog(control.get(), [](LinkDialog*) {}, []() {});
    const XojFont font = dialog.getFont();
    std::setlocale(LC_NUMERIC, before.c_str());

    EXPECT_EQ(font.getName(), "Excalifont");
    EXPECT_DOUBLE_EQ(font.getSize(), 12.5);
}

/// What the font button, the font dialog and the style bar's font list show comes from the widget's font map
TEST_F(ShapeLabelEdit, WidgetsOfferTheShippedFont) {
    PangoContext* context = gtk_widget_get_pango_context(window->getWindow());
    PangoFontFamily** families = nullptr;
    int count = 0;
    pango_context_list_families(context, &families, &count);
    const auto found = std::count_if(families, families + count, [](PangoFontFamily* family) {
        return std::string(pango_font_family_get_name(family)) == "Excalifont";
    });
    g_free(families);
    EXPECT_EQ(found, 1);
}

TEST_F(ShapeLabelEdit, CommitAddsOneUndoAndUndoRestoresFrame) {
    control->getToolController().selectTool(TOOL_SMART_SELECT);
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
    EXPECT_FALSE(undo->canUndo()) << "one undo step";
    undo->redo();
    ASSERT_NE(shape->getLabel(), nullptr);
    EXPECT_EQ(shape->getLabel()->getText(), LONG_TEXT);
    EXPECT_DOUBLE_EQ(shape->getFrame().height, grown);
}

TEST_F(ShapeLabelEdit, EmptyClearsLabel) {
    control->getToolController().selectTool(TOOL_SMART_SELECT);
    Shape* shape = addRectangle();
    edit([&] { shape->setLabel(label("Hello")); });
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
    control->getToolController().selectTool(TOOL_SMART_SELECT);
    Shape* shape = addRectangle();
    edit([&] { shape->setLabel(label("short")); });
    // Safety-net growth keeps label inside even if scale() bypasses the resize clamp
    edit([&] { shape->scale(200, 150, 1.0, 0.2, 0, false); });
    const auto frame = shape->getFrame();
    ASSERT_GT(frame.height, 40 * 0.2 + 1);

    doubleClick(200, 150);
    ASSERT_NE(editor(), nullptr);
    EXPECT_EQ(editor()->getLabelShape(), shape);
    pageView->endText();

    EXPECT_FALSE(control->getUndoRedoHandler()->canUndo());
    EXPECT_DOUBLE_EQ(shape->getFrame().height, frame.height);
    EXPECT_FALSE(labelHidden(shape));
}

TEST_F(ShapeLabelEdit, PenDoubleTapDrawsDots) {
    control->getToolController().selectTool(TOOL_PEN);
    Shape* shape = addRectangle();
    doubleClick(200, 150);
    EXPECT_EQ(editor(), nullptr);
    EXPECT_FALSE(labelHidden(shape));
    EXPECT_GE(count(ELEMENT_STROKE), 1U) << "the pen draws where it taps";
    EXPECT_EQ(shape->getLabel(), nullptr);
}

TEST_F(ShapeLabelEdit, TextBoxOnTopWins) {
    control->getToolController().selectTool(TOOL_SMART_SELECT);
    Shape* shape = addRectangle();
    auto text = std::make_unique<Text>();
    text->setText("On top");
    text->setFont(XojFont("Sans", 14));
    text->move(180, 140);
    edit([&](const DocumentWrite& write) { page->getSelectedLayer()->addElement(write, std::move(text)); });
    doubleClick(185, 147);
    ASSERT_NE(editor(), nullptr);
    EXPECT_EQ(editor()->getLabelShape(), nullptr) << "the text box is edited, not the label";
    EXPECT_FALSE(labelHidden(shape));
}

TEST_F(ShapeLabelEdit, ArrowLabel) {
    control->getToolController().selectTool(TOOL_SMART_SELECT);
    ShapeStyle style;
    auto owned = Shape::makeLinear(ShapeKind::Arrow, {{100, 300}, {400, 300}}, Color(0x000000ffU), style);
    Shape* arrow = owned.get();
    edit([&](const DocumentWrite& write) { page->getSelectedLayer()->addElement(write, std::move(owned)); });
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
    control->getToolController().selectTool(TOOL_SMART_SELECT);
    Shape* shape = addRectangle();
    doubleClick(200, 150);
    ASSERT_NE(editor(), nullptr);
    TextEditorTestPeer::commitString(editor(), "x");
    // The Text tool used to keep the editor open; going back to a select tool then turned the freed label copy into
    // a selection
    control->getToolController().selectTool(TOOL_TEXT);
    EXPECT_EQ(editor(), nullptr);
    ASSERT_NE(shape->getLabel(), nullptr);
    EXPECT_EQ(shape->getLabel()->getText(), "x");
    EXPECT_FALSE(labelHidden(shape));
    control->getToolController().selectTool(TOOL_SMART_SELECT);
    EXPECT_EQ(window->getXournal()->getSelection(), nullptr);
    EXPECT_EQ(count(ELEMENT_TEXT), 0U) << "the label never becomes a text box";
    EXPECT_EQ(shape->getLabel()->getText(), "x");
}

TEST_F(ShapeLabelEdit, ToolChangeToPenCommitsTheLabel) {
    control->getToolController().selectTool(TOOL_SELECT_RECT);
    Shape* shape = addRectangle();
    doubleClick(200, 150);
    ASSERT_NE(editor(), nullptr);
    TextEditorTestPeer::commitString(editor(), "pen");
    control->getToolController().selectTool(TOOL_PEN);
    EXPECT_EQ(editor(), nullptr);
    ASSERT_NE(shape->getLabel(), nullptr);
    EXPECT_EQ(shape->getLabel()->getText(), "pen");
    EXPECT_FALSE(labelHidden(shape));
}

TEST_F(ShapeLabelEdit, UndoWhileEditingCommitsThenUndoes) {
    control->getToolController().selectTool(TOOL_SMART_SELECT);
    Shape* shape = addRectangle();
    doubleClick(200, 150);
    ASSERT_NE(editor(), nullptr);
    TextEditorTestPeer::commitString(editor(), "typed");
    UndoRedoController::undo(control.get());
    EXPECT_EQ(editor(), nullptr);
    EXPECT_EQ(shape->getLabel(), nullptr);
    EXPECT_FALSE(labelHidden(shape));
    UndoRedoController::redo(control.get());
    ASSERT_NE(shape->getLabel(), nullptr);
    EXPECT_EQ(shape->getLabel()->getText(), "typed");
}

TEST_F(ShapeLabelEdit, DeletingTheLayerWhileEditing) {
    control->getToolController().selectTool(TOOL_SMART_SELECT);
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

    control->getToolController().selectTool(TOOL_SELECT_RECT);
    doubleClick(200, 150);
    EXPECT_EQ(editor(), nullptr) << "a single-layer tool only sees the active layer";

    control->getToolController().selectTool(TOOL_SELECT_MULTILAYER_RECT);
    doubleClick(200, 150);
    ASSERT_NE(editor(), nullptr);
    EXPECT_EQ(editor()->getLabelShape(), shape);
    EXPECT_EQ(page->getSelectedLayerId(), 1U) << "the shape's layer becomes the active one";
}

TEST_F(ShapeLabelEdit, DoubleClickInsideAnOpenLabelSelectsAWord) {
    for (const auto tool: {TOOL_SELECT_RECT, TOOL_SELECT_REGION, TOOL_SELECT_OBJECT, TOOL_SMART_SELECT}) {
        SCOPED_TRACE(int(tool));
        control->getToolController().selectTool(tool);
        Shape* shape = addRectangle();
        edit([&] { shape->setLabel(label("Hello world")); });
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
        edit([&](const DocumentWrite& write) { page->getSelectedLayer()->clearNoFree(write); });  // frees the shape
    }
}

TEST_F(ShapeLabelEdit, PaletteColoursTheLabelWithEverySelectTool) {
    for (const auto tool: {TOOL_SELECT_RECT, TOOL_SELECT_REGION, TOOL_SELECT_MULTILAYER_RECT,
                           TOOL_SELECT_MULTILAYER_REGION, TOOL_SELECT_OBJECT, TOOL_SMART_SELECT}) {
        SCOPED_TRACE(int(tool));
        control->getToolController().selectTool(tool);
        Shape* shape = addRectangle();
        doubleClick(200, 150);
        ASSERT_NE(editor(), nullptr);
        ASSERT_EQ(editor()->getLabelShape(), shape);
        TextEditorTestPeer::commitString(editor(), "tint");
        EXPECT_TRUE(control->getActionDatabase()->isActionEnabled(Action::TOOL_COLOR)) << "the palette is usable";
        control->getToolHandler()->setColor(Color(0xff00aa00U), true);  // a palette click
        ASSERT_NE(editor(), nullptr) << "the colour does not end the editor";
        pageView->endText();
        ASSERT_NE(shape->getLabel(), nullptr);
        EXPECT_EQ(shape->getLabel()->getColor(), Color(0xff00aa00U));
        edit([&](const DocumentWrite& write) { page->getSelectedLayer()->clearNoFree(write); });  // frees the shape
    }
}

TEST_F(ShapeLabelEdit, StyleRowCannotReachALabelThatIsBeingEdited) {
    // The Text group of the style row is hidden while a label is edited, and its edits are dropped (see
    // SelectionStyleProvider::labelEditorOpen / makeSelectionState). In the app the situation cannot even arise:
    // opening the label editor clears the selection, and selecting something ends the editor first. This pins both
    // down.
    control->getToolController().selectTool(TOOL_SMART_SELECT);
    Shape* edited = addRectangle();
    auto other = Shape::makeClosed(ShapeKind::Rectangle, {{500, 400}, 100, 60, 0}, Color(0xff00ff00U), {});
    other->setLabel(label("other"));
    Shape* otherRaw = other.get();
    edit([&](const DocumentWrite& write) { page->getSelectedLayer()->addElement(write, std::move(other)); });

    auto* controller = control->getStyleBarController();
    ASSERT_NE(controller, nullptr);

    // No editor: the font/text groups apply to a selected labelled shape
    {
        auto selected = SelectionFactory::createFromElementOnActiveLayer(control.get(), page, pageView, otherRaw);
        window->getXournal()->setSelection(selected.release());
        EXPECT_EQ(controller->state().kind, xoj::stylebar::ContextKind::Selection);
        EXPECT_TRUE(controller->state().hasLabel);
        control->clearSelection();
    }

    // Editor open: the bar targets the TextEditor itself, not the selection
    doubleClick(200, 150);
    ASSERT_NE(editor(), nullptr);
    ASSERT_EQ(editor()->getLabelShape(), edited);
    EXPECT_EQ(controller->state().kind, xoj::stylebar::ContextKind::TextEditor);
    EXPECT_TRUE(controller->state().labelEditorOpen);
    EXPECT_TRUE(labelHidden(edited));
    ASSERT_NE(editor(), nullptr);

    // Selecting a shape while editing commits the editor first
    TextEditorTestPeer::commitString(editor(), "typed");
    auto selected = SelectionFactory::createFromElementOnActiveLayer(control.get(), page, pageView, otherRaw);
    window->getXournal()->setSelection(selected.release());
    EXPECT_EQ(editor(), nullptr);
    ASSERT_NE(edited->getLabel(), nullptr);
    EXPECT_EQ(edited->getLabel()->getText(), "typed");
    EXPECT_FALSE(labelHidden(edited));
    control->clearSelection();
}

namespace {

/// The frame TextEditionView strokes around the text, padding and half the border included, in page coordinates
Range editorFrame(const TextEditor* te) {
    const xoj::util::Rectangle<double> box{{0, 0}, te->getBoxes().theoreticalSize};
    Range frame(te->getTextElement()->getTransformation() * box);
    frame.addPadding(xoj::view::TextEditionView::PADDING_IN_PIXELS +
                     0.5 * xoj::view::TextEditionView::BORDER_WIDTH_IN_PIXELS);
    return frame;
}

bool covers(const Range& outer, const Range& inner) {
    constexpr double EPS = 1e-6;
    return outer.minX <= inner.minX + EPS && outer.minY <= inner.minY + EPS && outer.maxX >= inner.maxX - EPS &&
           outer.maxY >= inner.maxY - EPS;
}

}  // namespace

TEST_F(ShapeLabelEdit, GrowingCentredLabelRepaintsTheWholeEditorFrame) {
    control->getToolController().selectTool(TOOL_SMART_SELECT);
    addRectangle();
    doubleClick(200, 150);
    ASSERT_NE(editor(), nullptr);
    ASSERT_EQ(static_cast<TextAlignment::Value>(editor()->getTextElement()->getAlign()), TextAlignment::CENTER);

    RecordingRepaintable repaintable;
    // Deleted by the repaintable when the editor ends. End it before the repaintable goes, even if an assertion fails
    new xoj::view::TextEditionView(editor(), &repaintable);
    struct EndEditor {
        XojPageView* v;
        ~EndEditor() { v->endText(); }
    } endEditor{pageView};

    TextEditorTestPeer::commitString(editor(), "ab");
    const Range oneLine = editorFrame(editor());

    // The ink of a short centred line starts well inside the wrap box: this is what the bug depended on
    const auto& boxes = editor()->getBoxes();
    ASSERT_GT(boxes.effectiveBounds.x, 20.0);

    repaintable.dirty = Range();
    TextEditorTestPeer::commitString(editor(), "\n");
    TextEditorTestPeer::commitString(editor(), "cd");
    TextEditorTestPeer::commitString(editor(), "\n");
    TextEditorTestPeer::commitString(editor(), "ef");
    const Range threeLines = editorFrame(editor());
    ASSERT_GT(threeLines.maxY - threeLines.minY, oneLine.maxY - oneLine.minY + 10) << "the frame did grow";

    EXPECT_TRUE(covers(repaintable.dirty, oneLine)) << "the old frame is cleared, left part included";
    EXPECT_TRUE(covers(repaintable.dirty, threeLines)) << "the new frame is drawn, left part included";
}

TEST_F(ShapeLabelEdit, ResizeDragClampedByLabelAndRepainted) {
    control->getToolController().selectTool(TOOL_SMART_SELECT);
    Shape* shape = addRectangle();
    edit([&] { shape->setLabel(label("Hello")); });

    auto selected = SelectionFactory::createFromElementOnActiveLayer(control.get(), page, pageView, shape);
    window->getXournal()->setSelection(selected.release());
    auto* selection = window->getXournal()->getSelection();
    ASSERT_NE(selection, nullptr);

    // Drag the bottom handle far up: the resize clamp stops it where the label still fits
    const auto rect = selection->getRect();
    const double cx = rect.x + rect.width / 2;
    selection->mouseDown(CURSOR_SELECTION_BOTTOM, cx, rect.y + rect.height);
    selection->mouseMove(cx, rect.y + 4, false, false);
    selection->mouseUp();
    const auto dragged = selection->getRect();
    EXPECT_GT(dragged.height, 12.0) << "the resize clamp stops the bottom handle before crushing the label";

    // Nothing is rendered while the scheduler is stopped: the rectangles stay in the page view's list
    control->getScheduler()->stop();
    PageViewTestPeer::resetPending(pageView);

    control->clearSelection();  // finalises the selection: the shape is scaled and put back on the layer

    const auto bounds = shape->getBoundingBox();
    EXPECT_TRUE(shape->labelFits(shape->getFrame()));

    Range repainted;
    for (const auto& r: PageViewTestPeer::pending(pageView)) {
        repainted = repainted.unite(Range(r));
    }
    ASSERT_FALSE(repainted.empty()) << "the page was told to repaint";
    EXPECT_TRUE(covers(repainted, Range(bounds))) << "the whole shape, top and bottom edges included";
}

TEST_F(ShapeLabelEdit, DoubleClickOnScaledUnfinalisedSelection) {
    control->getToolController().selectTool(TOOL_SMART_SELECT);
    Shape* shape = addRectangle();  // centre (200, 150), 120 x 40 => x in [140, 260], y in [130, 170]
    edit([&] { shape->setLabel(label("Hi")); });

    auto selected = SelectionFactory::createFromElementOnActiveLayer(control.get(), page, pageView, shape);
    window->getXournal()->setSelection(selected.release());
    auto* selection = window->getXournal()->getSelection();
    ASSERT_NE(selection, nullptr);

    // Scale x2 without finalising: centred at (200, 150), new extent x in ~[80, 320], y in ~[110, 190]
    ASSERT_TRUE(selection->scaleSelection(2.0));
    ASSERT_NE(window->getXournal()->getSelection(), nullptr);

    // Double-click inside the scaled shape (x=295, y=150), well outside its original x <= 260 box
    doubleClick(295, 150);
    ASSERT_NE(editor(), nullptr);
    EXPECT_EQ(editor()->getLabelShape(), shape);
    pageView->endText();
}

TEST_F(ShapeLabelEdit, DoubleClickOnRotatedUnfinalisedSelection) {
    control->getToolController().selectTool(TOOL_SMART_SELECT);
    // Wide, thin rectangle centred at (200, 150): unrotated x in [100, 300], y in [130, 170]
    Shape* shape = addRectangle(40);
    edit([&] { shape->setLabel(label("Hi")); });

    auto selected = SelectionFactory::createFromElementOnActiveLayer(control.get(), page, pageView, shape);
    window->getXournal()->setSelection(selected.release());
    auto* selection = window->getXournal()->getSelection();
    ASSERT_NE(selection, nullptr);

    // Rotate 90° clockwise WITHOUT any intervening paint() call
    const auto rect = selection->getRect();
    const double cx = rect.x + rect.width / 2.0;
    const double cy = rect.y + rect.height / 2.0;
    selection->mouseDown(CURSOR_SELECTION_ROTATE, cx, rect.y - 20.0);
    selection->mouseMove(cx + 80.0, cy, false, false);
    selection->mouseUp();

    ASSERT_NEAR(selection->getRotation(), 3.14159265358979323846 / 2.0, 0.05);
    EXPECT_NEAR(shape->getFrame().angle, 3.14159265358979323846 / 2.0, 0.05) << "the release has turned the shape";

    // Double-click at (200, 220): inside the rotated rectangle (y in [50, 250]), outside the unrotated y in [130, 170]
    doubleClick(200, 220);
    ASSERT_NE(editor(), nullptr);
    EXPECT_EQ(editor()->getLabelShape(), shape);
    pageView->endText();
}

TEST_F(ShapeLabelEdit, ResizeClampSidesCornerRotatedEnlargeAndUndo) {
    constexpr const char* THREE_LINE = "line one\nline two\nline three";
    control->getToolController().selectTool(TOOL_SMART_SELECT);

    // 1. Bottom drag clamp, immediate enlarge (no dead zone), and single undo restoring exact frame
    {
        Shape* shape = addRectangle(80);
        edit([&] { shape->setLabel(label(THREE_LINE)); });
        const auto originalFrame = shape->getFrame();

        auto selected = SelectionFactory::createFromElementOnActiveLayer(control.get(), page, pageView, shape);
        window->getXournal()->setSelection(selected.release());
        auto* selection = window->getXournal()->getSelection();
        ASSERT_NE(selection, nullptr);

        const auto rect = selection->getRect();
        const double cx = rect.x + rect.width / 2.0;
        selection->mouseDown(CURSOR_SELECTION_BOTTOM, cx, rect.y + rect.height);
        selection->mouseMove(cx, rect.y + 4.0, false, false);
        const double clampedH = selection->getRect().height;
        EXPECT_GT(clampedH, 20.0);
        EXPECT_LT(clampedH, rect.height - 5.0);

        // Moving back down immediately increases height (no dead zone)
        selection->mouseMove(cx, rect.y + clampedH + 30.0, false, false);
        EXPECT_GT(selection->getRect().height, clampedH + 20.0);

        // Drag back up to clamp and release
        selection->mouseMove(cx, rect.y + 4.0, false, false);
        selection->mouseUp();
        control->clearSelection();

        EXPECT_TRUE(shape->labelFits(shape->getFrame()));
        EXPECT_LT(shape->getFrame().height, originalFrame.height - 5.0);

        auto* undo = control->getUndoRedoHandler();
        ASSERT_TRUE(undo->canUndo());
        undo->undo();
        EXPECT_NEAR(shape->getFrame().centre.x, originalFrame.centre.x, 1e-6);
        EXPECT_NEAR(shape->getFrame().centre.y, originalFrame.centre.y, 1e-6);
        EXPECT_NEAR(shape->getFrame().width, originalFrame.width, 1e-6);
        EXPECT_NEAR(shape->getFrame().height, originalFrame.height, 1e-6);
        EXPECT_NEAR(shape->getFrame().angle, originalFrame.angle, 1e-6);
        EXPECT_FALSE(undo->canUndo());

        edit([&](const DocumentWrite& write) { page->getSelectedLayer()->clearNoFree(write); });
    }

    // 2. Width (right) drag clamp when shrinking forces wrapping taller than the box
    {
        Shape* shape = addRectangle(48);
        edit([&] { shape->setLabel(label(LONG_TEXT)); });
        ASSERT_TRUE(shape->labelFits(shape->getFrame()));

        auto selected = SelectionFactory::createFromElementOnActiveLayer(control.get(), page, pageView, shape);
        window->getXournal()->setSelection(selected.release());
        auto* selection = window->getXournal()->getSelection();
        const auto rect = selection->getRect();
        selection->mouseDown(CURSOR_SELECTION_RIGHT, rect.x + rect.width, rect.y + rect.height / 2.0);
        selection->mouseMove(rect.x + 10.0, rect.y + rect.height / 2.0, false, false);
        EXPECT_GT(selection->getRect().width, 30.0);
        selection->mouseUp();
        control->clearSelection();
        EXPECT_TRUE(shape->labelFits(shape->getFrame()));

        edit([&](const DocumentWrite& write) { page->getSelectedLayer()->clearNoFree(write); });
    }

    // 3. Corner (bottom-right) drag clamp
    {
        Shape* shape = addRectangle(80);
        edit([&] { shape->setLabel(label(THREE_LINE)); });

        auto selected = SelectionFactory::createFromElementOnActiveLayer(control.get(), page, pageView, shape);
        window->getXournal()->setSelection(selected.release());
        auto* selection = window->getXournal()->getSelection();
        const auto rect = selection->getRect();
        selection->mouseDown(CURSOR_SELECTION_BOTTOM_RIGHT, rect.x + rect.width, rect.y + rect.height);
        selection->mouseMove(rect.x + 10.0, rect.y + 10.0, false, false);
        EXPECT_GT(selection->getRect().height, 20.0);
        selection->mouseUp();
        control->clearSelection();
        EXPECT_TRUE(shape->labelFits(shape->getFrame()));

        edit([&](const DocumentWrite& write) { page->getSelectedLayer()->clearNoFree(write); });
    }

    // 4. Rotated 30° bottom drag clamp
    {
        const double angle = 3.14159265358979323846 / 6.0;
        ShapeStyle style;
        style.corners = ShapeCorners::Sharp;
        auto owned = Shape::makeClosed(ShapeKind::Rectangle, {{200, 150}, 160, 80, angle}, Color(0xff0000ffU), style);
        owned->setLabel(label(THREE_LINE));
        Shape* shape = owned.get();
        edit([&](const DocumentWrite& write) { page->getSelectedLayer()->addElement(write, std::move(owned)); });

        auto selected = SelectionFactory::createFromElementOnActiveLayer(control.get(), page, pageView, shape);
        window->getXournal()->setSelection(selected.release());
        auto* selection = window->getXournal()->getSelection();
        const auto rect = selection->getRect();
        const double cx = rect.x + rect.width / 2.0;
        selection->mouseDown(CURSOR_SELECTION_BOTTOM, cx, rect.y + rect.height);
        selection->mouseMove(cx, rect.y + 4.0, false, false);
        EXPECT_GT(selection->getRect().height, 20.0);
        selection->mouseUp();
        control->clearSelection();
        EXPECT_TRUE(shape->labelFits(shape->getFrame()));
    }
}

TEST_F(ShapeLabelEdit, ScaleSelectionClampedByLabel) {
    control->getToolController().selectTool(TOOL_SMART_SELECT);
    Shape* shape = addRectangle(80);
    edit([&] { shape->setLabel(label("line one\nline two\nline three")); });
    const double initialH = shape->getFrame().height;

    auto selected = SelectionFactory::createFromElementOnActiveLayer(control.get(), page, pageView, shape);
    window->getXournal()->setSelection(selected.release());
    auto* selection = window->getXournal()->getSelection();
    ASSERT_NE(selection, nullptr);

    ASSERT_TRUE(selection->scaleSelection(0.05));
    const double clampedH = selection->getRect().height;
    EXPECT_GT(clampedH, 20.0);
    EXPECT_LT(clampedH, initialH);

    // Finalize and confirm the label still fits with exact geometry
    control->clearSelection();
    EXPECT_TRUE(shape->labelFits(shape->getFrame()));
}

TEST_F(ShapeLabelEdit, ResizedShapeStillSelectedRendersUnstretchedStroke) {
    control->getToolController().selectTool(TOOL_SMART_SELECT);
    ShapeStyle style;
    style.corners = ShapeCorners::Round;
    style.width = 4.0;
    auto owned = Shape::makeClosed(ShapeKind::Rectangle, {{220, 200}, 260, 80, 0.0}, Colors::red, style);
    owned->setLabel(label("this is something"));
    Shape* shape = owned.get();
    edit([&](const DocumentWrite& write) { page->getSelectedLayer()->addElement(write, std::move(owned)); });

    auto selected = SelectionFactory::createFromElementOnActiveLayer(control.get(), page, pageView, shape);
    window->getXournal()->setSelection(selected.release());
    auto* selection = window->getXournal()->getSelection();
    ASSERT_NE(selection, nullptr);

    // Shrink horizontally and stretch vertically without finalizing the selection.
    auto rect = selection->getRect();
    selection->mouseDown(CURSOR_SELECTION_RIGHT, rect.x + rect.width, rect.y + rect.height / 2.0);
    selection->mouseMove(rect.x + 150.0, rect.y + rect.height / 2.0, false, false);
    selection->mouseUp();

    rect = selection->getRect();
    selection->mouseDown(CURSOR_SELECTION_BOTTOM, rect.x + rect.width / 2.0, rect.y + rect.height);
    selection->mouseMove(rect.x + rect.width / 2.0, rect.y + 220.0, false, false);
    selection->mouseUp();

    rect = selection->getRect();
    ASSERT_LT(rect.width, 200.0);
    ASSERT_GT(rect.height, 180.0);

    auto measureStrokeEdges = [&](int& topThick, int& leftThick) {
        constexpr int W = 600;
        constexpr int H = 600;
        cairo_surface_t* surf = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, W, H);
        cairo_t* cr = cairo_create(surf);
        selection->paint(cr, 1.0);
        cairo_destroy(cr);
        cairo_surface_flush(surf);

        const auto* data = cairo_image_surface_get_data(surf);
        const int stride = cairo_image_surface_get_stride(surf);
        auto isRed = [&](int px, int py) {
            if (px < 0 || py < 0 || px >= W || py >= H) {
                return false;
            }
            const auto pixel = *reinterpret_cast<const uint32_t*>(data + py * stride + px * 4);
            const int r = static_cast<int>((pixel >> 16) & 0xffU);
            const int g = static_cast<int>((pixel >> 8) & 0xffU);
            const int b = static_cast<int>(pixel & 0xffU);
            return r > g + 80 && r > b + 80;
        };

        topThick = 0;
        // Sample at 1/4 along each edge to stay clear of the midpoint resize handle pills.
        const int cx = static_cast<int>(rect.x + rect.width * 0.25);
        const int yStart = std::max(0, static_cast<int>(rect.y) - 5);
        const int yEnd = std::min(H, static_cast<int>(rect.y) + 35);
        for (int py = yStart; py < yEnd; ++py) {
            if (isRed(cx, py)) {
                ++topThick;
            }
        }

        leftThick = 0;
        const int cy = static_cast<int>(rect.y + rect.height * 0.25);
        const int xStart = std::max(0, static_cast<int>(rect.x) - 5);
        const int xEnd = std::min(W, static_cast<int>(rect.x) + 35);
        for (int px = xStart; px < xEnd; ++px) {
            if (isRed(px, cy)) {
                ++leftThick;
            }
        }
        cairo_surface_destroy(surf);
    };

    // Paint twice: first bakes transformed clones into crBuffer, second reuses cached crBuffer.
    for (int pass = 0; pass < 2; ++pass) {
        int topThick = 0;
        int leftThick = 0;
        measureStrokeEdges(topThick, leftThick);
        ASSERT_GE(topThick, 2) << "pass " << pass;
        ASSERT_GE(leftThick, 2) << "pass " << pass;
        const double ratio =
                static_cast<double>(std::max(topThick, leftThick)) / static_cast<double>(std::min(topThick, leftThick));
        EXPECT_LT(ratio, 1.6) << "pass " << pass << " top=" << topThick << " left=" << leftThick;
    }
}
