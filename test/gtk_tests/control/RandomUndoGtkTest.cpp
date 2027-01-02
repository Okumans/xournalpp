/*
 * Xournal++
 *
 * Random editing in the window, from fixed seeds. After every operation its undo and redo are compared with the saved
 * document, and at the end of a sequence everything is undone and redone. A failing sequence is shortened and printed
 * with its seed. A second test does the same with the selection left open from one operation to the next. A third edits
 * while one export after the other reads its copy of the document: each has to be as the document was when it began.
 *
 * A new operation is one entry in OPERATIONS.
 *
 * For a longer run set XOJ_RANDOM_UNDO_SEQUENCES (and, if wanted, XOJ_RANDOM_UNDO_FIRST_SEED). To compare two versions
 * of the program, set XOJ_RANDOM_UNDO_TRACE to a file: it gets a checksum of the document after each operation.
 * Compare a sequence only up to its first "image" or "formula", where the place and the time come in, and run both from
 * the same folder, as the program finds its fonts from there.
 *
 * @license GNU GPLv2 or later
 */

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <map>
#include <memory>
#include <numbers>
#include <optional>
#include <random>
#include <shared_mutex>
#include <span>
#include <stdexcept>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "../LatexControllerTestPeer.h"
#include "../TextEditorTestPeer.h"
#include "control/ClipboardController.h"
#include "control/PageBackgroundChangeController.h"
#include "control/ScrollHandler.h"
#include "control/ToolHandler.h"
#include "control/UndoRedoController.h"
#include "control/edit/DocumentEditor.h"
#include "control/exportformat/ExportFormatRegistry.h"
#include "control/exportformat/ExportRunner.h"
#include "control/files/Autosave.h"
#include "control/files/DocumentOpener.h"
#include "control/files/DocumentSaver.h"
#include "control/jobs/AutosaveJob.h"
#include "control/jobs/ExportParameters.h"
#include "control/jobs/ProgressListener.h"
#include "control/layer/LayerController.h"
#include "control/pages/PageController.h"
#include "control/stylebar/StyleBarController.h"
#include "control/tools/EditSelection.h"
#include "control/tools/TextEditor.h"
#include "control/toolstyle/StyleController.h"  // for StyleController
#include "control/xojfile/SaveHandler.h"
#include "model/BackgroundImage.h"
#include "model/Link.h"
#include "model/LinkTarget.h"
#include "model/PageBackground.h"
#include "model/PageTransform.h"
#include "model/PaperSize.h"
#include "model/Shape.h"
#include "model/Text.h"
#include "undo/ElementSteps.h"
#include "undo/UndoRedoHandler.h"
#include "util/Registration.h"
#include "util/serializing/BinObjectEncoding.h"
#include "util/serializing/ObjectInputStream.h"
#include "util/serializing/ObjectOutputStream.h"

#include "DocumentContent.h"
#include "DocumentEdit.h"
#include "ExportStart.h"
#include "GatedExport.h"
#include "ToolFixture.h"
#include "WaitFor.h"
#include "config.h"

namespace {

/// The same numbers on every platform: the distributions of <random> are not
class Random {
public:
    explicit Random(uint32_t seed): generator(seed) {}
    uint32_t next() { return static_cast<uint32_t>(generator()); }
    int below(int n) { return static_cast<int>(next() % static_cast<uint32_t>(n)); }
    size_t index(size_t n) { return next() % n; }
    bool coin() { return below(2) == 0; }
    double between(double from, double to) { return from + (to - from) * (next() % 10000) / 10000.0; }

private:
    std::mt19937 generator;
};

/// The window with its document, and what the operations share
class Editor: public ToolFixture {
public:
    PageRef page() const { return control->getCurrentPage(); }
    XojPageView* pageView() const { return xournal->getViewFor(control->getCurrentPageNo()); }
    double zoom() const { return control->getZoomControl()->getZoom(); }
    size_t pageCount() const { return control->getDocument()->getPageCount(); }

    /// A new document of two pages at 100 %, on the second: there is a page to cross over to in either direction of
    /// what is above the edge
    void startAfresh() {
        control->clearSelectionEndText();
        pump();
        control->getDocumentOpener().openFileWithoutSavingTheCurrentDocument({}, false, -1, [](bool) {});
        pump();
        control->getZoomControl()->setZoom(1.0);
        control->getPageBackgroundChangeController()->insertNewPage(1);
        pump();
        showPage(1);
        control->getUndoRedoHandler()->clearContents();
    }

    void settle() {
        control->clearSelectionEndText();
        pump();
    }

    void showPage(size_t n) {
        control->getScrollHandler()->scrollToPage(n);
        pump();
        control->firePageSelected(n);
        pump();
    }

    /// The layer in use can be drawn on
    bool canDraw() const {
        const PageRef p = page();
        return p && p->getSelectedLayerId() > 0 && p->isLayerVisible(p->getSelectedLayerId());
    }

    std::vector<const Element*> elements() const {
        std::vector<const Element*> out;
        for (const Element* e: page()->getSelectedLayer()->getElementsView()) {
            out.push_back(e);
        }
        return out;
    }

    const Element* anyElement(Random& r) const {
        const auto all = elements();
        return all.empty() ? nullptr : all[r.index(all.size())];
    }

    const Element* anyOfType(Random& r, ElementType type) const {
        std::vector<const Element*> found;
        for (const Element* e: elements()) {
            if (e->getType() == type) {
                found.push_back(e);
            }
        }
        return found.empty() ? nullptr : found[r.index(found.size())];
    }

    /// A place on the current page
    std::pair<double, double> anyPoint(Random& r) const {
        const double x = r.between(40, std::min(page()->getWidth(), 500.0));
        const double y = r.between(40, std::min(page()->getHeight(), 500.0));
        return {x, y};
    }

    /// Press, move through the points, release. In page coordinates
    void gesture(const std::vector<std::pair<double, double>>& points) {
        XojPageView* v = pageView();
        auto at = [&](const std::pair<double, double>& p) { return pos(p.first * zoom(), p.second * zoom()); };
        v->onButtonPressEvent(at(points.front()));
        for (size_t i = 1; i < points.size(); ++i) {
            v->onMotionNotifyEvent(at(points[i]));
        }
        v->onButtonReleaseEvent(at(points.back()));
        pump();
    }

    /// What Edit > Copy puts into the clipboard
    std::string copyToString() {
        ObjectOutputStream out(new BinObjectEncoding());
        out.writeString(PROJECT_STRING);
        xournal->getSelection()->serialize(out);
        GString* data = out.stealData();
        std::string result(data->str, data->len);
        g_string_free(data, true);
        return result;
    }

    void paste(const std::string& data) {
        control->clearSelectionEndText();
        ObjectInputStream in;
        in.read(data.data(), data.size());
        control->getClipboardController().clipboardPasteXournal(in);
        pump();
    }

    void undo() {
        letGo();
        UndoRedoController::undo(control.get());
        letGo();
    }
    void redo() {
        letGo();
        UndoRedoController::redo(control.get());
        letGo();
    }

    /// Ends the selection between two operations, unless it is to stay open
    void letGo() {
        if (keepsSelection) {
            pump();
        } else {
            settle();
        }
    }
    bool keepsSelection = false;

    /// The ids of the pages, the layers and the elements, in their order. Counts those which are there twice
    std::vector<uint64_t> ids(size_t* twice = nullptr) const {
        std::vector<uint64_t> all;
        std::unordered_set<PageId> pages;
        std::unordered_set<LayerId> layers;
        std::unordered_set<ElementId> elements;
        size_t repeated = 0;
        const auto note = [&](auto& seen, auto id) {
            repeated += seen.insert(id).second ? 0 : 1;
            all.push_back(static_cast<uint64_t>(id));
        };
        std::shared_lock lock(*control->getDocument());
        for (size_t i = 0; i < pageCount(); ++i) {
            const PageRef p = control->getDocument()->getPage(i);
            note(pages, p->getId());
            for (const Layer* l: p->getLayersView()) {
                note(layers, l->getId());
                for (const Element* e: l->getElementsView()) {
                    note(elements, e->getElementId());
                }
            }
        }
        if (twice) {
            *twice = repeated;
        }
        return all;
    }

    /// The document as it would be saved, without what a save adds by itself
    std::string serialise() const { return xoj::test::serialise(*control->getDocument()); }
};

struct Operation {
    const char* name;
    int weight;  ///< how often it is picked, relative to the others
    bool adds;   ///< puts something on the page: a sequence starts with some of these
    bool input;  ///< through the canvas with a tool: the press ends a selection which was left open
    /// Does it, and says what exactly it did. Nothing if it does not apply to the document as it is
    std::optional<std::string> (*apply)(Editor&, Random&);
};

using Done = std::optional<std::string>;

Done pen(Editor& ed, Random& r) {
    if (!ed.canDraw()) {
        return {};
    }
    ed.choose(TOOL_PEN);
    ed.control->getToolHandler()->setDrawingType(DRAWING_TYPE_DEFAULT);
    const auto a = ed.anyPoint(r);
    const auto b = ed.anyPoint(r);
    auto c = ed.anyPoint(r);
    const bool over = r.below(4) == 0;  // out over the top edge of the page
    if (over) {
        c.second = -r.between(20, 60);
    }
    ed.gesture({a, b, c});
    return over ? "over the edge" : "";
}

Done shape(Editor& ed, Random& r) {
    if (!ed.canDraw()) {
        return {};
    }
    ed.choose(TOOL_SHAPE);
    const auto kind = static_cast<ShapeToolKind>(r.below(6));
    ed.control->getToolHandler()->setShapeKind(kind);
    const auto a = ed.anyPoint(r);
    const auto b = ed.anyPoint(r);
    ed.gesture({a, {(a.first + b.first) / 2, (a.second + b.second) / 2}, b});
    return "kind " + std::to_string(static_cast<int>(kind));
}

Done boundArrow(Editor& ed, Random& r) {
    if (!ed.canDraw()) {
        return {};
    }
    std::vector<const Element*> closed;
    for (const Element* e: ed.elements()) {
        if (e->getType() == ELEMENT_SHAPE && static_cast<const Shape*>(e)->isClosed()) {
            closed.push_back(e);
        }
    }
    if (closed.empty()) {
        return {};
    }
    auto centre = [](const Element* e) {
        const auto box = e->getBoundingBox();
        return std::pair<double, double>{box.x + box.width / 2, box.y + box.height / 2};
    };
    const auto a = centre(closed[r.index(closed.size())]);
    auto b = ed.anyPoint(r);
    if (closed.size() > 1 && r.coin()) {
        b = centre(closed[r.index(closed.size())]);
    }
    ed.choose(TOOL_SHAPE);
    ed.control->getToolHandler()->setShapeKind(ShapeToolKind::Arrow);
    ed.gesture({a, b, b});
    return "";
}

Done newText(Editor& ed, Random& r) {
    if (!ed.canDraw()) {
        return {};
    }
    ed.choose(TOOL_TEXT);
    const auto at = ed.anyPoint(r);
    const bool two = r.coin();
    ed.pageView()->startText(at.first, at.second);
    if (TextEditor* editor = ed.pageView()->getTextEditor()) {
        TextEditorTestPeer::commitString(editor, two ? "two\nlines" : "hello world");
    }
    ed.pageView()->endText();
    ed.pump();
    return "";
}

Done editText(Editor& ed, Random& r) {
    const Element* text = ed.canDraw() ? ed.anyOfType(r, ELEMENT_TEXT) : nullptr;
    if (!text) {
        return {};
    }
    ed.choose(TOOL_TEXT);
    const auto box = text->getBoundingBox();
    ed.pageView()->startText(box.x + box.width / 2, box.y + box.height / 2);
    TextEditor* editor = ed.pageView()->getTextEditor();
    if (!editor) {
        return {};
    }
    const int how = r.below(3);
    if (how == 0) {
        TextEditorTestPeer::moveCursorToEnd(editor);
        TextEditorTestPeer::commitString(editor, " x");
    } else if (how == 1) {
        editor->setAlignment(TextAlignment::CENTER);
    } else {
        editor->setFont(XojFont("Sans", 30));
    }
    ed.pageView()->endText();
    ed.pump();
    return std::array{"typed", "centred", "font"}[how];
}

Done shapeLabel(Editor& ed, Random& r) {
    const Element* element = ed.canDraw() ? ed.anyOfType(r, ELEMENT_SHAPE) : nullptr;
    if (!element) {
        return {};
    }
    const auto box = element->getBoundingBox();
    ed.choose(TOOL_TEXT);
    ed.pageView()->startShapeLabel(element->getElementId(), box.x + box.width / 2, box.y + box.height / 2);
    const bool empty = r.below(4) == 0;
    if (TextEditor* editor = ed.pageView()->getTextEditor()) {
        if (empty) {
            gtk_text_buffer_set_text(TextEditorTestPeer::buffer(editor), "", -1);
        } else {
            TextEditorTestPeer::commitString(editor, "lbl");
        }
    }
    ed.pageView()->endText();
    ed.pump();
    return empty ? "emptied" : "";
}

Done image(Editor& ed, Random& r) {
    if (!ed.canDraw()) {
        return {};
    }
    const int width = 30 + r.below(30);
    const int height = 20 + r.below(30);
    GdkPixbuf* pixbuf = gdk_pixbuf_new(GDK_COLORSPACE_RGB, true, 8, width, height);
    gdk_pixbuf_fill(pixbuf, 0x336699ff);
    ed.control->getClipboardController().clipboardPasteImage(pixbuf);
    g_object_unref(pixbuf);
    ed.pump();
    return "";
}

Done formula(Editor& ed, Random& r) {
    if (!ed.canDraw()) {
        return {};
    }
    const auto at = ed.anyPoint(r);
    LatexControllerTestPeer::insert(ed.control.get(), ed.page(), at.first, at.second);
    ed.pump();
    return "";
}

Done linkElement(Editor& ed, Random& r) {
    if (!ed.canDraw()) {
        return {};
    }
    const auto at = ed.anyPoint(r);
    auto link = std::make_unique<Link>();
    link->setText("a link");
    link->setLink(std::make_shared<UrlTarget>("https://example.invalid/"));
    link->setFont(XojFont("Sans", 20));
    link->move(at.first, at.second);
    const PageRef page = ed.page();
    xoj::undo::insertAsStep(*ed.control->getDocument(), *ed.control->getUndoRedoHandler(), page,
                            *page->getSelectedLayer(), std::move(link));
    page->firePageChanged();
    return "";
}

/// Selects in one of the ways there are
Done select(Editor& ed, Random& r) {
    if (!ed.canDraw() || ed.elements().empty()) {
        return {};
    }
    const PageRef page = ed.page();
    const auto box = ed.anyElement(r)->getBoundingBox();
    const std::pair<double, double> corners[] = {{box.x - 3, box.y - 3},
                                                 {box.x + box.width + 3, box.y - 3},
                                                 {box.x + box.width + 3, box.y + box.height + 3},
                                                 {box.x - 3, box.y + box.height + 3}};
    const int how = r.below(4);
    if (how == 0) {
        ed.control->selectAllOnPage();
    } else if (how == 1) {
        ed.choose(TOOL_SELECT_RECT);
        ed.gesture({{1, 1}, {page->getWidth() - 1, page->getHeight() - 1}});
    } else if (how == 2) {
        ed.choose(TOOL_SELECT_RECT);
        ed.gesture({corners[0], corners[2]});
    } else {
        ed.choose(TOOL_SELECT_REGION);
        ed.gesture({corners[0], corners[1], corners[2], corners[3], corners[0]});
    }
    if (!ed.xournal->getSelection()) {
        return {};
    }
    return std::array{"all", "rectangle", "one", "lasso"}[how];
}

/// Changes the selection in one of the ways there are
Done changeSelection(Editor& ed, Random& r) {
    EditSelection* s = ed.xournal->getSelection();
    if (!s) {
        return {};
    }
    const PageRef page = s->getView()->getPage();
    const auto rect = s->getRect();
    const double z = ed.zoom();
    std::string what;
    auto drag = [s](CursorSelectionType type, double x, double y, double dx, double dy) {
        s->mouseDown(type, x, y);
        s->mouseMove(x + dx, y + dy, false, false, false);
        s->mouseUp();
    };
    switch (r.below(16)) {
        case 0: {
            const double dx = r.between(-80, 80);
            const double dy = r.between(-80, 80);
            drag(CURSOR_SELECTION_MOVE, (rect.x + rect.width / 2) * z, (rect.y + rect.height / 2) * z, dx, dy);
            what = "move";
            break;
        }
        case 1: {
            const auto type = r.coin() ? CURSOR_SELECTION_BOTTOM_RIGHT : CURSOR_SELECTION_RIGHT;
            const double dx = r.between(-30, 90);
            const double dy = r.between(-30, 90);
            drag(type, (rect.x + rect.width) * z, (rect.y + rect.height) * z, dx, dy);
            what = "scale";
            break;
        }
        case 2: {
            const double dx = r.between(-40, 40);
            const double dy = r.between(10, 90);
            drag(CURSOR_SELECTION_ROTATE, (rect.x + rect.width) * z + 20, (rect.y + rect.height / 2) * z, dx, dy);
            what = "rotate";
            break;
        }
        case 3:
            ed.paste(ed.copyToString());
            what = "copy and paste";
            break;
        case 4: {
            const std::string data = ed.copyToString();
            ed.control->deleteSelection();
            ed.settle();
            ed.showPage(r.index(ed.pageCount()));
            what = "cut";
            if (ed.canDraw()) {
                ed.paste(data);
                what = "cut and paste on a page";
            }
            break;
        }
        case 5:
            s->copySelection();
            what = "duplicate";
            break;
        case 6:
            ed.control->getToolHandler()->setColor(Color(0xff000000U | (r.next() & 0xffffffU)), true);
            what = "colour";
            break;
        case 7:
            ed.control->getStyleController().setToolSize(static_cast<ToolSize>(r.below(5)));
            what = "size";
            break;
        case 8:
            ed.control->getStyleController().setFill(r.coin());
            what = "fill";
            break;
        case 9:
            ed.control->getStyleController().setLineStyle(r.coin() ? "dash" : "plain");
            what = "line style";
            break;
        case 10:
            ed.control->reorderSelection(EditSelection::allChanges[r.below(4)]);
            what = "arrange";
            break;
        case 11:
            ed.control->moveSelectionToLayer(r.index(page->getLayerCount()));
            what = "to layer";
            break;
        case 12:
            ed.control->deleteSelection();
            what = "delete";
            break;
        case 13:
            s->setLink(r.coin() ? std::make_shared<UrlTarget>("https://example.invalid/") : nullptr);
            what = "set link";
            break;
        case 14: {
            xoj::stylebar::StyleEdit edit;
            switch (r.below(5)) {
                case 0:
                    edit.width = r.between(0.5, 9);
                    break;
                case 1:
                    edit.fill = std::optional<Color>(Color(0x80ff0000U));
                    break;
                case 2:
                    edit.color = Color(0xff00ff00U);
                    break;
                case 3:
                    edit.strokeFill = r.coin();
                    break;
                default:
                    edit.fillAlpha = static_cast<uint8_t>(r.below(256));
                    break;
            }
            ed.control->getStyleBarController()->apply(edit);
            what = "style bar";
            break;
        }
        default:
            ed.control->getStyleController().fontChanged(XojFont("Serif", 10 + r.below(20)));
            what = "font";
            break;
    }
    ed.pump();
    return what;
}

/// Selects something, changes it and lets it go
Done selection(Editor& ed, Random& r) {
    const Done how = select(ed, r);
    const Done what = how ? changeSelection(ed, r) : Done{};
    ed.settle();
    return what ? Done(*how + ": " + *what) : Done{};
}

Done letGo(Editor& ed, Random&) {
    if (!ed.xournal->getSelection()) {
        return {};
    }
    ed.settle();
    return "";
}

/// Adds what a rectangle with Shift is drawn around
Done addToSelection(Editor& ed, Random& r) {
    if (!ed.xournal->getSelection() || !ed.canDraw() || ed.xournal->getSelection()->getView() != ed.pageView()) {
        return {};
    }
    ed.choose(TOOL_SELECT_RECT);
    const auto a = ed.anyPoint(r);
    const auto b = ed.anyPoint(r);
    XojPageView* v = ed.pageView();
    const double z = ed.zoom();
    v->onButtonPressEvent(ed.pos(a.first * z, a.second * z, GDK_SHIFT_MASK));
    v->onMotionNotifyEvent(ed.pos(b.first * z, b.second * z, GDK_SHIFT_MASK));
    v->onButtonReleaseEvent(ed.pos(b.first * z, b.second * z, GDK_SHIFT_MASK));
    ed.pump();
    return "";
}

/// Drags the selection to another page, or only over it and back
Done dragSelectionAcross(Editor& ed, Random& r) {
    EditSelection* s = ed.xournal->getSelection();
    if (!s || ed.pageCount() < 2) {
        return {};
    }
    XojPageView* from = s->getView();
    XojPageView* to = ed.xournal->getViewFor(r.index(ed.pageCount()));
    if (from == to || to->getPage()->getSelectedLayerId() == 0) {
        return {};
    }
    const double z = ed.zoom();
    const auto rect = s->getRect();
    const auto offset = to->getPixelPosition() - from->getPixelPosition();
    const double x = (rect.x + rect.width / 2) * z;
    const double y = (rect.y + rect.height / 2) * z;
    const bool back = r.below(3) == 0;
    s->mouseDown(CURSOR_SELECTION_MOVE, x, y);
    s->mouseMove(x + offset.x, y + offset.y, false, false, false);
    if (back && s->getView() == to) {
        s->mouseMove(x - offset.x + 9, y - offset.y + 9, false, false, false);
    }
    s->mouseUp();
    ed.pump();
    return back ? "and back" : "";
}


Done erase(Editor& ed, Random& r) {
    if (!ed.canDraw()) {
        return {};
    }
    ed.choose(TOOL_ERASER);
    const int type = r.below(3);
    ed.control->getToolHandler()->setEraserType(
            std::array{ERASER_TYPE_DEFAULT, ERASER_TYPE_DELETE_STROKE, ERASER_TYPE_WHITEOUT}[type]);
    // Wipes from one object to another, so that several go in one gesture
    auto centreOfOne = [&] {
        const Element* e = ed.anyElement(r);
        if (!e) {
            return ed.anyPoint(r);
        }
        const auto box = e->getBoundingBox();
        return std::pair<double, double>{box.x + box.width / 2, box.y + box.height / 2};
    };
    const auto from = centreOfOne();
    const auto to = centreOfOne();
    std::vector<std::pair<double, double>> points;
    for (int i = -5; i <= 45; ++i) {
        const double t = i / 40.0;
        points.emplace_back(from.first + (to.first - from.first) * t + i % 3,
                            from.second + (to.second - from.second) * t);
    }
    ed.gesture(points);
    return std::array{"cutting", "whole objects", "white out"}[type];
}

Done verticalSpace(Editor& ed, Random& r) {
    if (!ed.canDraw()) {
        return {};
    }
    ed.choose(TOOL_VERTICAL_SPACE);
    const auto a = ed.anyPoint(r);
    const double dy = r.between(-60, 90);
    ed.gesture({a, {a.first, a.second + dy}});
    return "";
}

/// Drags or removes a point of a line or an arrow
Done handle(Editor& ed, Random& r) {
    const Element* e = ed.canDraw() ? ed.anyOfType(r, ELEMENT_SHAPE) : nullptr;
    if (!e || static_cast<const Shape*>(e)->isClosed()) {
        return {};
    }
    const auto points = static_cast<const Shape*>(e)->getPoints();
    const double z = ed.zoom();
    ed.choose(TOOL_SELECT_OBJECT);
    const xoj::util::Point<double> middle((points[0].x + points[1].x) / 2, (points[0].y + points[1].y) / 2);
    const size_t i = r.index(points.size());
    const int how = r.below(3);
    ed.gesture({{points[0].x, points[0].y}});
    EditSelection* s = ed.xournal->getSelection();
    if (!s) {
        return {};
    }
    const auto at = how == 1 ? middle : points[i];
    const auto type = s->getSelectionTypeForPos(at.x * z, at.y * z, z);
    if (how == 2) {
        if (!s->removeHandleAt(at.x * z, at.y * z)) {
            return {};
        }
    } else {
        s->mouseDown(type, at.x * z, at.y * z);
        const auto to = ed.anyPoint(r);
        s->mouseMove(to.first * z, to.second * z, false, false, false);
        s->mouseUp();
    }
    ed.pump();
    ed.settle();
    return std::array{"drag an end", "drag the middle", "remove a point"}[how];
}

/// Drags everything to the neighbouring page
Done dragAcross(Editor& ed, Random&) {
    if (!ed.canDraw() || ed.elements().empty() || ed.pageCount() < 2) {
        return {};
    }
    const size_t here = ed.control->getCurrentPageNo();
    const size_t there = here == 0 ? 1 : here - 1;
    ed.control->selectAllOnPage();
    EditSelection* s = ed.xournal->getSelection();
    if (!s) {
        return {};
    }
    const double z = ed.zoom();
    const auto rect = s->getRect();
    const auto offset =
            ed.xournal->getViewFor(there)->getPixelPosition() - ed.xournal->getViewFor(here)->getPixelPosition();
    const double x = (rect.x + rect.width / 2) * z;
    const double y = (rect.y + rect.height / 2) * z;
    s->mouseDown(CURSOR_SELECTION_MOVE, x, y);
    s->mouseMove(x, y + offset.y, false, false, false);
    s->mouseUp();
    ed.pump();
    ed.settle();
    ed.showPage(here);
    return "";
}

Done nudge(Editor& ed, Random& r) {
    if (!ed.canDraw() || ed.elements().empty()) {
        return {};
    }
    ed.control->selectAllOnPage();
    EditSelection* s = ed.xournal->getSelection();
    if (!s) {
        return {};
    }
    const double dx = r.between(-40, 40);
    const double dy = r.between(-40, 40);
    s->moveSelection(dx, dy, true);
    ed.pump();
    ed.settle();
    return "";
}

Done newPage(Editor& ed, Random& r) {
    if (ed.pageCount() > 5) {
        return {};
    }
    ed.control->getPageBackgroundChangeController()->insertNewPage(r.index(ed.pageCount() + 1));
    ed.pump();
    return "";
}

Done duplicatePage(Editor& ed, Random&) {
    if (ed.pageCount() > 5) {
        return {};
    }
    ed.control->getPageController().duplicatePages(ed.control->getPageController().selectedPages());
    ed.pump();
    return "";
}

Done movePage(Editor& ed, Random& r) {
    const bool up = r.coin();
    up ? ed.control->getPageController().movePagesTowardsBeginning(ed.control->getPageController().selectedPages()) :
         ed.control->getPageController().movePagesTowardsEnd(ed.control->getPageController().selectedPages());
    ed.pump();
    return up ? "up" : "down";
}

Done deletePage(Editor& ed, Random&) {
    if (ed.pageCount() < 2) {
        return {};
    }
    ed.control->getPageController().deletePages(ed.control->getPageController().selectedPages());
    ed.pump();
    return "";
}

Done rotatePage(Editor& ed, Random& r) {
    const int degrees = 90 * (1 + r.below(3));
    ed.control->getPageController().rotatePages({ed.control->getCurrentPageNo()}, degrees);
    ed.pump();
    return std::to_string(degrees);
}

Done resizePage(Editor& ed, Random& r) {
    xoj::PageChange change;
    const double width = r.between(300, 800);
    const double height = r.between(300, 900);
    change.size = xoj::PageSize(width, height);
    change.fit = r.coin() ? xoj::PageChange::Fit::SCALE : xoj::PageChange::Fit::KEEP;
    const double ax = r.below(3) / 2.0;
    const double ay = r.below(3) / 2.0;
    change.anchor = {ax, ay};
    change.annotations = r.below(4) != 0;
    ed.control->getPageController().transformPages({ed.control->getCurrentPageNo()}, change);
    ed.pump();
    return std::string(change.fit == xoj::PageChange::Fit::SCALE ? "scaled" : "kept") +
           (change.annotations ? "" : ", background only");
}

Done goToPage(Editor& ed, Random& r) {
    ed.showPage(r.index(ed.pageCount()));
    return std::to_string(ed.control->getCurrentPageNo() + 1);
}

Done background(Editor& ed, Random& r) {
    const PageType type(r.coin() ? "lined" : "graph");
    ed.control->getPageBackgroundChangeController()->changeBackground({ed.control->getCurrentPage()}, type);
    ed.pump();
    return "";
}

/// Some of the pages, in ascending order
std::vector<size_t> somePages(Editor& ed, Random& r) {
    std::vector<size_t> pages;
    for (size_t i = 0; i < ed.pageCount(); ++i) {
        if (r.coin()) {
            pages.push_back(i);
        }
    }
    return pages;
}

std::string numbers(const std::vector<size_t>& pages) {
    std::string out;
    for (const size_t p: pages) {
        out += std::to_string(p + 1);
    }
    return out;
}

Done duplicatePages(Editor& ed, Random& r) {
    const auto pages = somePages(ed, r);
    if (ed.pageCount() > 5 || pages.empty()) {
        return {};
    }
    ed.control->getPageController().duplicatePages(pages);
    ed.pump();
    return numbers(pages);
}

Done movePages(Editor& ed, Random& r) {
    const auto pages = somePages(ed, r);
    const size_t before = r.index(ed.pageCount() + 1);
    ed.control->getPageController().movePages(pages, before);
    ed.pump();
    return numbers(pages) + " before " + std::to_string(before + 1);
}

Done deletePages(Editor& ed, Random& r) {
    const auto pages = somePages(ed, r);
    if (pages.empty() || pages.size() == ed.pageCount()) {
        return {};
    }
    r.coin() ? ed.control->getPageController().deletePages(pages) :
               static_cast<void>(ed.control->getPageController().deletePagesStayingPut(pages));
    ed.pump();
    return numbers(pages);
}

Done transformPages(Editor& ed, Random& r) {
    const auto pages = somePages(ed, r);
    xoj::PageChange change;
    change.degreesCW = 90 * r.below(4);
    change.factor = r.coin() ? 1.0 : 1.25;
    ed.control->getPageController().transformPages(pages, change);
    ed.pump();
    return numbers(pages);
}

Done paper(Editor& ed, Random& r) {
    auto& papers = *ed.control->getPageBackgroundChangeController();
    const PageType type(std::array{"plain", "graph", "dotted"}[r.index(3)]);
    const double width = r.between(300, 800);
    const double height = r.between(300, 900);
    const int what = r.below(5);
    switch (what) {
        case 0:
            papers.applyBackgroundToAllPages(type);
            break;
        case 1:
            papers.applyBackgroundToAllPages(ed.control->getCurrentPage()->getBackgroundType());
            break;
        case 2:
            papers.changePageSize({ed.control->getCurrentPage()}, PaperSize(width, height));
            break;
        case 3:
            papers.applyPageSizeToAllPages(PaperSize(width, height));
            break;
        default:
            ed.control->getPageController().setBackgroundColor(ed.page(), Color(0xff000000U | (r.next() & 0xffffffU)));
            break;
    }
    ed.pump();
    return std::array{"all pages", "all pages as this one", "size", "size of all pages", "color"}[what];
}

Done addLayer(Editor& ed, Random& r) {
    if (ed.page()->getLayerCount() > 4) {
        return {};
    }
    ed.control->getLayerController()->addNewLayer(r.coin());
    return "";
}

Done deleteLayer(Editor& ed, Random&) {
    if (ed.page()->getSelectedLayerId() == 0) {
        return {};
    }
    ed.control->getLayerController()->deleteCurrentLayer();
    return "";
}

Done mergeLayerDown(Editor& ed, Random&) {
    if (ed.page()->getSelectedLayerId() < 2) {
        return {};
    }
    ed.control->getLayerController()->mergeCurrentLayerDown();
    return "";
}

Done copyLayer(Editor& ed, Random&) {
    if (ed.page()->getSelectedLayerId() == 0 || ed.page()->getLayerCount() > 4) {
        return {};
    }
    ed.control->getLayerController()->copyCurrentLayer();
    return "";
}

Done moveLayer(Editor& ed, Random& r) {
    if (ed.page()->getSelectedLayerId() == 0) {
        return {};
    }
    ed.control->getLayerController()->moveCurrentLayer(r.coin());
    return "";
}

Done renameLayer(Editor& ed, Random& r) {
    ed.control->getLayerController()->renameLayer(ed.page()->getSelectedLayerId(), r.coin() ? "n<&>\"ame" : "other");
    return "";
}

Done hideLayer(Editor& ed, Random& r) {
    const PageRef page = ed.page();
    if (page->getLayerCount() == 0) {
        return {};
    }
    const auto id = static_cast<Layer::Index>(r.index(page->getLayerCount() + 1));
    ed.control->getLayerController()->setLayerVisible(id, !page->isLayerVisible(id));
    ed.pump();
    return std::to_string(id);
}

Done switchLayer(Editor& ed, Random& r) {
    const auto id = static_cast<Layer::Index>(r.index(ed.page()->getLayerCount() + 1));
    ed.control->getLayerController()->switchToLay(ed.control->getLayerController()->getCurrentPage(), id);
    ed.pump();
    return std::to_string(id);
}

Done changeZoom(Editor& ed, Random& r) {
    const double zoom = r.between(0.5, 2.2);
    ed.control->getZoomControl()->setZoom(zoom);
    ed.pump();
    return std::to_string(zoom);
}

/// One thing in a transaction: elements, layers or pages anywhere in the document. What it is refused does nothing
void changeSomething(Editor& ed, xoj::edit::Transaction& t, Random& r) {
    const auto pages = t.getPages();
    const PageId page = pages[r.index(pages.size())];
    const auto layers = t.getLayers(page);
    const LayerId layer = layers[r.index(layers.size())];
    const auto elements = t.getElements(layer);
    const ElementId element = elements.empty() ? ElementId::NONE : elements[r.index(elements.size())]->getElementId();
    const auto newStroke = [&] {
        auto stroke = std::make_unique<Stroke>();
        const auto a = ed.anyPoint(r);
        const auto b = ed.anyPoint(r);
        stroke->addPoint(Point(a.first, a.second));
        stroke->addPoint(Point(b.first, b.second));
        stroke->setWidth(1 + r.below(5));
        return stroke;
    };
    const bool changesElement = r.below(3) != 0;
    switch (changesElement ? r.below(6) : 6 + r.below(9)) {
        case 0:
        case 1:
            if (Element* e = t.change(element)) {
                const double dx = r.between(-50, 50);
                const double dy = r.between(-50, 50);
                e->move(dx, dy);
            }
            break;
        case 2:
            if (Element* e = t.change(element)) {
                e->setColor(Color(0xff000000U | (r.next() & 0xffffffU)));
            }
            break;
        case 3:
            t.remove(element);
            break;
        case 4: {
            const auto pos = static_cast<Element::Index>(r.index(elements.size() + 1));
            t.insert(layer, newStroke(), r.coin() ? pos : xoj::edit::Transaction::ON_TOP);
            break;
        }
        case 5: {
            // To another layer of any page, or to another place on its own
            const auto to = t.getLayers(pages[r.index(pages.size())]);
            const LayerId target = to[r.index(to.size())];
            const auto pos = static_cast<Element::Index>(r.index(t.getElements(target).size() + 1));
            t.move(element, target, r.coin() ? pos : xoj::edit::Transaction::ON_TOP);
            break;
        }
        case 6:
            // Everything on the layer
            for (const Element* e: elements) {
                t.change(e->getElementId())->move(3, 3);
            }
            break;
        case 7:
            if (layers.size() < 5) {
                t.insertLayer(page, std::make_unique<Layer>(), r.index(layers.size() + 1));
            }
            break;
        case 8:
            t.removeLayer(layer);
            break;
        case 9:
            t.moveLayer(layer, r.index(layers.size()));
            break;
        case 10:
            if (pages.size() < 6) {
                auto added = std::make_shared<XojPage>(400, 500, true);
                added->addLayer(xoj::test::writeTo(*added), new Layer());
                added->getLayers()[0]->addElement(xoj::test::writeTo(*added->getLayers()[0]), newStroke());
                t.insertPage(added, r.index(pages.size() + 1));
            }
            break;
        case 11:
            t.removePages({page});
            break;
        case 12:
            t.movePages({page}, r.index(pages.size() + 1));
            break;
        case 13: {
            const double width = r.between(300, 800);
            const double height = r.between(300, 900);
            t.setPageSize(page, {width, height});
            break;
        }
        default: {
            PageBackground background = *t.getBackground(page);
            background.color = Color(0xff000000U | (r.next() & 0xffffffU));
            t.setBackground(page, std::move(background));
            break;
        }
    }
}

/// Several things at once, and sometimes it changes its mind in the middle
Done transaction(Editor& ed, Random& r) {
    using xoj::edit::EditResult;
    const int things = 1 + r.below(8);
    const int how = r.below(6);  // 0: cancelled, 1: ends with an exception
    const int until = how < 2 ? r.below(things + 1) : things;
    const auto before = ed.control->getUndoRedoHandler()->captureState();
    EditResult result = EditResult::CANCELLED;
    try {
        result = ed.control->getDocumentEditor().edit("Transaction", [&](xoj::edit::Transaction& t) {
            for (int i = 0; i < until; ++i) {
                changeSomething(ed, t, r);
            }
            if (how == 1) {
                throw std::runtime_error("changed its mind");
            }
            return how != 0;
        });
    } catch (const std::runtime_error&) {}
    ed.pump();
    const bool step = ed.control->getUndoRedoHandler()->captureState() != before;
    EXPECT_EQ(step, result == EditResult::DONE);
    EXPECT_TRUE(how < 2 ? result == EditResult::CANCELLED :
                          result == EditResult::DONE || result == EditResult::NOTHING);
    return std::to_string(until) + (how == 0 ? " and cancelled" : how == 1 ? " and an exception" : "");
}

constexpr Operation OPERATIONS[] = {
        // name, weight, adds, input
        {"pen", 3, true, true, pen},
        {"shape", 3, true, true, shape},
        {"arrow between shapes", 2, true, true, boundArrow},
        {"new text", 2, true, true, newText},
        {"edit text", 2, false, true, editText},
        {"shape label", 2, false, true, shapeLabel},
        {"image", 2, true, true, image},
        {"formula", 2, true, true, formula},
        {"link element", 2, true, true, linkElement},
        {"selection", 10, false, true, selection},
        {"erase", 5, false, true, erase},
        {"vertical space", 1, false, true, verticalSpace},
        {"line handle", 5, false, true, handle},
        {"drag across pages", 5, false, true, dragAcross},
        {"nudge", 2, false, true, nudge},
        {"new page", 1, false, false, newPage},
        {"duplicate page", 1, false, false, duplicatePage},
        {"move page", 1, false, false, movePage},
        {"delete page", 1, false, false, deletePage},
        {"rotate page", 1, false, false, rotatePage},
        {"resize page", 1, false, false, resizePage},
        {"go to page", 1, false, false, goToPage},
        {"page background", 1, false, false, background},
        {"duplicate pages", 1, false, false, duplicatePages},
        {"move pages", 2, false, false, movePages},
        {"delete pages", 1, false, false, deletePages},
        {"turn and resize pages", 1, false, false, transformPages},
        {"paper", 3, false, false, paper},
        {"add layer", 3, false, false, addLayer},
        {"delete layer", 1, false, false, deleteLayer},
        {"merge layer down", 3, false, false, mergeLayerDown},
        {"copy layer", 1, false, false, copyLayer},
        {"move layer", 1, false, false, moveLayer},
        {"rename layer", 1, false, false, renameLayer},
        {"hide layer", 1, false, false, hideLayer},
        {"switch layer", 1, false, false, switchLayer},
        {"zoom", 1, false, false, changeZoom},
        {"transaction", 6, false, false, transaction},
};

/// In sequences with the selection left open, beside the others
constexpr Operation SELECTION_OPERATIONS[] = {
        {"select", 14, false, false, select},
        {"change the selection", 40, false, false, changeSelection},
        {"add to the selection", 6, false, false, addToSelection},
        {"drag the selection across", 8, false, false, dragSelectionAcross},
        {"let go", 4, false, false, letGo},
};

/// One operation of a sequence: which, and the seed for what it chooses. So a sequence can lose operations without the
/// others changing
struct Step {
    const Operation* operation;
    uint32_t seed;
};

std::vector<Step> generate(uint32_t seed, int length, std::span<const Operation> more = {}) {
    Random r(seed);
    std::vector<const Operation*> all, adding;
    for (const Operation& op: OPERATIONS) {
        all.insert(all.end(), static_cast<size_t>(op.weight), &op);
        if (op.adds) {
            adding.push_back(&op);
        }
    }
    for (const Operation& op: more) {
        all.insert(all.end(), static_cast<size_t>(op.weight), &op);
    }
    std::vector<Step> steps;
    for (int i = 0; i < length; ++i) {
        const auto& from = i < 3 ? adding : all;
        const Operation* op = from[r.index(from.size())];
        steps.push_back({op, r.next()});
    }
    return steps;
}

/**
 * Whether two saved documents say the same. The only differences allowed:
 *  - a number written with decimals may differ by rounding (moving or turning there and back), and
 *  - an angle may be written as an equal one (-pi/2 comes back as 3 pi/2)
 */
bool sameDocument(const std::string& a, const std::string& b) {
    if (a == b) {
        return true;
    }
    constexpr double ROUNDING = 2e-4;
    const char* p = a.c_str();
    const char* q = b.c_str();
    auto starts = [](char c) { return (c >= '0' && c <= '9') || c == '-'; };
    while (*p && *q) {
        if (std::strncmp(p, "angle=\"", 7) == 0 && std::strncmp(q, "angle=\"", 7) == 0) {
            char* pe = nullptr;
            char* qe = nullptr;
            const double x = g_ascii_strtod(p + 7, &pe);
            const double y = g_ascii_strtod(q + 7, &qe);
            if (std::abs(std::remainder(x - y, 2 * std::numbers::pi)) > ROUNDING) {
                return false;
            }
            p = pe;
            q = qe;
            continue;
        }
        if (starts(*p) && starts(*q)) {
            char* pe = nullptr;
            char* qe = nullptr;
            const double x = g_ascii_strtod(p, &pe);
            const double y = g_ascii_strtod(q, &qe);
            const bool decimals = std::find(p, static_cast<const char*>(pe), '.') != pe ||
                                  std::find(q, static_cast<const char*>(qe), '.') != qe;
            if (pe != p && qe != q && decimals && std::abs(x - y) <= ROUNDING) {
                p = pe;
                q = qe;
                continue;
            }
        }
        if (*p++ != *q++) {
            return false;
        }
    }
    return *p == *q;
}

/// The first lines which differ, shortened
std::string difference(const std::string& a, const std::string& b) {
    auto split = [](const std::string& s) {
        std::vector<std::string> lines;
        for (size_t i = 0; i < s.size();) {
            const size_t j = std::min(s.find('\n', i), s.size());
            lines.push_back(s.substr(i, j - i));
            i = j + 1;
        }
        return lines;
    };
    const auto x = split(a), y = split(b);
    size_t i = 0;
    while (i < x.size() && i < y.size() && sameDocument(x[i], y[i])) {
        ++i;
    }
    std::string out = "lines " + std::to_string(x.size()) + " vs " + std::to_string(y.size()) + "\n";
    for (size_t k = i; k < x.size() && k < i + 3; ++k) {
        out += "  expected " + x[k].substr(0, 240) + "\n";
    }
    for (size_t k = i; k < y.size() && k < i + 3; ++k) {
        out += "  got      " + y[k].substr(0, 240) + "\n";
    }
    return out;
}

struct Failure {
    std::string kind;  ///< stays the same while the sequence is shortened
    std::string detail;
};

/// The checksum of a saved document: ids are numbered in the order they come
std::string checksum(const std::string& xml) {
    std::map<std::string, size_t> ids;
    std::string out;
    out.reserve(xml.size());
    for (size_t i = 0; i < xml.size(); ++i) {
        out += xml[i];
        if (xml[i] == '"' && i + 17 < xml.size() && xml[i + 17] == '"' &&
            xml.find_first_not_of("0123456789abcdef", i + 1) == i + 17) {
            out += "id" + std::to_string(ids.emplace(xml.substr(i + 1, 16), ids.size()).first->second);
            i += 16;
        }
    }
    gchar* sum = g_compute_checksum_for_string(G_CHECKSUM_MD5, out.c_str(), static_cast<gssize>(out.size()));
    const std::string result = sum;
    g_free(sum);
    return result;
}

/// Runs the steps on a new document. `log` gets the operations which applied
std::optional<Failure> run(Editor& ed, const std::vector<Step>& steps, std::vector<std::string>* log = nullptr,
                           std::ostream* trace = nullptr) {
    ed.startAfresh();
    UndoRedoHandler* history = ed.control->getUndoRedoHandler();
    const std::string start = ed.serialise();
    for (const Step& step: steps) {
        step.operation->input ? ed.settle() : ed.letGo();
        if (!ed.page() || !ed.pageView()) {
            continue;
        }
        const std::string before = ed.serialise();
        const auto idsBefore = ed.ids();
        const auto stateBefore = history->captureState();
        Random r(step.seed);
        const Done done = step.operation->apply(ed, r);
        ed.letGo();
        if (!done) {
            continue;
        }
        const std::string name = step.operation->name;
        const std::string said = done->empty() ? name : name + " (" + *done + ")";
        if (log) {
            log->push_back(said);
        }
        const std::string after = ed.serialise();
        size_t twice = 0;
        const auto idsAfter = ed.ids(&twice);
        if (twice > 0) {
            return Failure{"after '" + name + "' something has the id of something else", said};
        }
        const auto stateAfter = history->captureState();
        if (trace) {
            *trace << checksum(after) << " " << said << std::endl;
        }
        if (stateBefore == stateAfter) {
            if (!sameDocument(before, after)) {
                return Failure{"'" + name + "' changed the document without an undo step", difference(before, after)};
            }
            continue;
        }
        for (int n = 0; history->canUndo() && history->captureState() != stateBefore && n < 20; ++n) {
            ed.undo();
        }
        if (const std::string undone = ed.serialise(); !sameDocument(before, undone)) {
            return Failure{"undo of '" + name + "' differs", said + ": " + difference(before, undone)};
        }
        if (ed.ids() != idsBefore) {
            return Failure{"undo of '" + name + "' changes ids", said};
        }
        for (int n = 0; history->canRedo() && history->captureState() != stateAfter && n < 20; ++n) {
            ed.redo();
        }
        if (const std::string redone = ed.serialise(); !sameDocument(after, redone)) {
            return Failure{"redo of '" + name + "' differs", said + ": " + difference(after, redone)};
        }
        if (ed.ids() != idsAfter) {
            return Failure{"redo of '" + name + "' changes ids", said};
        }
    }
    const std::string end = ed.serialise();
    ed.settle();
    if (const std::string closed = ed.serialise(); !sameDocument(end, closed)) {
        return Failure{"ending the selection changes the document", difference(end, closed)};
    }
    for (int n = 0; history->canUndo() && n < 500; ++n) {
        ed.undo();
    }
    if (const std::string undone = ed.serialise(); !sameDocument(start, undone)) {
        return Failure{"undo of everything differs from the start", difference(start, undone)};
    }
    for (int n = 0; history->canRedo() && n < 500; ++n) {
        ed.redo();
    }
    if (const std::string redone = ed.serialise(); !sameDocument(end, redone)) {
        return Failure{"redo of everything differs from the end", difference(end, redone)};
    }
    return std::nullopt;
}

/// Takes out every operation the failure does not need
std::vector<Step> shorten(Editor& ed, std::vector<Step> steps, const std::string& kind) {
    for (size_t i = steps.size(); i-- > 0;) {
        std::vector<Step> without = steps;
        without.erase(without.begin() + static_cast<std::ptrdiff_t>(i));
        if (const auto failure = run(ed, without); failure && failure->kind == kind) {
            steps = std::move(without);
        }
    }
    return steps;
}

uint32_t fromEnvironment(const char* name, uint32_t otherwise) {
    const char* value = g_getenv(name);
    return value ? static_cast<uint32_t>(std::strtoul(value, nullptr, 10)) : otherwise;
}

class RandomUndoGtk: public ::testing::Test, protected Editor {
protected:
    void SetUp() override {
        if (!gtk_init_check() || gdk_display_get_default() == nullptr) {
            GTEST_SKIP() << "Requires a GTK display";
        }
        setUp();
    }
    void TearDown() override { tearDown(); }

    void check(int length, std::span<const Operation> more) {
        constexpr uint32_t SEQUENCES = 100;  // about ten seconds
        constexpr size_t MAX_KINDS = 8;      // shortening takes time

        const uint32_t first = fromEnvironment("XOJ_RANDOM_UNDO_FIRST_SEED", 1);
        const uint32_t count = fromEnvironment("XOJ_RANDOM_UNDO_SEQUENCES", SEQUENCES);
        std::ofstream trace;
        if (const char* file = g_getenv("XOJ_RANDOM_UNDO_TRACE")) {
            trace.open(file, std::ios::app);
        }
        std::map<std::string, int> found;
        for (uint32_t seed = first; seed < first + count && found.size() < MAX_KINDS; ++seed) {
            const std::vector<Step> steps = generate(seed, length, more);
            if (trace.is_open()) {
                trace << "seed " << seed << (this->keepsSelection ? ", selection left open" : "") << std::endl;
            }
            const auto failure = run(*this, steps, nullptr, trace.is_open() ? &trace : nullptr);
            if (!failure || found[failure->kind]++) {
                continue;
            }
            std::vector<std::string> log;
            const auto small = run(*this, shorten(*this, steps, failure->kind), &log);
            std::string report = "seed " + std::to_string(seed) + ": " + failure->kind + "\nShortest sequence:\n";
            for (const std::string& line: log) {
                report += "   " + line + "\n";
            }
            ADD_FAILURE() << report << (small ? small->detail : failure->detail);
        }
        for (const auto& [kind, sequences]: found) {
            std::printf("%4d sequences: %s\n", sequences, kind.c_str());
        }
    }
};

TEST_F(RandomUndoGtk, undoAndRedoGiveBackTheDocument) { check(16, {}); }

TEST_F(RandomUndoGtk, undoAndRedoGiveBackTheDocumentWithTheSelectionLeftOpen) {
    this->keepsSelection = true;
    check(24, SELECTION_OPERATIONS);
}

/// What an export must not notice, beside the editing
Done save(Editor& ed, Random&) {
    const auto done = std::make_shared<bool>(false);  // May come after the test, if it fails
    ed.control->getDocumentSaver().save([done](bool ok) { *done = ok; });
    EXPECT_TRUE(xoj::test::waitFor([&] { return *done; }, 30)) << "the save waits for the export";
    return "";
}

Done autosave(Editor& ed, Random&) {
    auto* job = new AutosaveJob(ed.control->getAutosave());
    ed.control->getScheduler()->addJob(job, JOB_PRIORITY_NONE);
    job->unref();
    return "";
}

/// Two pages which share a picture, or only the one in use
Done pictureAsPaper(Editor& ed, Random& r) {
    const fs::path file = fs::path(g_get_tmp_dir()) / ("xoj-random-paper-" + std::to_string(r.below(3)) + ".png");
    GdkPixbuf* pixbuf = gdk_pixbuf_new(GDK_COLORSPACE_RGB, false, 8, 30, 40);
    gdk_pixbuf_fill(pixbuf, r.next());
    gdk_pixbuf_save(pixbuf, file.string().c_str(), "png", nullptr, nullptr);
    g_object_unref(pixbuf);
    BackgroundImage image;
    image.loadFile(file, nullptr);
    image.setAttach(true);
    fs::remove(file);
    std::vector<PageRef> pages{ed.page()};
    if (r.coin()) {
        pages.push_back(ed.control->getDocument()->getPage(r.index(ed.pageCount())));
    }
    ed.control->getPageController().setBackground(pages, PageBackground::ofImage(image));
    ed.pump();
    return std::to_string(pages.size());
}

Done pagesOfAPdf(Editor& ed, Random& r) {
    if (ed.pageCount() > 5) {
        return {};
    }
    ed.control->getPageController().insertPdfPages(ed.pdfPath, {0}, r.index(ed.pageCount() + 1));
    ed.pump();
    return "";
}

constexpr Operation OPERATIONS_BESIDE_AN_EXPORT[] = {
        {"save", 8, false, false, save},
        {"autosave", 4, false, false, autosave},
        {"picture as paper", 8, false, false, pictureAsPaper},
        {"pages of a PDF", 4, false, false, pagesOfAPdf},
};

class ExportsUnderLoadGtk: public RandomUndoGtk {
protected:
    void SetUp() override {
        RandomUndoGtk::SetUp();
        gchar* tmp = g_dir_make_tmp("xoj-exports-XXXXXX", nullptr);
        ASSERT_NE(tmp, nullptr);
        dir = tmp;
        g_free(tmp);
        ASSERT_TRUE(fs::copy_file(pdfPath, dir / "pages.pdf"));
        opened = std::exchange(pdfPath, dir / "pages.pdf");
    }
    void TearDown() override {
        if (gated) {
            gated->release();
            xoj::test::waitFor([&] { return !control->getExports().isRunning(); }, 30);
        }
        registration.reset();
        pdfPath = opened;
        RandomUndoGtk::TearDown();
        std::error_code ec;
        fs::remove_all(dir, ec);
    }

    std::unique_ptr<ExportParameters> parameters(const char* format, bool cairo) {
        auto parameters = xoj::test::exportParameters(control.get(), format);
        parameters->pdfExportBackend = cairo ? PdfExportBackend::CAIRO : PdfExportBackend::DEFAULT;
        parameters->qualityParameter = {EXPORT_QUALITY_DPI, 40};
        return parameters;
    }

    fs::path targetIn(const char* folder, const ExportParameters& how) const {
        fs::remove_all(dir / folder);
        fs::create_directories(dir / folder);
        return dir / folder / (std::string("out.") + how.format->getFileType().extension);
    }

    /// Writes what the export has to write, and starts it
    void startExport(Random& r) {
        const int which = r.below(8);
        const char* const format = std::array{"pdf", "pdf", "pdf", "png", "png", "svg", "xopp-legacy", "xoj"}[which];
        auto how = parameters(format, which == 0);
        {
            const OutputSource source = control->handToOutput();
            DummyProgressListener nobody;
            ASSERT_EQ(how->format->run(control.get(), source, targetIn("reference", *how), *how, nobody), "");
        }
        expected = xoj::test::contentOfFolder(dir / "reference");
        about = format;

        const auto target = targetIn("out", *how);
        gated.reset();
        registration.reset();
        stepsToGo = 0;
        if (const int kind = r.below(3); kind > 0) {
            gated = std::make_shared<xoj::test::GatedExport>(how->format, kind == 1 ? 0 : 1);
            registration = control->getExports().getFormats().add(gated);
            how->format = gated;
            stepsToGo = 1 + r.below(4);
            about += kind == 1 ? ", held before it reads" : ", held after a page";
        }
        xoj::test::startExport(control.get(), target, std::move(how));
        ASSERT_TRUE(control->getExports().isRunning());
        checked = false;
    }

    /// If the export has ended: looks at it
    void checkExport(const std::string& trace) {
        if (control->getExports().isRunning() || checked) {
            return;
        }
        checked = true;
        ++exports;
        const std::string got = xoj::test::contentOfFolder(dir / "out");
        EXPECT_TRUE(got == expected) << trace << about << "\n" << xoj::test::firstDifference(expected, got);
    }

    fs::path dir;
    fs::path opened;  ///< The PDF of the fixture
    std::shared_ptr<xoj::test::GatedExport> gated;
    xoj::util::Registration registration;
    std::string expected;
    std::string about;
    int stepsToGo = 0;
    bool checked = true;
    size_t exports = 0;
};

TEST_F(ExportsUnderLoadGtk, eachIsAsTheDocumentWasWhenItBegan) {
    constexpr uint32_t SEQUENCES = 10;
    const uint32_t first = fromEnvironment("XOJ_RANDOM_UNDO_FIRST_SEED", 1);
    const uint32_t count = fromEnvironment("XOJ_RANDOM_UNDO_SEQUENCES", SEQUENCES);
    UndoRedoHandler* history = control->getUndoRedoHandler();
    for (uint32_t seed = first; seed < first + count && !HasFailure(); ++seed) {
        startAfresh();
        edit([&] { control->getDocument()->setFilepath(dir / "own.xopp"); });
        Random r(seed * 7919);
        const std::string start = serialise();
        std::string trace = "seed " + std::to_string(seed) + ":\n";
        for (const Step& step: generate(seed, 24, OPERATIONS_BESIDE_AN_EXPORT)) {
            settle();
            if (!page() || !pageView()) {
                continue;
            }
            if (!control->getExports().isRunning()) {
                checkExport(trace);
                ASSERT_NO_FATAL_FAILURE(startExport(r)) << trace;
            }
            Random own(step.seed);
            const Done done = step.operation->apply(*this, own);
            if (done) {
                trace += "   " + std::string(step.operation->name) + " " + *done + "\n";
            }
            if (HasFailure()) {
                break;
            }
            settle();
            // Undo and redo are work like any other
            for (int n = r.below(4); n > 1; --n) {
                undo();
            }
            for (int n = r.below(3); n > 1; --n) {
                redo();
            }
            if (gated && --stepsToGo <= 0) {
                gated->release();
            }
        }
        if (gated) {
            gated->release();
        }
        const std::string end = serialise();
        ASSERT_TRUE(xoj::test::waitFor([&] { return !control->getExports().isRunning(); }, 30)) << trace;
        checkExport(trace);
        EXPECT_EQ(serialise(), end) << trace << "the end of an export changes the document";
        for (int n = 0; history->canUndo() && n < 500; ++n) {
            undo();
        }
        if (const std::string undone = serialise(); !sameDocument(start, undone)) {
            ADD_FAILURE() << trace << "undo does not give back the start\n" << difference(start, undone);
        }
        for (int n = 0; history->canRedo() && n < 500; ++n) {
            redo();
        }
    }
    EXPECT_TRUE(HasFailure() || exports > count) << "too few to say anything";
}

}  // namespace
