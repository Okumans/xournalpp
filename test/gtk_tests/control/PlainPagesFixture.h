/*
 * Xournal++
 *
 * A window with two empty plain pages, made anew as often as a test wants, and what a user does with a selection
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cmath>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include <cairo.h>
#include <gtk/gtk.h>

#include "control/ClipboardController.h"
#include "control/pages/PageController.h"
#include "control/tools/EditSelection.h"
#include "control/xojfile/LoadHandler.h"
#include "control/xojfile/SaveHandler.h"
#include "undo/UndoRedoHandler.h"
#include "util/OutputStream.h"
#include "util/serializing/BinObjectEncoding.h"
#include "util/serializing/ObjectInputStream.h"
#include "util/serializing/ObjectOutputStream.h"

#include "ToolFixture.h"
#include "config.h"

namespace xoj::test {

/// One drag on a selection
struct DragOfSelection {
    CursorSelectionType type;
    double fx, fy;  ///< the handle, as a fraction of the frame
    double dx, dy;  ///< how far it is dragged (a move: of the page)
    double angle;   ///< a rotation: by how much
};
inline constexpr DragOfSelection MOVED{CURSOR_SELECTION_MOVE, 0, 0, 40, 30, 0};
inline constexpr DragOfSelection SCALED{CURSOR_SELECTION_BOTTOM_RIGHT, 1, 1, 60, 40, 0};
inline constexpr DragOfSelection STRETCHED{CURSOR_SELECTION_RIGHT, 1, .5, 70, 0, 0};
inline constexpr DragOfSelection TURNED{CURSOR_SELECTION_ROTATE, 0, 0, 0, 0, 0.5};
/// The handle of one side is dragged past the other side
inline constexpr DragOfSelection MIRRORED{CURSOR_SELECTION_RIGHT, 1, .5, -400, 0, 0};
inline constexpr DragOfSelection UPSIDE_DOWN{CURSOR_SELECTION_BOTTOM, .5, 1, 0, -300, 0};

class PlainPagesFixture: public ToolFixture {
public:
    void setUpPages() {
        drawPdf = [](cairo_t*) {};
        setUp();
    }

    Document* document() const { return control->getDocument(); }

    /// Two empty pages, nothing selected, nothing to undo
    void freshPages() {
        xournal->endTextAllPages();
        control->clearSelectionEndText();
        auto& pages = control->getPageController();
        pages.insertPage(std::make_shared<XojPage>(595, 842), 0, false);
        pages.insertPage(std::make_shared<XojPage>(595, 842), 1, false);
        std::vector<size_t> old;
        for (size_t i = 2; i < document()->getPageCount(); ++i) {
            old.push_back(i);
        }
        pages.deletePages(old);
        control->firePageSelected(size_t(0));
        control->getUndoRedoHandler()->clearContents();
        pump();
        page = document()->getPage(0);
        view = xournal->getViewFor(0);
    }

    /// On the layer in use, with the upper left corner of its box at (x, y)
    Element* put(ElementPtr element, double x = 100, double y = 200) {
        const auto box = element->getBoundingBox();
        element->move(x - box.x, y - box.y);
        Element* added = element.get();
        edit([&](const DocumentWrite& write) { page->getSelectedLayer()->addElement(write, std::move(element)); });
        page->firePageChanged();
        pump();
        return added;
    }

    static std::vector<const Element*> elementsOf(const PageRef& of, size_t layer = 0) {
        std::vector<const Element*> result;
        for (const Element* e: of->getLayers().at(layer)->getElementsView()) {
            result.push_back(e);
        }
        return result;
    }

    EditSelection* select(const std::vector<const Element*>& wanted) {
        InsertionOrderRef refs;
        Element::Index pos = 0;
        for (const Element* e: page->getSelectedLayer()->getElementsView()) {
            if (std::find(wanted.begin(), wanted.end(), e) != wanted.end()) {
                refs.emplace_back(e, pos);
            }
            ++pos;
        }
        xournal->setSelection(
                SelectionFactory::createFromElementsOnActiveLayer(control.get(), page, view, std::move(refs))
                        .release());
        pump();
        return xournal->getSelection();
    }

    /// One drag of the pointer on the selection, in terms of its frame
    void drag(const DragOfSelection& g) {
        EditSelection* selection = xournal->getSelection();
        const auto r = selection->getRect();
        const auto sb = selection->getSnappedBounds();
        const double z = control->getZoomControl()->getZoom();
        const double cx = sb.x + sb.width / 2, cy = sb.y + sb.height / 2;
        std::pair<double, double> from, to;
        if (g.type == CURSOR_SELECTION_MOVE) {
            from = {cx * z, cy * z};
            to = {(cx + g.dx) * z, (cy + g.dy) * z};
        } else if (g.type == CURSOR_SELECTION_ROTATE) {
            from = {cx * z, (cy - 100) * z};
            to = {(cx + 100 * std::sin(g.angle)) * z, (cy - 100 * std::cos(g.angle)) * z};
        } else {
            from = {(r.x + g.fx * r.width) * z, (r.y + g.fy * r.height) * z};
            to = {from.first + g.dx * z, from.second + g.dy * z};
        }
        selection->mouseDown(g.type, from.first, from.second);
        selection->mouseMove(to.first, to.second, false, false, false);
        selection->mouseUp();
        pump();
    }

    /// What Edit > Copy puts into the clipboard, without the display
    std::string bytesOfSelection() const {
        ObjectOutputStream out(new BinObjectEncoding());
        out.writeString(PROJECT_STRING);
        xournal->getSelection()->serialize(out);
        GString* data = out.stealData();
        std::string result(data->str, data->len);
        g_string_free(data, true);
        return result;
    }

    /// The paste of these bytes, as it happens once they have arrived. It goes to the current page, which a late scroll
    /// may have changed: the first one here
    void pasteBytes(const std::string& data) {
        ObjectInputStream in;
        ASSERT_TRUE(in.read(data.data(), data.size()));
        control->firePageSelected(size_t(0));
        control->getClipboardController().clipboardPasteXournal(in);
        pump();
    }

    /// The XML a save would write now, without the version of the program
    std::string savedXml() const {
        struct StringOutput: OutputStream {
            std::string data;
            using OutputStream::write;
            void write(const char* d, size_t n) override { data.append(d, n); }
            void close() override {}
        } out;
        SaveHandler saver;
        {
            std::shared_lock lock(*document());
            saver.prepareSave(document(), fs::path("plain-pages.xopp"));
        }
        saver.saveTo(&out);
        std::string xml = out.data;
        if (const size_t at = xml.find(" creator=\""); at != std::string::npos) {
            xml.erase(at, xml.find('"', at + 10) + 1 - at);
        }
        return xml;
    }
};

}  // namespace xoj::test
