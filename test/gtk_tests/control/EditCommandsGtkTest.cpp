/*
 * Xournal++
 *
 * Every command which adds, removes or reorders elements on a layer, or the layers of a page: where the elements are
 * afterwards, how many undo steps it makes and what they are called in the menu, which elements are selected and which
 * layer is in use, after the command, after undo and after redo. And the saved document is exactly the same again.
 *
 * A new command is one entry in the table.
 *
 * @license GNU GPLv2 or later
 */

#include <algorithm>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <shared_mutex>
#include <string>
#include <vector>

#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "../LatexControllerTestPeer.h"
#include "../Onlooker.h"
#include "../TextEditorTestPeer.h"
#include "../plugin/LuaApiFixture.h"
#include "control/ClipboardController.h"
#include "control/CompassController.h"
#include "control/PageBackgroundChangeController.h"
#include "control/ScrollHandler.h"
#include "control/ToolHandler.h"
#include "control/UndoRedoController.h"
#include "control/layer/LayerController.h"
#include "control/pages/PageController.h"
#include "control/stylebar/StyleBarModel.h"
#include "control/tools/EditSelection.h"
#include "control/tools/LinkHandler.h"
#include "control/tools/PdfElemSelection.h"
#include "control/xojfile/LoadHandler.h"
#include "control/xojfile/SaveHandler.h"
#include "gui/PdfFloatingToolbox.h"
#include "model/Compass.h"
#include "model/Ids.h"
#include "model/Link.h"
#include "model/LinkTarget.h"
#include "model/Shape.h"
#include "model/ShapeBinding.h"
#include "model/TexImage.h"
#include "model/Text.h"
#include "undo/UndoRedoHandler.h"
#include "util/OutputStream.h"
#include "util/serializing/BinObjectEncoding.h"
#include "util/serializing/ObjectInputStream.h"
#include "util/serializing/ObjectOutputStream.h"
#include "view/overlays/OverlayView.h"

#include "DocumentEdit.h"
#include "ToastTexts.h"
#include "ToolFixture.h"
#include "config.h"

namespace {

/**
 * Two pages. The first one has three layers, of which the middle one is in use:
 *    top     g h
 *    middle  c d T R W L F e     c, d, e are strokes, T a text, R a rectangle to which the arrow W is bound, L a link,
 *                                F a formula
 *    bottom  a b
 * What a command adds is called n.
 */
class EditCommandsGtk: public ::testing::Test, protected ToolFixture {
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

    LayerController* layers() const { return control->getLayerController(); }

    template <class T>
    T* add(const DocumentWrite& write, Layer* layer, char name, std::unique_ptr<T> element) {
        T* raw = element.get();
        layer->addElement(write, std::move(element));
        names[raw] = name;
        return raw;
    }

    void addStroke(const DocumentWrite& write, Layer* layer, char name, double y) {
        auto s = std::make_unique<Stroke>();
        s->setWidth(3);
        s->addPoint(Point(80, y));
        s->addPoint(Point(180, y));
        add(write, layer, name, std::move(s));
    }

    void prepare() {
        control->clearSelectionEndText();
        control->getWindow()->getPdfToolbox()->cancelSelection();
        pump();
        control->getDocumentOpener().openFileWithoutSavingTheCurrentDocument(pdfPath, false, -1, [](bool) {});
        pump();
        control->getZoomControl()->setZoomFitMode(false);
        control->getZoomControl()->setZoom(1.0);
        control->getPageBackgroundChangeController()->insertNewPage(1);
        control->getScrollHandler()->scrollToPage(size_t{0});
        pump();
        control->firePageSelected(size_t{0});
        pump();
        page = control->getDocument()->getPage(0);
        view = xournal->getViewFor(0);
        layers()->addNewLayer(false);
        layers()->addNewLayer(false);
        layers()->switchToLay(layers()->getCurrentPage(), 2);
        names.clear();
        edit([&](const DocumentWrite& write) {
            const auto& l = page->getLayers();
            addStroke(write, l[0], 'a', 60);
            addStroke(write, l[0], 'b', 90);
            addStroke(write, l[1], 'c', 120);
            addStroke(write, l[1], 'd', 150);
            auto text = std::make_unique<Text>();
            text->setFont(XojFont("Sans", 20));
            text->setText("hello");
            text->move(300, 100);
            add(write, l[1], 'T', std::move(text));
            auto* box = add(write, l[1], 'R',
                            Shape::makeClosed(ShapeKind::Rectangle, {{360, 240}, 100, 60, 0}, Color(0x112233U), {}));
            auto* arrow = add(
                    write, l[1], 'W',
                    Shape::makeLinear(ShapeKind::Arrow, std::vector<xoj::util::Point<double>>{{500, 400}, {380, 270}},
                                      Color(0x112233U), {}));
            arrow->setBinding(ShapeEnd::End, {box->getId()});
            auto link = std::make_unique<Link>();
            link->setText("a link");
            link->setLink(std::make_shared<UrlTarget>("https://example.invalid/"));
            link->setFont(XojFont("Sans", 20));
            link->move(80, 300);
            add(write, l[1], 'L', std::move(link));
            auto formula = std::make_unique<TexImage>();
            formula->move(80, 400);
            add(write, l[1], 'F', std::move(formula));
            addStroke(write, l[1], 'e', 180);
            xoj::shape::rerouteBindings(*l[1], xoj::shape::LayerBindingTargets(*l[1]));
            addStroke(write, l[2], 'g', 210);
            addStroke(write, l[2], 'h', 240);
        });
        page->firePageChanged();
        pump();
        ASSERT_EQ(control->getZoomControl()->getZoom(), 1.0);
        control->getToolHandler()->setDrawingType(DRAWING_TYPE_DEFAULT);
        control->getUndoRedoHandler()->clearContents();
    }

    char nameOf(const Element* e) const {
        const auto it = names.find(e);
        return it == names.end() ? 'n' : it->second;
    }
    const Element* find(char name) const {
        for (const auto& [e, n]: names) {
            if (n == name) {
                return e;
            }
        }
        return nullptr;
    }

    /// The elements of these names on the layer in use, n for all new ones
    EditSelection* select(const std::string& wanted) {
        InsertionOrderRef refs;
        Element::Index pos = 0;
        for (const Element* e: page->getSelectedLayer()->getElementsView()) {
            if (wanted.find(nameOf(e)) != std::string::npos) {
                refs.emplace_back(e, pos);
            }
            ++pos;
        }
        xournal->setSelection(
                SelectionFactory::createFromElementsOnActiveLayer(control.get(), page, view, std::move(refs))
                        .release());
        return xournal->getSelection();
    }

    std::string selected() const {
        std::string out;
        if (const EditSelection* s = xournal->getSelection()) {
            for (const Element* e: s->getElementsView()) {
                out += nameOf(e);
            }
        }
        return out.empty() ? "-" : out;
    }

    /// The elements, layer by layer and page by page
    std::string where() const {
        std::string out;
        for (size_t i = 0; i < control->getDocument()->getPageCount(); ++i) {
            out += i ? " | " : "";
            bool first = true;
            for (const Layer* l: control->getDocument()->getPage(i)->getLayersView()) {
                out += first ? "" : ", ";
                first = false;
                for (const Element* e: l->getElementsView()) {
                    out += nameOf(e);
                }
            }
        }
        return out;
    }

    /// The saved document, without what a save adds by itself, and which objects are where
    std::string state() const {
        struct StringOutput: OutputStream {
            std::string data;
            void write(const char* d, size_t n) override { data.append(d, n); }
            void close() override {}
        } out;
        {
            std::shared_lock lock(*control->getDocument());
            SaveHandler handler;
            handler.prepareSave(control->getDocument(), fs::path(g_get_tmp_dir()) / "xoj-edit-commands.xopp");
            handler.saveTo(&out);
        }
        for (const std::string tag: {"preview", "title"}) {
            const std::string open = "<" + tag + ">", close = "</" + tag + ">";
            if (const size_t i = out.data.find(open); i != std::string::npos) {
                out.data.erase(i, out.data.find(close, i) - i + close.size());
            }
        }
        for (const Layer* l: page->getLayersView()) {
            out.data += "\nlayer " + std::to_string(reinterpret_cast<uintptr_t>(l)) + ":";
            for (const Element* e: l->getElementsView()) {
                out.data += " " + std::to_string(reinterpret_cast<uintptr_t>(e));
            }
        }
        return out.data;
    }

    std::string layerInUse() const { return std::to_string(page->getSelectedLayerId()); }

    void gesture(const std::vector<std::pair<double, double>>& points) {
        view->onButtonPressEvent(pos(points.front().first, points.front().second));
        for (const auto& [x, y]: points) {
            view->onMotionNotifyEvent(pos(x, y));
        }
        view->onButtonReleaseEvent(pos(points.back().first, points.back().second));
    }

    void draw(DrawingType type) {
        choose(TOOL_PEN);
        control->getToolHandler()->setDrawingType(type);
        gesture({{60, 640}, {120, 660}, {200, 700}});
    }

    void drawShape(ShapeToolKind kind, const std::vector<std::pair<double, double>>& points) {
        choose(TOOL_SHAPE);
        control->getToolHandler()->setShapeKind(kind);
        gesture(points);
    }

    void write(double x, double y, const std::function<void(TextEditor*)>& what) {
        choose(TOOL_TEXT);
        view->startText(x, y);
        ASSERT_NE(view->getTextEditor(), nullptr);
        what(view->getTextEditor());
        view->endText();
    }

    void withCompass(const std::function<void(CompassController&)>& what) {
        Compass compass;
        CompassController controller(view, &compass);
        controller.translate({300, 400});
        what(controller);
    }

    /// Opens the dialog for the link at this place, or for a new one, and accepts it
    void editLink(int x, int y) {
        LinkHandler handler(xournal);
        const auto overlay = handler.createView(view, control->getSettings());  // makes the popovers
        handler.startEditing(page, x, y);
        pump();
        GtkWidget* ok = nullptr;
        GtkWidget* text = nullptr;
        GList* windows = gtk_window_list_toplevels();
        for (GList* l = windows; l; l = l->next) {
            if (l->data != control->getGtkWindow() && gtk_widget_get_visible(GTK_WIDGET(l->data))) {
                ok = ok ? ok : findNamed(GTK_WIDGET(l->data), "btOk");
                text = text ? text : findNamed(GTK_WIDGET(l->data), "inpLinkEditText");
            }
        }
        g_list_free(windows);
        ASSERT_NE(ok, nullptr);
        ASSERT_NE(text, nullptr);
        gtk_text_buffer_set_text(gtk_text_view_get_buffer(GTK_TEXT_VIEW(text)), "edited", -1);
        g_signal_emit_by_name(ok, "clicked");
        pump();
    }
    static GtkWidget* findNamed(GtkWidget* root, const char* id) {
        if (GTK_IS_BUILDABLE(root) && g_strcmp0(gtk_buildable_get_buildable_id(GTK_BUILDABLE(root)), id) == 0) {
            return root;
        }
        for (GtkWidget* c = gtk_widget_get_first_child(root); c; c = gtk_widget_get_next_sibling(c)) {
            if (GtkWidget* found = findNamed(c, id)) {
                return found;
            }
        }
        return nullptr;
    }

    /// Highlights the line of text of the PDF page
    void markPdfText(Color color) {
        choose(TOOL_SMART_SELECT);
        auto* bar = window->getPdfToolbox();
        bar->newSelection(55, 590, control->getCurrentPage());
        bar->getSelection()->currentPos(300, 605, XojPdfPageSelectionStyle::Linear);
        ASSERT_TRUE(bar->getSelection()->finalizeSelectionAndRepaint(XojPdfPageSelectionStyle::Linear));
        bar->show(200, 200);
        bar->pickHighlightColor(color);
    }

    std::string copyToString() {
        ObjectOutputStream out(new BinObjectEncoding());
        out.writeString(PROJECT_STRING);
        xournal->getSelection()->serialize(out);
        GString* data = out.stealData();
        std::string result(data->str, data->len);
        g_string_free(data, true);
        return result;
    }
    void copyAndPaste(const std::string& what) {
        select(what);
        const std::string data = copyToString();
        control->clearSelection();
        ObjectInputStream in;
        ASSERT_TRUE(in.read(data.data(), data.size()));
        control->getClipboardController().clipboardPasteXournal(in);
    }
    ClipboardListener* clipboard() const { return &control->getClipboardController(); }

    static GdkPixbuf* newPicture() {
        GdkPixbuf* pixbuf = gdk_pixbuf_new(GDK_COLORSPACE_RGB, true, 8, 40, 30);
        gdk_pixbuf_fill(pixbuf, 0x336699ff);
        return pixbuf;
    }

    /// @param further by how much the elements get other coordinates there
    void dragToOtherPage(double further = 0) {
        EditSelection* s = xournal->getSelection();
        XojPageView* const target = xournal->getViewFor(1);
        const auto r = s->getRect();
        const double x = r.x + r.width / 2, y = r.y + r.height / 2;
        s->mouseDown(CURSOR_SELECTION_MOVE, x, y);
        s->mouseMove(x + further, y + target->getPixelPosition().y - view->getPixelPosition().y + further, false, false,
                     false);
        s->mouseUp();
        EXPECT_EQ(s->getView(), target);
    }

#ifdef ENABLE_PLUGINS
    void plugin(const std::string& body) {
        TestPlugin p(control.get(), "function run()\n" + body + "\nend");
        EXPECT_TRUE(p.call("run"));
    }
#endif

    struct Command {
        const char* name;
        std::function<void()> run;
        /// "steps, as in the Undo menu | selected | layer in use | elements". The second and third one after the
        /// command, after undo and after redo
        const char* outcome;
    };
    std::vector<Command> commands();

    std::map<const Element*, char> names;
};

auto EditCommandsGtk::commands() -> std::vector<Command> {
    using Order = EditSelection::OrderChange;
    const auto arrange = [this](const char* what, Order change) {
        return [=, this] {
            select(what);
            control->reorderSelection(change);
        };
    };
    std::vector<Command> all = {
            // Drawing
            {"pen", [this] { draw(DRAWING_TYPE_DEFAULT); }, "Undo: Draw stroke | - - - | 2 2 2 | ab, cdTRWLFen, gh | "},
            {"rectangle as a stroke", [this] { draw(DRAWING_TYPE_RECTANGLE); },
             "Undo: Draw stroke | - - - | 2 2 2 | ab, cdTRWLFen, gh | "},
            {"spline",
             [this] {
                 choose(TOOL_PEN);
                 control->getToolHandler()->setDrawingType(DRAWING_TYPE_SPLINE);
                 for (const auto& [x, y]: {std::pair(60, 640), std::pair(160, 700), std::pair(260, 640)}) {
                     view->onButtonPressEvent(pos(x, y));
                     view->onButtonReleaseEvent(pos(x, y));
                 }
                 view->onButtonDoublePressEvent(pos(260, 640));
             },
             "Undo: Draw stroke | - - - | 2 2 2 | ab, cdTRWLFen, gh | "},
            {"rectangle", [this] { drawShape(ShapeToolKind::Rectangle, {{60, 640}, {120, 660}, {200, 700}}); },
             "Undo: Draw shape | - - - | 2 2 2 | ab, cdTRWLFen, gh | "},
            {"arrow to the rectangle",
             [this] { drawShape(ShapeToolKind::Arrow, {{200, 500}, {300, 300}, {360, 240}}); },
             "Undo: Draw shape | - - - | 2 2 2 | ab, cdTRWLFen, gh | "},
            {"mark of the compass", [this] { withCompass([](auto& c) { c.markOrigin(); }); },
             "Undo: Draw stroke | - - - | 2 2 2 | ab, cdTRWLFen, gh | "},
            {"line along the compass",
             [this] {
                 withCompass([](auto& c) {
                     c.createRadialStroke(40);
                     c.finalizeRadialStroke();
                 });
             },
             "Undo: Draw stroke | - - - | 2 2 2 | ab, cdTRWLFen, gh | "},
            {"vertical space",
             [this] {
                 choose(TOOL_VERTICAL_SPACE);
                 gesture({{50, 140}, {50, 190}});
             },
             "Undo: Move | - - - | 2 2 2 | ab, cdTRWLFe, gh | "},
            {"vertical space below everything",
             [this] {
                 choose(TOOL_VERTICAL_SPACE);
                 gesture({{50, 800}, {50, 820}});
             },
             " | - - - | 2 2 2 | ab, cdTRWLFe, gh | "},
            {"erase two objects",
             [this] {
                 choose(TOOL_ERASER);
                 control->getToolHandler()->setEraserType(ERASER_TYPE_DELETE_STROKE);
                 gesture({{100, 110}, {100, 120}, {100, 150}});
             },
             "Undo: Erase stroke | - - - | 2 2 2 | ab, TRWLFe, gh | "},
            // Text, links, formulas, pictures
            {"new text", [this] { write(300, 640, [](auto* e) { TextEditorTestPeer::commitString(e, "new"); }); },
             "Undo: Write text | - - - | 2 2 2 | ab, cdTRWLFen, gh | "},
            {"change a text", [this] { write(310, 110, [](auto* e) { TextEditorTestPeer::commitString(e, "x"); }); },
             "Undo: Edit text | - - - | 2 2 2 | ab, cdnRWLFe, gh | "},
            {"empty a text",
             [this] {
                 write(310, 110, [](auto* e) { gtk_text_buffer_set_text(TextEditorTestPeer::buffer(e), "", -1); });
             },
             "Undo: Erase stroke | - - - | 2 2 2 | ab, cdRWLFe, gh | "},
            {"new link", [this] { editLink(300, 700); }, "Undo: Insert link | - - - | 2 2 2 | ab, cdTRWLFen, gh | "},
            {"change a link", [this] { editLink(85, 310); }, "Undo: Edit link | - - - | 2 2 2 | ab, cdTRWnFe, gh | "},
            {"new formula", [this] { LatexControllerTestPeer::insert(control.get(), page, 300, 640); },
             "Undo: Insert latex | n - - | 2 2 2 | ab, cdTRWLFen, gh | "},
            {"change a formula", [this] { LatexControllerTestPeer::replace(control.get(), page, find('F')); },
             "Undo: Edit LaTeX | n F n | 2 2 2 | ab, cdTRWLne, gh | "},
            {"mark a line of the PDF", [this] { markPdfText(Color(255, 0, 255)); },
             "Undo: Draw stroke | - - - | 2 2 2 | ab, cdTRWLFen, gh | "},
            {"mark it again in another colour",
             [this] {
                 markPdfText(Color(255, 0, 255));
                 markPdfText(Color(0, 0, 255));
             },
             "Undo: Change color, Undo: Draw stroke | - - - | 2 2 2 | ab, cdTRWLFen, gh | "},
            // Clipboard
            {"paste a text", [this] { clipboard()->clipboardPasteText("pasted"); },
             "Undo: Write text | n - - | 2 2 2 | ab, cdTRWLFen, gh | "},
            {"paste a picture",
             [this] {
                 GdkPixbuf* picture = newPicture();
                 clipboard()->clipboardPasteImage(picture);
                 g_object_unref(picture);
             },
             "Undo: Insert image | n - - | 2 2 2 | ab, cdTRWLFen, gh | "},
            {"paste a stroke", [this] { copyAndPaste("d"); },
             "Undo: Paste stroke | n - - | 2 2 2 | ab, cdTRWLFen, gh | "},
            {"paste a shape", [this] { copyAndPaste("R"); },
             "Undo: Paste shape | n - - | 2 2 2 | ab, cdTRWLFen, gh | "},
            {"paste several", [this] { copyAndPaste("dTRW"); },
             "Undo: Paste elements | nnnn - - | 2 2 2 | ab, cdTRWLFennnn, gh | "},
            // Selections
            {"duplicate", [this] { select("dR")->copySelection(); },
             "Undo: Insert elements | nn - - | 2 2 2 | ab, cndnTRWLFe, gh | "},
            {"delete a stroke",
             [this] {
                 select("d");
                 control->deleteSelection();
             },
             "Undo: Delete stroke | - - - | 2 2 2 | ab, cTRWLFe, gh | "},
            {"delete a link",
             [this] {
                 select("L");
                 control->deleteSelection();
             },
             "Undo: Delete link | - - - | 2 2 2 | ab, cdTRWFe, gh | "},
            {"delete several",
             [this] {
                 select("dRe");
                 control->deleteSelection();
             },
             "Undo: Delete elements | - - - | 2 2 2 | ab, cTWLF, gh | "},
            {"bring to front", arrange("dR", Order::BringToFront),
             "Undo: Arrange | dR dR dR | 2 2 2 | ab, cTWLFedR, gh | "},
            {"bring forward", arrange("dR", Order::BringForward),
             "Undo: Bring forward | dR dR dR | 2 2 2 | ab, cTWdRLFe, gh | "},
            {"send backward", arrange("dR", Order::SendBackward),
             "Undo: Send backward | dR dR dR | 2 2 2 | ab, dRcTWLFe, gh | "},
            {"send to back", arrange("Re", Order::SendToBack),
             "Undo: Send to back | Re Re Re | 2 2 2 | ab, RecdTWLF, gh | "},
            {"to the top layer",
             [this] {
                 select("dRe");
                 control->moveSelectionToLayer(2);
             },
             "Undo: Move selection to layer | dRe - - | 3 2 3 | ab, cTWLF, gdhRe | "},
            {"to the bottom layer",
             [this] {
                 select("dRe");
                 control->moveSelectionToLayer(0);
             },
             "Undo: Move selection to layer | dRe - - | 1 2 1 | adbRe, cTWLF, gh | "},
            {"to the other page",
             [this] {
                 select("dTR");
                 dragToOtherPage();
             },
             "Undo: Move | dTR - - | 2 2 2 | ab, cWLFe, gh | dTR"},
            {"move", [this] { select("dT")->moveSelection(10, 20, true); },
             "Undo: Move | dT dT dT | 2 2 2 | ab, cdTRWLFe, gh | "},
            // Layers
            {"new layer above", [this] { layers()->addNewLayer(false); },
             "Undo: Insert layer | - - - | 3 3 3 | ab, cdTRWLFe, , gh | "},
            {"new layer below", [this] { layers()->addNewLayer(true); },
             "Undo: Insert layer | - - - | 2 3 2 | ab, , cdTRWLFe, gh | "},
            {"new layer on top",
             [this] {
                 layers()->switchToLay(layers()->getCurrentPage(), 3);
                 layers()->addNewLayer(false);
             },
             "Undo: Insert layer | - - - | 4 3 4 | ab, cdTRWLFe, gh,  | "},
            {"duplicate the layer", [this] { layers()->copyCurrentLayer(); },
             "Undo: Insert layer | - - - | 3 3 3 | ab, cdTRWLFe, nnnnnnnn, gh | "},
            {"delete the layer", [this] { layers()->deleteCurrentLayer(); },
             "Undo: Delete layer | - - - | 2 2 2 | ab, gh | "},
            {"delete all layers",
             [this] {
                 layers()->deleteCurrentLayer();
                 layers()->deleteCurrentLayer();
                 layers()->deleteCurrentLayer();
             },
             "Undo: Delete layer, Undo: Delete layer, Undo: Delete layer | - - - | 1 2 1 |  | "},
            {"move the layer up", [this] { layers()->moveCurrentLayer(true); },
             "Undo: Move layer | - - - | 3 2 3 | ab, gh, cdTRWLFe | "},
            {"move the layer down", [this] { layers()->moveCurrentLayer(false); },
             "Undo: Move layer | - - - | 1 2 1 | cdTRWLFe, ab, gh | "},
            {"move the bottom layer to the top", [this] { layers()->moveLayerTo(1, 3); },
             "Undo: Move layer | - - - | 3 1 3 | cdTRWLFe, gh, ab | "},
            {"merge the layer down", [this] { layers()->mergeCurrentLayerDown(); },
             "Undo: Merge layer down | - - - | 1 2 1 | abcdTRWLFe, gh | "},
    };
#ifdef ENABLE_PLUGINS
    const std::string two = "{ { x = {10, 50}, y = {10, 10} }, { x = {10, 50}, y = {20, 20} } }";
    const auto lua = [&](const char* name, const std::string& options, const char* outcome) {
        all.push_back({name, [=, this] { plugin("app.addStrokes{ strokes = " + two + options + " }"); }, outcome});
    };
    lua("plugin, one step", "", "Undo: Insert elements | - - - | 2 2 2 | ab, cdTRWLFenn, gh | ");
    lua("plugin, a step each", ", allowUndoRedoAction = 'individual'",
        "Undo: Draw stroke, Undo: Draw stroke | - - - | 2 2 2 | ab, cdTRWLFenn, gh | ");
    lua("plugin, no step", ", allowUndoRedoAction = 'none'", " | - - - | 2 2 2 | ab, cdTRWLFenn, gh | ");
    all.push_back({"plugin, a picture",
                   [this] {
                       const fs::path file = fs::path(g_get_tmp_dir()) / "xoj-edit-commands.png";
                       GdkPixbuf* picture = newPicture();
                       ASSERT_TRUE(gdk_pixbuf_save(picture, file.string().c_str(), "png", nullptr, nullptr));
                       g_object_unref(picture);
                       plugin("app.addImages{ images = { { path = [[" + file.string() + "]], x = 20, y = 20 } } }");
                       fs::remove(file);
                   },
                   "Undo: Insert elements | n - - | 2 2 2 | ab, cdTRWLFen, gh | "});
#endif
    return all;
}

TEST_F(EditCommandsGtk, undoAndRedoOfEveryCommand) {
    auto* history = control->getUndoRedoHandler();
    const size_t count = commands().size();
    for (size_t i = 0; i < count; ++i) {
        const Command command = commands()[i];
        SCOPED_TRACE(command.name);
        prepare();
        const std::string before = state();
        command.run();
        pump();
        const std::string after = state();
        const std::string places = where();
        std::string selections = selected(), inUse = layerInUse(), texts;

        size_t steps = 0;
        for (; history->canUndo(); ++steps) {
            texts += (texts.empty() ? "" : ", ") + history->undoDescription();
            UndoRedoController::undo(control.get());
            pump();
        }
        if (steps > 0) {
            EXPECT_EQ(state(), before) << "undone";
        }
        selections += " " + selected();
        inUse += " " + layerInUse();
        for (size_t n = 0; n < steps; ++n) {
            UndoRedoController::redo(control.get());
            pump();
        }
        EXPECT_EQ(state(), after) << "redone";
        selections += " " + selected();
        inUse += " " + layerInUse();
        EXPECT_EQ(texts + " | " + selections + " | " + inUse + " | " + places, command.outcome);

        // Without a selection, once more
        for (int round = 0; round < 2; ++round) {
            control->clearSelectionEndText();
            for (size_t n = 0; n < steps; ++n) {
                round == 0 ? UndoRedoController::undo(control.get()) : UndoRedoController::redo(control.get());
            }
            if (steps > 0) {
                EXPECT_EQ(state(), round == 0 ? before : after) << "the second time, round " << round;
            }
        }
    }
}

// A save, an export or a render between two parts of a step would write or draw what never was on the page
TEST_F(EditCommandsGtk, nobodySeesHalfOfAStep) {
    auto* history = control->getUndoRedoHandler();
    std::vector<Command> all = commands();
    all.push_back({"to other coordinates on the other page", [this] { select("dTR"), dragToOtherPage(40); }, ""});
    all.push_back({"move an arrow off its rectangle", [this] { select("W")->moveSelection(40, 60, true); }, ""});
    all.push_back({"move a rectangle and its arrow", [this] { select("R")->moveSelection(40, 60, true); }, ""});
    all.push_back({"several values of the style",
                   [this] {
                       xoj::stylebar::StyleEdit edit;
                       edit.color = Color(0xffff0000U);
                       edit.width = 7;
                       edit.strokeFill = true;
                       EXPECT_TRUE(select("cdTR")->applyStyleEdit(edit, {}));
                   },
                   ""});
    all.push_back({"turn a page", [this] { control->getPageController().rotatePages({0}, 90); }, ""});
    all.push_back({"rename a layer", [this] { layers()->renameLayer(2, "other"); }, ""});
    for (size_t i = 0; i < all.size(); ++i) {
        // Its elements are looked up when it runs, but the pictures of the clipboard are made for each run
        const Command command = i < all.size() - 6 ? commands()[i] : all[i];
        SCOPED_TRACE(command.name);
        prepare();
        command.run();
        pump();
        const auto step = [&](const char* direction, bool (UndoRedoHandler::*possible)(), auto go) {
            SCOPED_TRACE(direction);
            while ((history->*possible)()) {
                control->clearSelectionEndText();
                const std::string before = state();
                xoj::test::Onlooker onlooker(*control, [this] { return state(); });
                (history->*go)();
                const std::string after = state();
                for (const std::string& seen: onlooker.seen) {
                    EXPECT_NE(seen, "locked");
                    EXPECT_TRUE(seen == "locked" || seen == before || seen == after)
                            << history->undoDescription() << " was seen half done";
                }
            }
        };
        step("undo", &UndoRedoHandler::canUndo, &UndoRedoHandler::undo);
        step("redo", &UndoRedoHandler::canRedo, &UndoRedoHandler::redo);
    }
}

// What is selected when undo or redo is chosen is selected afterwards, if it is still on the layer in use
TEST_F(EditCommandsGtk, reselectionAfterUndoAndRedo) {
    const auto type = [this](const char* text) {
        write(310, 110, [text](auto* e) { TextEditorTestPeer::commitString(e, text); });
    };
    const auto erase = [this](EraserType eraser) {
        choose(TOOL_ERASER);
        control->getToolHandler()->setEraserType(eraser);
        gesture({{130, 140}, {130, 150}, {130, 160}});
    };
    struct Row {
        const char* name;
        std::function<void()> run;
        /// "selected before undo > after it, selected before redo > after it"
        const char* outcome;
    };
    const std::vector<Row> rows = {
            {"change a text", [&] { type("x"); }, "n > T, T > n"},
            {"change a text, with others selected", [&] { type("x"); }, "dne > dTe, dTe > dne"},
            {"change a link", [&] { editLink(85, 310); }, "n > L, L > n"},
            {"change a formula", [&] { LatexControllerTestPeer::replace(control.get(), page, find('F')); },
             "n > F, F > n"},
            {"change a label in place",
             [&] {
                 ASSERT_TRUE(view->startShapeLabel(find('R')->getElementId(), 360, 240));
                 TextEditorTestPeer::commitString(view->getTextEditor(), "label");
                 view->endText();
             },
             "R > R, R > R"},
            {"erase whole", [&] { erase(ERASER_TYPE_DELETE_STROKE); }, "cT > cT, cdT > cT"},
            {"cut with the eraser", [&] { erase(ERASER_TYPE_DEFAULT); }, "cnnT > cT, cdT > cT"},
            {"delete",
             [&] {
                 select("d");
                 control->deleteSelection();
             },
             "cT > cT, cdT > cT"},
            {"paste", [&] { copyAndPaste("dR"); }, "cnn > c, c > c"},
            {"to the top layer",
             [&] {
                 select("dRe");
                 control->moveSelectionToLayer(2);
             },
             "dRe > -, dRe > -"},
            {"merge the layer down", [&] { layers()->mergeCurrentLayerDown(); }, "acd > -, cd > -"},
            {"duplicate the layer", [&] { layers()->copyCurrentLayer(); }, "nnnnnnnn > -, gh > -"},
    };
    for (const auto& [name, run, outcome]: rows) {
        SCOPED_TRACE(name);
        prepare();
        run();
        pump();
        // As the table says, the part before each ">"
        const std::string said = outcome;
        const auto wantedBefore = [&](size_t from) { return said.substr(from, said.find(" > ", from) - from); };
        const auto play = [&](const std::string& wanted, void (*step)(Control*)) {
            select(wanted);
            const std::string before = selected();
            step(control.get());
            pump();
            return before + " > " + selected();
        };
        const std::string undone = play(wantedBefore(0), UndoRedoController::undo);
        const std::string redone = play(wantedBefore(said.find(", ") + 2), UndoRedoController::redo);
        EXPECT_EQ(undone + ", " + redone, said);
    }
}

// The popover of the link tool stays open when the link is deleted. It used to look at the link when it was clicked
TEST_F(EditCommandsGtk, thePopoverOfALinkOutlivesTheLink) {
    prepare();
    const PageId second = control->getDocument()->getPage(1)->getId();
    edit([&] { page->findElement(find('L')->getElementId()).element->setLink(std::make_shared<PageTarget>(second)); });
    LinkHandler handler(xournal);
    const auto overlay = handler.createView(view, control->getSettings());
    handler.select(page, 85, 310, false, view);

    select("L");
    control->deleteSelection();
    control->clearSelectionEndText();
    control->getUndoRedoHandler()->clearContents();  // no undo step keeps the link
    pump();

    GtkWidget* label = nullptr;
    const std::function<void(GtkWidget*)> look = [&](GtkWidget* w) {
        if (GTK_IS_LABEL(w) && gtk_label_get_use_markup(GTK_LABEL(w)) &&
            std::string(gtk_label_get_label(GTK_LABEL(w))).find("Double click to edit") != std::string::npos) {
            label = w;
        }
        for (GtkWidget* c = gtk_widget_get_first_child(w); c; c = gtk_widget_get_next_sibling(c)) {
            look(c);
        }
    };
    look(xournal->getWidget());
    ASSERT_NE(label, nullptr);
    ASSERT_EQ(control->getCurrentPageNo(), 0U);
    gboolean handled = false;
    g_signal_emit_by_name(label, "activate-link", "", &handled);
    EXPECT_TRUE(handled);
    EXPECT_EQ(xoj::test::toastTexts(window->getToastOverlay()), (std::vector<std::string>{"Page 2", "Back"}));
}

// See Ids.h. What a script holds is found again exactly where this says
TEST_F(EditCommandsGtk, whichIdStays) {
    std::map<PageId, char> pages;
    std::map<LayerId, char> layerNames;
    std::map<ElementId, char> elements;
    // Pages P and Q, layers A to D, elements as in prepare(). + is what was not there before
    const auto nameOfId = [](const auto& known, auto id) {
        const auto it = known.find(id);
        return it == known.end() ? '+' : it->second;
    };
    std::vector<uint64_t> raw;  // those of the new ones too
    const auto describe = [&](const Document& doc) {
        std::string out;
        raw.clear();
        std::set<uint64_t> seenPages, seenLayers, seenElements;
        const auto note = [&](std::set<uint64_t>& seen, auto id) {
            EXPECT_NE(static_cast<uint64_t>(id), 0U);
            EXPECT_TRUE(seen.insert(static_cast<uint64_t>(id)).second) << "twice in the document";
            raw.push_back(static_cast<uint64_t>(id));
        };
        for (size_t i = 0; i < doc.getPageCount(); ++i) {
            const auto p = doc.getPage(i);
            note(seenPages, p->getId());
            out += (i ? " " : "") + std::string(1, nameOfId(pages, p->getId())) + "(";
            const char* gap = "";
            for (const Layer* l: p->getLayersView()) {
                note(seenLayers, l->getId());
                out += gap + std::string(1, nameOfId(layerNames, l->getId())) + ":";
                gap = " ";
                for (const Element* e: l->getElementsView()) {
                    note(seenElements, e->getElementId());
                    out += nameOfId(elements, e->getElementId());
                }
            }
            out += ")";
        }
        return out;
    };
    const auto now = [&] { return describe(*control->getDocument()); };

    struct Row {
        const char* name;
        std::function<void()> run;
        const char* outcome;
    };
    constexpr const char* SAME = "P(A:ab B:cdTRWLFe C:gh) Q(D:)";
    const auto erase = [this](EraserType eraser) {
        choose(TOOL_ERASER);
        control->getToolHandler()->setEraserType(eraser);
        gesture({{130, 140}, {130, 150}, {130, 160}});
    };
    const std::vector<Row> rows = {
            {"copy", [&] { select("dR"), copyToString(); }, SAME},
            {"paste", [&] { copyAndPaste("dR"); }, "P(A:ab B:cdTRWLFe++ C:gh) Q(D:)"},
            {"duplicate", [&] { select("dR")->copySelection(); }, "P(A:ab B:c+d+TRWLFe C:gh) Q(D:)"},
            {"delete", [&] { select("dR"), control->deleteSelection(); }, "P(A:ab B:cTWLFe C:gh) Q(D:)"},
            {"move", [&] { select("dR")->moveSelection(10, 20, true); }, SAME},
            {"colour", [&] { select("dR"), control->getToolHandler()->setColor(Color(0xffff0000U), true); }, SAME},
            {"arrange", [&] { select("dR"), control->reorderSelection(EditSelection::OrderChange::SendToBack); },
             "P(A:ab B:dRcTWLFe C:gh) Q(D:)"},
            {"vertical space", [&] { choose(TOOL_VERTICAL_SPACE), gesture({{50, 140}, {50, 190}}); }, SAME},
            {"erase whole", [&] { erase(ERASER_TYPE_DELETE_STROKE); }, "P(A:ab B:cTRWLFe C:gh) Q(D:)"},
            {"cut with the eraser", [&] { erase(ERASER_TYPE_DEFAULT); }, "P(A:ab B:c++TRWLFe C:gh) Q(D:)"},
            {"to another layer", [&] { select("dR"), control->moveSelectionToLayer(2); },
             "P(A:ab B:cTWLFe C:gdhR) Q(D:)"},
            {"to another page", [&] { select("dT"), dragToOtherPage(); }, "P(A:ab B:cRWLFe C:gh) Q(D:dT)"},
            {"change a text", [&] { write(310, 110, [](auto* e) { TextEditorTestPeer::commitString(e, "x"); }); },
             SAME},
            {"change a text, written back in between",
             [&] {
                 write(310, 110, [](auto* e) {
                     TextEditorTestPeer::commitString(e, "x");
                     e->commit();
                     TextEditorTestPeer::commitString(e, "y");
                 });
             },
             SAME},
            {"empty a text",
             [&] { write(310, 110, [](auto* e) { gtk_text_buffer_set_text(TextEditorTestPeer::buffer(e), "", -1); }); },
             "P(A:ab B:cdRWLFe C:gh) Q(D:)"},
            {"change a label",
             [&] {
                 ASSERT_TRUE(view->startShapeLabel(find('R')->getElementId(), 360, 240));
                 TextEditorTestPeer::commitString(view->getTextEditor(), "label");
                 view->endText();
             },
             SAME},
            {"change a link", [&] { editLink(85, 310); }, SAME},
            {"change a formula", [&] { LatexControllerTestPeer::replace(control.get(), page, find('F')); }, SAME},
            {"a text becomes a formula", [&] { LatexControllerTestPeer::replace(control.get(), page, find('T')); },
             SAME},
            {"new layer", [&] { layers()->addNewLayer(false); }, "P(A:ab B:cdTRWLFe +: C:gh) Q(D:)"},
            {"duplicate the layer", [&] { layers()->copyCurrentLayer(); }, "P(A:ab B:cdTRWLFe +:++++++++ C:gh) Q(D:)"},
            {"move the layer", [&] { layers()->moveCurrentLayer(true); }, "P(A:ab C:gh B:cdTRWLFe) Q(D:)"},
            {"rename the layer", [&] { layers()->renameLayer(2, "other"); }, SAME},
            {"merge the layer down", [&] { layers()->mergeCurrentLayerDown(); }, "P(A:abcdTRWLFe C:gh) Q(D:)"},
            {"delete the layer", [&] { layers()->deleteCurrentLayer(); }, "P(A:ab C:gh) Q(D:)"},
            {"duplicate the page", [&] { control->getPageController().duplicatePages({0}); },
             "P(A:ab B:cdTRWLFe C:gh) +(+:++ +:++++++++ +:++) Q(D:)"},
            {"move the page", [&] { control->getPageController().movePagesTowardsEnd({0}); },
             "Q(D:) P(A:ab B:cdTRWLFe C:gh)"},
            {"delete the page", [&] { control->getPageController().deletePages({0}); }, "Q(D:)"},
            {"turn the page", [&] { control->getPageController().rotatePages({0}, 90); }, SAME},
    };
    for (const auto& [name, run, outcome]: rows) {
        SCOPED_TRACE(name);
        prepare();
        pages = {{control->getDocument()->getPage(0)->getId(), 'P'},
                 {control->getDocument()->getPage(1)->getId(), 'Q'}};
        layerNames.clear();
        elements.clear();
        char next = 'A';
        for (size_t i = 0; i < 2; ++i) {
            for (const Layer* l: control->getDocument()->getPage(i)->getLayersView()) {
                layerNames[l->getId()] = next++;
            }
        }
        for (const auto& [e, n]: names) {
            elements[e->getElementId()] = n;
        }
        ASSERT_EQ(now(), SAME);

        run();
        pump();
        EXPECT_EQ(now(), outcome);
        const auto after = raw;
        auto* history = control->getUndoRedoHandler();
        size_t steps = 0;
        for (; history->canUndo(); ++steps) {
            UndoRedoController::undo(control.get());
        }
        pump();
        EXPECT_EQ(now(), SAME) << "undone";
        for (; steps > 0; --steps) {
            UndoRedoController::redo(control.get());
        }
        pump();
        EXPECT_EQ(now(), outcome) << "redone";
        EXPECT_EQ(raw, after) << "redone: the new ones have the ids they had";
    }

    SCOPED_TRACE("what a save or an export works on");
    control->clearSelectionEndText();
    const std::string shown = now();
    EXPECT_EQ(describe(*control->getDocument()->copyForOutput()), shown);

    SCOPED_TRACE("a file which is saved and opened again");
    const fs::path file = fs::path(g_get_tmp_dir()) / ("xoj-ids-" + std::to_string(getpid()) + ".xopp");
    {
        std::shared_lock lock(*control->getDocument());
        SaveHandler handler;
        handler.prepareSave(control->getDocument(), file);
        handler.saveTo(file);
    }
    const auto loaded = LoadHandler{}.loadDocument(file);
    fs::remove(file);
    ASSERT_TRUE(loaded);
    std::string allNew = shown;
    std::replace_if(
            allNew.begin(), allNew.end(), [](char c) { return std::string("() :").find(c) == std::string::npos; }, '+');
    EXPECT_EQ(describe(*loaded), allNew);
}

// The Undo menu would name something which cannot be seen
TEST_F(EditCommandsGtk, whatChangesNothingAddsNoStep) {
    using Order = EditSelection::OrderChange;
    const std::vector<std::pair<const char*, std::function<void()>>> ways = {
            {"to the front, which are there", [this] { select("Fe"), control->reorderSelection(Order::BringToFront); }},
            {"forward, on top already", [this] { select("Fe"), control->reorderSelection(Order::BringForward); }},
            {"backward, at the bottom already",
             [this] { select("cd"), control->reorderSelection(Order::SendBackward); }},
            {"to the back, which are there", [this] { select("cd"), control->reorderSelection(Order::SendToBack); }},
            {"to the layer they are on", [this] { select("dR"), control->moveSelectionToLayer(1); }},
    };
    for (const auto& [name, run]: ways) {
        SCOPED_TRACE(name);
        prepare();
        const std::string before = state();
        run();
        const std::string chosen = selected();
        pump();
        EXPECT_EQ(state(), before);
        EXPECT_FALSE(control->getUndoRedoHandler()->canUndo()) << control->getUndoRedoHandler()->undoDescription();
        EXPECT_EQ(selected(), chosen);
        EXPECT_EQ(chosen.size(), 2U) << "the selection stays";
        EXPECT_EQ(layerInUse(), "2");
    }

    SCOPED_TRACE("the only layer, which is empty");
    prepare();
    for (int i = 0; i < 3; ++i) {
        layers()->deleteCurrentLayer();
    }
    control->getUndoRedoHandler()->clearContents();
    const std::string before = state();
    layers()->deleteCurrentLayer();
    EXPECT_EQ(state(), before);
    EXPECT_FALSE(control->getUndoRedoHandler()->canUndo());
    // Its name would be gone
    layers()->renameLayer(1, "Notes");
    layers()->deleteCurrentLayer();
    EXPECT_EQ(control->getUndoRedoHandler()->undoDescription(), "Undo: Delete layer");
    UndoRedoController::undo(control.get());
    EXPECT_EQ(layers()->getCurrentLayerName(), "Notes");
}

}  // namespace
