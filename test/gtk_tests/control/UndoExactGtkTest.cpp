/*
 * Xournal++
 *
 * Undo and redo give back exactly what was there: the same layers, the same elements and the same stacking order
 *
 * @license GNU GPLv2 or later
 */

#include <algorithm>
#include <functional>
#include <initializer_list>
#include <memory>
#include <shared_mutex>
#include <sstream>
#include <string>
#include <vector>

#include <adwaita.h>
#include <config-test.h>
#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "../LatexControllerTestPeer.h"
#include "../TextEditorTestPeer.h"
#include "control/ClipboardController.h"
#include "control/Control.h"
#include "control/ScrollHandler.h"
#include "control/ToolHandler.h"
#include "control/UndoRedoController.h"
#include "control/files/DocumentOpener.h"
#include "control/layer/LayerController.h"
#include "control/pages/PageController.h"
#include "control/settings/Settings.h"
#include "control/tools/EditSelection.h"
#include "control/tools/EraseHandler.h"
#include "control/tools/LinkHandler.h"
#include "control/tools/VerticalToolHandler.h"
#include "control/toolstyle/ToolController.h"  // for ToolController
#include "control/xojfile/SaveHandler.h"
#include "control/zoom/ZoomControl.h"
#include "gui/GladeSearchpath.h"
#include "gui/MainWindow.h"
#include "gui/PageView.h"
#include "gui/XournalView.h"
#include "gui/inputdevices/InputEvents.h"
#include "gui/inputdevices/PositionInputData.h"
#include "model/Document.h"
#include "model/Layer.h"
#include "model/Link.h"
#include "model/LinkTarget.h"
#include "model/PageListener.h"
#include "model/Shape.h"
#include "model/Stroke.h"
#include "model/TexImage.h"
#include "model/Text.h"
#include "model/XojPage.h"
#include "undo/ElementSteps.h"
#include "undo/UndoRedoHandler.h"
#include "util/OutputStream.h"
#include "util/serializing/BinObjectEncoding.h"
#include "util/serializing/ObjectInputStream.h"
#include "util/serializing/ObjectOutputStream.h"
#include "view/overlays/OverlayView.h"

#include "DocumentEdit.h"
#include "WaitFor.h"
#include "config.h"
#include "filesystem.h"

namespace {
using xoj::test::runMainLoop;
using xoj::test::waitFor;

/// The pointer at a height of the page, at 100 %
PositionInputData pointerAt(double y) {
    PositionInputData pos{};
    pos.y = y;
    return pos;
}

/// The layers of a page, bottom to top, with their elements in stacking order, and the paper colour
std::string snapshot(const PageRef& page) {
    std::ostringstream out;
    out << "paper " << std::hex << uint32_t(page->getBackgroundColor()) << std::dec << "\n";
    for (const Layer* layer: page->getLayersView()) {
        out << "layer " << static_cast<const void*>(layer) << "\n";
        for (const Element* e: layer->getElementsView()) {
            const auto box = e->getBoundingBox();
            out << "  " << static_cast<const void*>(e) << " type " << e->getType() << " at " << std::llround(box.x)
                << "," << std::llround(box.y);
            if (const auto* text = dynamic_cast<const Text*>(e)) {
                out << " \"" << text->getText() << "\"";
            }
            out << "\n";
        }
    }
    return out.str();
}

GtkWidget* findWidget(GtkWidget* root, const std::function<bool(GtkWidget*)>& matches) {
    if (matches(root)) {
        return root;
    }
    for (GtkWidget* child = gtk_widget_get_first_child(root); child; child = gtk_widget_get_next_sibling(child)) {
        if (GtkWidget* found = findWidget(child, matches)) {
            return found;
        }
    }
    return nullptr;
}

/// A widget in any window but `except`
GtkWidget* findInDialogs(GtkWindow* except, const std::function<bool(GtkWidget*)>& matches) {
    GtkWidget* found = nullptr;
    GList* list = gtk_window_list_toplevels();
    for (GList* l = list; l && !found; l = l->next) {
        if (l->data != except && gtk_widget_get_visible(GTK_WIDGET(l->data))) {
            found = findWidget(GTK_WIDGET(l->data), matches);
        }
    }
    g_list_free(list);
    return found;
}

/// The document as it would be saved, without what a save adds by itself
std::string savedXml(Control& control) {
    struct StringOutput: OutputStream {
        std::string data;
        void write(const char* d, size_t n) override { data.append(d, n); }
        void close() override {}
    } out;
    {
        std::shared_lock lock(*control.getDocument());
        SaveHandler handler;
        handler.prepareSave(control.getDocument(), fs::path(g_get_tmp_dir()) / "xoj-undo-exact.xopp");
        handler.saveTo(&out);
    }
    for (const std::string tag: {"preview", "title"}) {
        const std::string open = "<" + tag + ">", close = "</" + tag + ">";
        if (const size_t i = out.data.find(open); i != std::string::npos) {
            out.data.erase(i, out.data.find(close, i) - i + close.size());
        }
    }
    return out.data;
}

/// What a page tells its views
struct EventLog: PageListener {
    explicit EventLog(const PageRef& page) { registerToHandler(page); }
    void rangeChanged(Range&) override { ++ranges; }
    void elementChanged(const Element* e) override { elements.push_back(e); }
    void elementsChanged(const std::vector<const Element*>& changed, const Range& range) override {
        for (const Element* e: changed) {
            elements.push_back(e);
            EXPECT_TRUE(range.contains(e->getBoundingBox().x, e->getBoundingBox().y))
                    << "the part which is drawn again";
        }
    }
    void pageChanged() override { ++pages; }

    /// The elements told about, each once or more often, in no particular order
    std::vector<const Element*> told() {
        std::sort(elements.begin(), elements.end());
        return elements;
    }
    void clear() {
        elements.clear();
        ranges = pages = 0;
    }

    std::vector<const Element*> elements;
    int ranges = 0;
    int pages = 0;
};

bool isNamed(GtkWidget* w, const char* id) {
    return GTK_IS_BUILDABLE(w) && g_strcmp0(gtk_buildable_get_buildable_id(GTK_BUILDABLE(w)), id) == 0;
}

class UndoExactGtkTest: public ::testing::Test {
protected:
    void SetUp() override {
        if (!gtk_init_check() || gdk_display_get_default() == nullptr) {
            GTEST_SKIP() << "Requires a GTK display";
        }
        adw_init();
        paths.addSearchDirectory(fs::path(PROJECT_BINARY_DIR) / "ui");
        paths.addSearchDirectory(fs::path(PROJECT_SOURCE_DIR) / "ui");

        static int appCounter = 0;
        const std::string appId = "com.github.xournalpp.UndoExactGtkTest.t" + std::to_string(++appCounter);
        app = gtk_application_new(appId.c_str(), G_APPLICATION_NON_UNIQUE);
        ASSERT_TRUE(g_application_register(G_APPLICATION(app), nullptr, nullptr));

        control = std::make_unique<Control>(G_APPLICATION(app), &paths);
        control->getSettings()->setAutosaveEnabled(false);
        control->getSettings()->setSnapGrid(false);
        control->getSettings()->setSnapRotation(false);
        window = std::make_unique<MainWindow>(&paths, control.get(), app);
        control->initWindow(window.get(), true);
        window->populate(&paths);
        control->getDocumentOpener().openFileWithoutSavingTheCurrentDocument({}, false, -1, [](bool) {});
        window->show(nullptr);
        runMainLoop();
        control->getZoomControl()->setZoomFitMode(false);
        control->getZoomControl()->setZoom(0.5);
        runMainLoop();
        page = control->getCurrentPage();
        ASSERT_TRUE(page);
    }

    void TearDown() override {
        if (control) {
            control->clearSelectionEndText();
            runMainLoop(30);
        }
        window.reset();
        runMainLoop(30);
        control.reset();
        if (app) {
            g_object_unref(app);
        }
    }

    XojPageView* viewOf(size_t pageNo = 0) const { return window->getXournal()->getViewFor(pageNo); }
    Layer* layer() const { return page->getSelectedLayer(); }
    LayerController& layers() const { return *control->getLayerController(); }

    /// Changes a shown document with it locked
    template <class Change>
    void edit(Change&& change) {
        xoj::test::editDocument(*control, change);
    }

    /// A horizontal stroke at height y
    static std::unique_ptr<Stroke> makeStroke(double y) {
        auto stroke = std::make_unique<Stroke>();
        stroke->addPoint(Point(100, y));
        stroke->addPoint(Point(200, y));
        stroke->setWidth(2);
        return stroke;
    }

    Stroke* addStroke(double y, Layer* target = nullptr) {
        auto stroke = makeStroke(y);
        Stroke* raw = stroke.get();
        edit([&](const DocumentWrite& write) { (target ? target : layer())->addElement(write, std::move(stroke)); });
        return raw;
    }

    template <class T>
    T* add(std::unique_ptr<T> element, double x, double y) {
        element->move(x, y);
        T* raw = element.get();
        edit([&](const DocumentWrite& write) { layer()->addElement(write, std::move(element)); });
        return raw;
    }

    EditSelection* select(std::initializer_list<const Element*> elements, size_t pageNo = 0) {
        InsertionOrderRef refs;
        for (const Element* e: elements) {
            refs.emplace_back(e, layer()->indexOf(e));
        }
        auto selection =
                SelectionFactory::createFromElementsOnActiveLayer(control.get(), page, viewOf(pageNo), std::move(refs));
        EditSelection* raw = selection.get();
        window->getXournal()->setSelection(selection.release());
        return raw;
    }

    void deselect() { control->clearSelectionEndText(); }

    void undo() {
        UndoRedoController::undo(control.get());
        deselect();
        runMainLoop(10);
    }
    void redo() {
        UndoRedoController::redo(control.get());
        deselect();
        runMainLoop(10);
    }

    /**
     * Runs `operation`, then undoes and redoes its `steps` undo actions, twice over, and compares the layers and
     * element order of the pages each time
     */
    void expectExactUndoRedo(const std::function<void()>& operation, std::vector<PageRef> pages = {}, int steps = 1) {
        if (pages.empty()) {
            pages = {page};
        }
        auto take = [&] {
            std::string all;
            for (const auto& p: pages) {
                all += snapshot(p) + "--\n";
            }
            return all + savedXml(*control);
        };
        const std::string before = take();
        operation();
        deselect();
        const std::string after = take();
        EXPECT_NE(before, after) << "the operation changed nothing";
        for (int round = 0; round < 2; ++round) {
            SCOPED_TRACE("round " + std::to_string(round));
            for (int i = 0; i < steps; ++i) {
                undo();
            }
            EXPECT_EQ(take(), before) << "after undo";
            for (int i = 0; i < steps; ++i) {
                redo();
            }
            EXPECT_EQ(take(), after) << "after redo";
        }
    }

    /// What Edit > Copy puts into the clipboard, pasted again
    void copyAndPaste() {
        ObjectOutputStream out(new BinObjectEncoding());
        out.writeString(PROJECT_STRING);
        window->getXournal()->getSelection()->serialize(out);
        GString* data = out.stealData();
        deselect();
        ObjectInputStream in;
        ASSERT_TRUE(in.read(data->str, data->len));
        control->getClipboardController().clipboardPasteXournal(in);
        g_string_free(data, true);
    }

    /// A vertical stroke at x, from y=50 to y=250
    Stroke* addUpright(double x) {
        auto stroke = std::make_unique<Stroke>();
        stroke->addPoint(Point(x, 50));
        stroke->addPoint(Point(x, 250));
        stroke->setWidth(2);
        Stroke* raw = stroke.get();
        edit([&](const DocumentWrite& write) { layer()->addElement(write, std::move(stroke)); });
        return raw;
    }

    /// A rectangle 20 wide around x, from y=100 to y=200
    Shape* addRectangle(double x) {
        auto shape = Shape::makeClosed(ShapeKind::Rectangle, {{x, 150}, 20, 100, 0}, Color(0xff000000U), {});
        Shape* raw = shape.get();
        edit([&](const DocumentWrite& write) { layer()->addElement(write, std::move(shape)); });
        return raw;
    }

    /**
     * One eraser gesture which touches the given places one after the other, at y=150. It ends as a release ends it,
     * or, if `cancel`, as a cancelled gesture
     */
    void wipe(EraserType type, std::initializer_list<double> places, bool cancel = false) {
        ToolHandler* tools = control->getToolHandler();
        tools->selectTool(TOOL_ERASER);
        tools->setEraserType(type);
        EraseHandler eraser(control->getUndoRedoHandler(), control->getDocument(), page, tools, viewOf());
        for (double x: places) {
            eraser.erase(x, 150);
        }
        if (cancel) {
            eraser.revert();
            return;
        }
        std::unique_ptr<UndoAction> action = eraser.finalize();
        ASSERT_TRUE(action);
        control->getUndoRedoHandler()->addUndoAction(std::move(action));
    }

    GladeSearchpath paths;
    GtkApplication* app = nullptr;
    std::unique_ptr<Control> control;
    std::unique_ptr<MainWindow> window;
    PageRef page;
};

// MODEL-2
TEST_F(UndoExactGtkTest, aSelectionIsDroppedWhenUndoRemovesItsLayer) {
    addStroke(100);
    addStroke(120);
    layers().copyCurrentLayer();
    Layer* copy = layer();
    Layer* original = page->getLayers().front();
    ASSERT_NE(copy, original);
    select({copy->getElements()[0].get()});

    undo();

    EXPECT_EQ(window->getXournal()->getSelection(), nullptr);
    EXPECT_EQ(page->getLayerCount(), 1U);
    EXPECT_EQ(original->getElements().size(), 2U) << "the copy landed in the layer below";
    redo();
    EXPECT_EQ(original->getElements().size(), 2U);
    ASSERT_EQ(page->getLayerCount(), 2U);
    EXPECT_EQ(copy->getElements().size(), 2U);
}

TEST_F(UndoExactGtkTest, aSelectionIsDroppedWhenUndoSelectsAnotherLayer) {
    layers().addNewLayer(false);
    addStroke(100);
    layers().addNewLayer(false);
    Layer* top = layer();
    addStroke(150, top);
    layers().deleteCurrentLayer();
    Layer* middle = layer();
    select({middle->getElements()[0].get()});

    undo();  // brings the top layer back, and selects it
    deselect();

    EXPECT_EQ(middle->getElements().size(), 1U) << "the selection moved to the layer which came back";
    EXPECT_EQ(top->getElements().size(), 1U);
}

// MODEL-3
TEST_F(UndoExactGtkTest, redoOfPastePutsTheElementsOnTop) {
    Stroke* a = addStroke(100);
    Stroke* b = addStroke(120);
    addStroke(140);
    expectExactUndoRedo([&] {
        select({a, b});
        copyAndPaste();
    });
}

TEST_F(UndoExactGtkTest, moveSelectionToLayer) {
    Layer* bottom = layer();
    Stroke* a = addStroke(100);
    addStroke(120);
    Stroke* c = addStroke(140);
    addStroke(160);
    layers().addNewLayer(false);
    addStroke(200);
    addStroke(220);
    layers().switchToLay(layers().getCurrentPage(), 1);
    ASSERT_EQ(layer(), bottom);
    expectExactUndoRedo([&] {
        select({a, c});
        control->moveSelectionToLayer(1);
    });
}

// MODEL-4
TEST_F(UndoExactGtkTest, deletingTheOnlyLayer) {
    addStroke(100);
    expectExactUndoRedo([&] { layers().deleteCurrentLayer(); });
}

TEST_F(UndoExactGtkTest, drawingOnTheLayerWhichReplacedTheDeletedOne) {
    addStroke(100);
    expectExactUndoRedo(
            [&] {
                layers().deleteCurrentLayer();
                xoj::undo::insertAsStep(*control->getDocument(), *control->getUndoRedoHandler(), page, *layer(),
                                        makeStroke(150));
            },
            {}, 2);
}

// MODEL-5
TEST_F(UndoExactGtkTest, editingATextKeepsItsDepth) {
    addStroke(400);
    auto text = std::make_unique<Text>();
    text->setText("hello");
    text->setFont(XojFont("Sans", 24));
    add(std::move(text), 100, 100);
    addStroke(420);
    control->getToolController().selectTool(TOOL_TEXT);

    expectExactUndoRedo([&] {
        viewOf()->startText(105, 110);
        TextEditor* editor = viewOf()->getTextEditor();
        ASSERT_NE(editor, nullptr);
        TextEditorTestPeer::moveCursorToEnd(editor);
        TextEditorTestPeer::commitString(editor, " world");
        viewOf()->endText();
    });
    ASSERT_EQ(layer()->getElements().size(), 3U);
    EXPECT_EQ(layer()->getElements()[1]->getType(), ELEMENT_TEXT);
}

/// An attribute which this version does not know, as a plugin or a later version writes one
static const xoj::Extras PLUGIN_DATA({{"plugin.tag", "keep me"}});

TEST_F(UndoExactGtkTest, editingALinkKeepsItsDepth) {
    addStroke(400);
    auto link = std::make_unique<Link>();
    link->setText("a link");
    link->setLink(std::make_shared<UrlTarget>("https://example.org"));
    link->setFont(XojFont("Sans", 24));
    link->setExtras(PLUGIN_DATA);
    add(std::move(link), 100, 100);
    addStroke(420);
    LinkHandler handler(window->getXournal());
    const auto overlay = handler.createView(viewOf(), control->getSettings());  // makes the popovers

    expectExactUndoRedo([&] {
        handler.startEditing(page, 105, 110);
        runMainLoop();
        GtkWidget* ok = findInDialogs(control->getGtkWindow(), [](GtkWidget* w) { return isNamed(w, "btOk"); });
        ASSERT_NE(ok, nullptr);
        GtkWidget* text =
                findInDialogs(control->getGtkWindow(), [](GtkWidget* w) { return isNamed(w, "inpLinkEditText"); });
        ASSERT_NE(text, nullptr);
        gtk_text_buffer_set_text(gtk_text_view_get_buffer(GTK_TEXT_VIEW(text)), "edited", -1);
        g_signal_emit_by_name(ok, "clicked");
        runMainLoop();
    });
    ASSERT_EQ(layer()->getElements().size(), 3U);
    EXPECT_EQ(layer()->getElements()[1]->getType(), ELEMENT_LINK);
    EXPECT_EQ(layer()->getElements()[1]->getExtras().get(), PLUGIN_DATA.get());
}

TEST_F(UndoExactGtkTest, editingAFormulaKeepsItsDepth) {
    addStroke(400);
    TexImage* formula = add(std::make_unique<TexImage>(), 100, 100);
    formula->setExtras(PLUGIN_DATA);
    addStroke(420);
    expectExactUndoRedo([&] { LatexControllerTestPeer::replace(control.get(), page, formula); });
    ASSERT_EQ(layer()->getElements().size(), 3U);
    EXPECT_EQ(layer()->getElements()[1]->getType(), ELEMENT_TEXIMAGE);
    EXPECT_EQ(layer()->getElements()[1]->getExtras().get(), PLUGIN_DATA.get());
}

TEST_F(UndoExactGtkTest, verticalSpaceKeepsTheStackingOrder) {
    addStroke(300);
    addStroke(100);
    addStroke(320);
    addStroke(120);
    expectExactUndoRedo([&] {
        VerticalToolHandler handler(control.get(), page);
        handler.onButtonPressEvent(pointerAt(200), 1.0);
        handler.onMotionNotifyEvent(pointerAt(250), 1.0);
        handler.onButtonReleaseEvent(pointerAt(250), 1.0);
    });
    EXPECT_LT(layer()->getElements()[1]->getBoundingBox().y, 200);
}

TEST_F(UndoExactGtkTest, verticalSpaceAfterSwitchingSides) {
    addStroke(300);
    addStroke(100);
    addStroke(320);
    addStroke(120);
    const std::string before = snapshot(page);
    VerticalToolHandler handler(control.get(), page);
    handler.onButtonPressEvent(pointerAt(200), 1.0);
    KeyEvent ctrl{};
    ctrl.keyval = GDK_KEY_Control_L;
    handler.onKeyPressEvent(ctrl);
    handler.onKeyReleaseEvent(ctrl);
    handler.abandon();
    EXPECT_EQ(snapshot(page), before);
}

TEST_F(UndoExactGtkTest, draggingASelectionToAnotherPage) {
    auto second = std::make_shared<XojPage>(page->getWidth(), page->getHeight());
    addStroke(500, second->getSelectedLayer());
    control->getPageController().insertPage(second, 1, false);
    control->getScrollHandler()->scrollToPage(size_t{0});
    runMainLoop();

    Stroke* a = addStroke(700);
    addStroke(720);
    Stroke* c = addStroke(740);
    addStroke(760);

    expectExactUndoRedo(
            [&] {
                EditSelection* selection = select({a, c});
                const double zoom = control->getZoomControl()->getZoom();
                const auto distance = viewOf(1)->getPixelPosition().y - viewOf(0)->getPixelPosition().y;
                const double x = 150 * zoom;
                const double y = 720 * zoom;
                selection->mouseDown(CURSOR_SELECTION_MOVE, x, y);
                selection->mouseMove(x, y + distance - 300 * zoom, false, false, false);
                selection->mouseUp();
                ASSERT_EQ(selection->getSourcePage(), second) << "the drag did not reach the second page";
            },
            {page, second});
    EXPECT_EQ(second->getSelectedLayer()->getElements().size(), 3U);
}

// R7-2: each removal is recorded with the place the element had before the gesture removed anything
TEST_F(UndoExactGtkTest, erasingWholeStrokesKeepsTheStackingOrder) {
    for (double x: {60, 100, 140, 180}) {
        addUpright(x);
    }
    // The second, then the fourth, then the first: the third stays
    expectExactUndoRedo([&] { wipe(ERASER_TYPE_DELETE_STROKE, {100, 180, 60}); });
}

TEST_F(UndoExactGtkTest, erasingStrokesWhichOverlapKeepsTheStackingOrder) {
    addUpright(100);
    addUpright(102);
    addUpright(104);
    expectExactUndoRedo([&] { wipe(ERASER_TYPE_DELETE_STROKE, {102}); });
}

TEST_F(UndoExactGtkTest, erasingWholeShapesKeepsTheStackingOrderInEveryMode) {
    for (double x: {60, 100, 140, 180}) {
        addRectangle(x);
    }
    for (EraserType type: {ERASER_TYPE_DEFAULT, ERASER_TYPE_DELETE_STROKE}) {
        SCOPED_TRACE(type);
        expectExactUndoRedo([&] { wipe(type, {110, 190, 70}); });
        undo();
    }
}

TEST_F(UndoExactGtkTest, erasingShapesAndCuttingStrokesKeepsTheStackingOrder) {
    addUpright(60);
    addRectangle(100);
    addUpright(140);
    addRectangle(180);
    addUpright(300);
    addRectangle(220);
    for (EraserType type: {ERASER_TYPE_DEFAULT, ERASER_TYPE_DELETE_STROKE}) {
        SCOPED_TRACE(type);
        expectExactUndoRedo([&] { wipe(type, {190, 60, 110, 230, 140}); });
        undo();
    }
}

TEST_F(UndoExactGtkTest, cancellingAnEraseKeepsTheStackingOrder) {
    addUpright(60);
    addRectangle(100);
    addUpright(140);
    addRectangle(180);
    addRectangle(220);
    const std::string before = snapshot(page);
    for (EraserType type: {ERASER_TYPE_DEFAULT, ERASER_TYPE_DELETE_STROKE}) {
        SCOPED_TRACE(type);
        wipe(type, {190, 60, 110, 230, 140}, /*cancel=*/true);
        EXPECT_EQ(snapshot(page), before);
    }
}

TEST_F(UndoExactGtkTest, standardEraserCutsAStrokeInTheMiddleOfTheLayerIntoSeveralPieces) {
    addStroke(100);
    Stroke* line = addStroke(150);  // from x=100 to x=200
    addStroke(200);
    expectExactUndoRedo([&] { wipe(ERASER_TYPE_DEFAULT, {130, 170}); });
    const auto& elements = layer()->getElements();
    ASSERT_EQ(elements.size(), 5U) << "three pieces between the two other strokes";
    EXPECT_EQ(std::count_if(elements.begin(), elements.end(), [&](const auto& e) { return e.get() == line; }), 0);
    EXPECT_LT(elements[1]->getBoundingBox().x, elements[2]->getBoundingBox().x);
    EXPECT_LT(elements[2]->getBoundingBox().x, elements[3]->getBoundingBox().x);
}

TEST_F(UndoExactGtkTest, standardEraserCutsSeveralStrokesInOneGesture) {
    addStroke(100);
    addUpright(60);
    addUpright(100);
    addStroke(200);
    addUpright(140);
    expectExactUndoRedo([&] { wipe(ERASER_TYPE_DEFAULT, {100, 140, 60, 100}); });
    EXPECT_EQ(layer()->getElements().size(), 8U);
}

TEST_F(UndoExactGtkTest, standardEraserRemovesAStrokeOfWhichNothingIsLeft) {
    addStroke(100);
    auto dot = std::make_unique<Stroke>();
    dot->addPoint(Point(119, 150));
    dot->addPoint(Point(121, 150));
    dot->setWidth(1);
    add(std::move(dot), 0, 0);
    addStroke(200);
    expectExactUndoRedo([&] { wipe(ERASER_TYPE_DEFAULT, {120}); });
    EXPECT_EQ(layer()->getElements().size(), 2U);
}

// Older steps keep pointers to their elements: undoing the eraser brings the same objects back
TEST_F(UndoExactGtkTest, anOlderStepStillAppliesAfterItsElementWasErased) {
    addUpright(60);
    Stroke* moved = addUpright(90);
    addUpright(200);
    for (EraserType type: {ERASER_TYPE_DEFAULT, ERASER_TYPE_DELETE_STROKE}) {
        SCOPED_TRACE(type);
        expectExactUndoRedo(
                [&] {
                    select({moved})->moveSelection(10, 0, true);
                    deselect();
                    wipe(type, {100});
                },
                {}, 2);
        undo();
        undo();
    }
}

TEST_F(UndoExactGtkTest, theEraserTellsThePageWhatChanged) {
    Stroke* cut = addUpright(60);
    Shape* rectangle = addRectangle(100);
    Stroke* whole = addUpright(300);
    EventLog log(page);
    auto contents = [&] {
        std::vector<const Element*> all;
        for (const Element* e: layer()->getElementsView()) {
            all.push_back(e);
        }
        std::sort(all.begin(), all.end());
        return all;
    };
    auto changed = [](const std::vector<const Element*>& a, const std::vector<const Element*>& b) {
        std::vector<const Element*> diff;
        std::set_symmetric_difference(a.begin(), a.end(), b.begin(), b.end(), std::back_inserter(diff));
        return diff;
    };
    struct Gesture {
        EraserType type;
        std::initializer_list<double> places;
        int pagesAtEnd;   ///< page changes while the gesture runs and ends
        int pagesOnUndo;  ///< ... and on each undo or redo
    };
    // Cutting only, deleting only, both
    for (const Gesture& g:
         {Gesture{ERASER_TYPE_DEFAULT, {60}, 1, 0}, Gesture{ERASER_TYPE_DELETE_STROKE, {110, 300}, 0, 0},
          Gesture{ERASER_TYPE_DEFAULT, {60, 110}, 1, 1}}) {
        SCOPED_TRACE(g.pagesAtEnd * 10 + g.pagesOnUndo);
        const auto before = contents();
        log.clear();
        wipe(g.type, g.places);
        EXPECT_TRUE(log.elements.empty());
        EXPECT_EQ(log.pages, g.pagesAtEnd);
        const auto after = contents();
        EXPECT_GE(changed(before, after).size(), g.type == ERASER_TYPE_DELETE_STROKE ? 2U : 3U);
        for (int step = 0; step < 2; ++step) {
            log.clear();
            step == 0 ? undo() : redo();
            EXPECT_EQ(log.told(), changed(before, after));
            EXPECT_EQ(log.pages, g.pagesOnUndo);
            EXPECT_EQ(log.ranges, 0);
        }
        undo();
    }
    EXPECT_EQ(contents().size(), 3U) << cut << rectangle << whole;
}

TEST_F(UndoExactGtkTest, aCancelledEraseTellsThePageWhatCameBack) {
    addUpright(60);
    Shape* rectangle = addRectangle(100);
    EventLog log(page);
    wipe(ERASER_TYPE_DELETE_STROKE, {110}, /*cancel=*/true);
    EXPECT_EQ(log.told(), std::vector<const Element*>{rectangle});
    EXPECT_EQ(log.pages, 0);
}

TEST_F(UndoExactGtkTest, aRecognizedLineKeepsItsPlaceOnTop) {
    control->getSettings()->setStrokeRecognizerMinSize(10);
    ToolHandler* tools = control->getToolHandler();
    addStroke(100);
    struct Case {
        ToolType tool;
        ElementType result;
        const char* undoText;
    };
    // The pen's line becomes a live shape, the highlighter's stays a stroke
    for (const Case& c:
         {Case{TOOL_PEN, ELEMENT_SHAPE, "Draw shape"}, Case{TOOL_HIGHLIGHTER, ELEMENT_STROKE, "Draw stroke"}}) {
        SCOPED_TRACE(c.undoText);
        control->getToolController().selectTool(c.tool);
        tools->setDrawingType(DRAWING_TYPE_SHAPE_RECOGNIZER);
        const size_t count = layer()->getElements().size();
        expectExactUndoRedo([&] {
            PositionInputData p{};
            p.pressure = Point::NO_PRESSURE;
            p.y = 150;
            p.x = 50;
            ASSERT_TRUE(viewOf()->onButtonPressEvent(p));
            for (p.x = 60; p.x <= 250; p.x += 10) {
                viewOf()->onMotionNotifyEvent(p);
            }
            viewOf()->onButtonReleaseEvent(p);
            EXPECT_NE(control->getUndoRedoHandler()->undoDescription().find(c.undoText), std::string::npos)
                    << control->getUndoRedoHandler()->undoDescription();
        });
        ASSERT_EQ(layer()->getElements().size(), count + 1);
        EXPECT_EQ(layer()->getElements().back()->getType(), c.result);
    }
}

// R7-3
TEST_F(UndoExactGtkTest, undoOfMergeLayerDownPutsALayerInTheMiddleBack) {
    addStroke(100);
    layers().addNewLayer(false);
    addStroke(120);
    addStroke(130);
    layers().addNewLayer(false);
    addStroke(140);
    layers().addNewLayer(false);
    addStroke(160);
    for (Layer::Index id: {2U, 3U, 4U}) {
        SCOPED_TRACE(id);
        layers().switchToLay(layers().getCurrentPage(), id);
        expectExactUndoRedo([&] { layers().mergeCurrentLayerDown(); });
        undo();
        EXPECT_EQ(page->getSelectedLayerId(), id);
    }
}

// CHROME-2
TEST_F(UndoExactGtkTest, paperColorCanBeUndone) {
    control->getUndoRedoHandler()->clearContents();
    ASSERT_FALSE(control->getUndoRedoHandler()->isChanged());
    expectExactUndoRedo([&] {
        control->changePageBackgroundColor();
        runMainLoop();
        GtkWidget* hex = findInDialogs(control->getGtkWindow(), [](GtkWidget* w) { return ADW_IS_ENTRY_ROW(w); });
        ASSERT_NE(hex, nullptr);
        gtk_editable_set_text(GTK_EDITABLE(hex), "#123456");
        GtkWidget* ok = findInDialogs(control->getGtkWindow(), [](GtkWidget* w) { return isNamed(w, "btOk"); });
        ASSERT_NE(ok, nullptr);
        g_signal_emit_by_name(ok, "clicked");
        runMainLoop();
    });
    EXPECT_TRUE(control->getUndoRedoHandler()->isChanged());
}

// MODEL-9
TEST_F(UndoExactGtkTest, insertingALinkIsNamed) {
    xoj::undo::insertAsStep(*control->getDocument(), *control->getUndoRedoHandler(), page, *layer(),
                            std::make_unique<Link>());
    EXPECT_NE(control->getUndoRedoHandler()->undoDescription().find("link"), std::string::npos)
            << control->getUndoRedoHandler()->undoDescription();
}

// Operations which were right, kept that way

TEST_F(UndoExactGtkTest, deletingASelection) {
    Stroke* a = addStroke(100);
    addStroke(120);
    Stroke* c = addStroke(140);
    addStroke(160);
    expectExactUndoRedo([&] {
        select({a, c});
        control->deleteSelection();
    });
}

TEST_F(UndoExactGtkTest, duplicatingASelection) {
    Stroke* a = addStroke(100);
    addStroke(120);
    expectExactUndoRedo([&] { select({a})->copySelection(); });
}

TEST_F(UndoExactGtkTest, arrangingASelection) {
    Stroke* a = addStroke(100);
    addStroke(120);
    Stroke* c = addStroke(140);
    addStroke(160);
    expectExactUndoRedo([&] {
        control->getUndoRedoHandler()->addUndoAction(
                select({a, c})->rearrangeInsertionOrder(EditSelection::OrderChange::BringToFront));
    });
}

TEST_F(UndoExactGtkTest, movingASelection) {
    Stroke* a = addStroke(100);
    addStroke(120);
    expectExactUndoRedo([&] { select({a})->moveSelection(10, 10, true); });
}

TEST_F(UndoExactGtkTest, mergingAndMovingLayers) {
    addStroke(100);
    layers().addNewLayer(false);
    addStroke(120);
    addStroke(140);
    expectExactUndoRedo([&] { layers().mergeCurrentLayerDown(); });
    layers().addNewLayer(false);
    addStroke(160);
    expectExactUndoRedo([&] { layers().moveCurrentLayer(false); });
}

}  // namespace

namespace {
/// What plugins may have written: one which is there, one which is not, and a value which is broken
const xoj::Extras::List DATA_OF_PLUGINS = {{"plugin.color-by-tag", R"({"tag":"exam"})"},
                                           {"plugin.not__here", R"(["a",1,2.5])"},
                                           {"plugin.broken", R"({"tag":)"}};

/// Everything has data of plugins: the document, its page, two layers, and what is on them
class DataOfPluginsGtkTest: public UndoExactGtkTest {
protected:
    void SetUp() override {
        UndoExactGtkTest::SetUp();
        if (IsSkipped() || HasFatalFailure()) {
            return;
        }
        edit([&](const DocumentWrite& write) {
            page->setExtras(write, named("page"));
            layer()->setExtras(write, named("lower"));
        });
        stroke = addStroke(400);
        stroke->setExtras(named("stroke"));
        layers().addNewLayer(false);
        edit([&](const DocumentWrite& write) { layer()->setExtras(write, named("upper")); });
        auto words = std::make_unique<Text>();
        words->setText("hello");
        words->setFont(XojFont("Sans", 24));
        text = add(std::move(words), 100, 100);
        text->setExtras(named("text"));
    }

    static xoj::Extras named(const std::string& name) {
        auto list = DATA_OF_PLUGINS;
        list.emplace_back("plugin.name", name);
        return xoj::Extras(std::move(list));
    }
    static std::string nameOf(const xoj::Extras& extras) {
        const auto& list = extras.get();
        return list.size() == DATA_OF_PLUGINS.size() + 1 &&
                               std::equal(DATA_OF_PLUGINS.begin(), DATA_OF_PLUGINS.end(), list.begin()) ?
                       list.back().second :
                       "nothing";
    }
    /// "page[lower: stroke][upper: text]"
    std::string names() const {
        std::string all;
        for (size_t i = 0; i < control->getDocument()->getPageCount(); ++i) {
            const PageRef p = control->getDocument()->getPage(i);
            all += (i ? " " : "") + nameOf(p->getExtras());
            for (const Layer* l: p->getLayersView()) {
                all += "[" + nameOf(l->getExtras()) + ":";
                for (const Element* e: l->getElementsView()) {
                    all += " " + nameOf(e->getExtras());
                }
                all += "]";
            }
        }
        return all;
    }

    Stroke* stroke = nullptr;
    Text* text = nullptr;
};
}  // namespace

TEST_F(DataOfPluginsGtkTest, aPastedElementHasThem) {
    expectExactUndoRedo([&] {
        select({text});
        copyAndPaste();
    });
    EXPECT_EQ(names(), "page[lower: stroke][upper: text text]");
}

TEST_F(DataOfPluginsGtkTest, aCopyOfALayerHasThem) {
    expectExactUndoRedo([&] { layers().copyCurrentLayer(); });
    EXPECT_EQ(names(), "page[lower: stroke][upper: text][upper: text]");
}

TEST_F(DataOfPluginsGtkTest, theLowerOfTwoMergedLayersKeepsItsOwn) {
    expectExactUndoRedo([&] { layers().mergeCurrentLayerDown(); });
    EXPECT_EQ(names(), "page[lower: stroke text]");
}

TEST_F(DataOfPluginsGtkTest, anElementTakesThemToAnotherLayer) {
    expectExactUndoRedo([&] {
        select({text});
        control->moveSelectionToLayer(0);
    });
    EXPECT_EQ(names(), "page[lower: text stroke][upper:]");
}

TEST_F(DataOfPluginsGtkTest, aCopyOfAPageHasThem) {
    control->getPageController().duplicatePages({0});
    runMainLoop();
    const std::string one = "page[lower: stroke][upper: text]";
    EXPECT_EQ(names(), one + " " + one);
    undo();
    EXPECT_EQ(names(), one);
    redo();
    EXPECT_EQ(names(), one + " " + one);
}

TEST_F(DataOfPluginsGtkTest, everyPieceOfAnErasedStrokeHasThem) {
    layers().switchToLay(layers().getCurrentPage(), 1);
    addUpright(150)->setExtras(named("cut"));
    expectExactUndoRedo([&] { wipe(ERASER_TYPE_DEFAULT, {150}); });
    EXPECT_EQ(names(), "page[lower: stroke cut cut][upper: text]");
}

TEST_F(DataOfPluginsGtkTest, anEditedTextKeepsThem) {
    control->getToolController().selectTool(TOOL_TEXT);
    expectExactUndoRedo([&] {
        viewOf()->startText(105, 110);
        TextEditor* editor = viewOf()->getTextEditor();
        ASSERT_NE(editor, nullptr);
        TextEditorTestPeer::commitString(editor, "more ");
        viewOf()->endText();
    });
    EXPECT_EQ(names(), "page[lower: stroke][upper: text]");
}
