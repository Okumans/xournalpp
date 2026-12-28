/*
 * Xournal++
 *
 * Cut, copy and paste of everything: elements, text, pictures
 *
 * @license GNU GPLv2 or later
 */

#include "ClipboardController.h"

#include <algorithm>     // for clamp, min
#include <cmath>         // for fmod
#include <exception>     // for exception
#include <limits>        // for numeric_limits
#include <map>           // for map
#include <shared_mutex>  // for shared_lock
#include <utility>       // for move
#include <vector>        // for vector

#include <glib.h>  // for g_warning, g_free

#include "control/ToolHandler.h"                  // for ToolHandler
#include "control/edit/Transaction.h"             // for EditRecorder
#include "control/settings/Settings.h"            // for Settings
#include "control/tools/EditSelection.h"          // for EditSelection
#include "control/tools/EditSelectionContents.h"  // for SelectedElement
#include "control/xojfile/ElementFormat.h"        // for findClipboardFormat
#include "model/Document.h"                       // for Document
#include "model/Image.h"                          // for Image
#include "model/Layer.h"                          // for Layer
#include "model/LinkTarget.h"                     // for LinkTarget
#include "model/ShapeIds.h"                       // for remapIds
#include "model/Text.h"                           // for Text
#include "model/XojPage.h"                        // for XojPage
#include "undo/ElementSteps.h"                    // for insertAsStep, pasteText
#include "undo/UndoRedoHandler.h"                 // for UndoRedoHandler
#include "util/PlaceholderString.h"               // for PlaceholderString
#include "util/Stacktrace.h"                      // for Stacktrace
#include "util/i18n.h"                            // for _, FS, _F
#include "util/raii/GLibGuards.h"                 // for GErrorGuard
#include "util/raii/GObjectSPtr.h"                // for GObjectSPtr
#include "util/serializing/ObjectInputStream.h"   // for ObjectInputStream

#include "ClipboardUi.h"
#include "config.h"  // for PROJECT_STRING

namespace {
std::string brokenClipboard() { return _("Could not paste: the clipboard content is invalid or too big."); }
}  // namespace

ClipboardController::ClipboardController(Document& doc, UndoRedoHandler& undoRedo, Settings& settings,
                                         ToolHandler& tools, ClipboardUi& ui):
        doc(doc), undoRedo(undoRedo), settings(settings), toolHandler(tools), ui(ui) {}

ClipboardController::~ClipboardController() = default;

void ClipboardController::attach(GtkWidget* widget) {
    this->handler = std::make_unique<ClipboardHandler>(this, widget);
    this->handler->setSelection(this->selection);
}

void ClipboardController::detach() { this->handler.reset(); }

bool ClipboardController::copy() { return ui.copyFromEditor() || (handler && handler->copy()); }

bool ClipboardController::cut() { return ui.cutFromEditor() || (handler && handler->cut()); }

bool ClipboardController::paste() { return ui.pasteIntoEditor() || (handler && handler->paste()); }

void ClipboardController::setSelection(EditSelection* s) {
    this->selection = s;
    if (handler) {
        handler->setSelection(s);
    }
}

void ClipboardController::setCopyCutEnabled(bool enabled) {
    if (handler) {
        handler->setCopyCutEnabled(enabled);
    }
}

void ClipboardController::deleteSelection() { ui.deleteSelection(); }

void ClipboardController::clipboardCutCopyEnabled(bool enabled) {
    ui.setActionEnabled(Action::CUT, enabled);
    ui.setActionEnabled(Action::COPY, enabled);
}

void ClipboardController::clipboardPasteEnabled(bool enabled) { ui.setActionEnabled(Action::PASTE, enabled); }

void ClipboardController::clipboardPasteText(std::string text) {
    auto t = std::make_unique<Text>();
    t->setText(std::move(text));
    t->setFont(settings.getFont());
    t->setColor(toolHandler.getTool(TOOL_TEXT).getColor());
    t->setAlignment(toolHandler.getTool(TOOL_TEXT).getTextAlignment());
    t->setJustify(toolHandler.getTool(TOOL_TEXT).getTextJustify());

    insert(std::move(t));
}

void ClipboardController::clipboardPasteImage(GdkPixbuf* img) {
    xoj::util::GObjectSPtr<GdkPixbuf> pixbuf(gdk_pixbuf_apply_embedded_orientation(img), xoj::util::adopt);

    gchar* png = nullptr;
    gsize size = 0;
    xoj::util::GErrorGuard error{};
    if (!gdk_pixbuf_save_to_buffer(pixbuf.get(), &png, &size, "png", xoj::util::out_ptr(error), nullptr)) {
        ui.showError(error->message);
        return;
    }
    std::string data(png, size);
    g_free(png);
    clipboardPasteImageData(std::move(data));
}

void ClipboardController::clipboardPasteImageData(std::string data) {
    auto image = std::make_unique<Image>();
    image->setImage(std::move(data));
    if (auto error = image->renderBuffer(); error.has_value()) {
        ui.showError(*error);
        return;
    }

    insertImage(std::move(image));
}

void ClipboardController::insertImage(std::unique_ptr<Image> image, double offsetX, double offsetY) {
    const double zoom100 = ui.zoom100();

    auto [imageWidth, imageHeight] = image->getNaturalSize();
    auto width = imageWidth / zoom100;
    auto height = imageHeight / zoom100;

    const auto pageNr = ui.currentPage();
    if (pageNr == npos) {
        return;
    }

    double pageWidth = 0;
    double pageHeight = 0;
    {
        std::shared_lock lock(doc);
        const PageRef page = doc.getPage(pageNr);
        pageWidth = page->getWidth();
        pageHeight = page->getHeight();
    }

    // Size: 3/4 of the page size
    pageWidth = pageWidth * 3.0 / 4.0;
    pageHeight = pageHeight * 3.0 / 4.0;

    double scaling = 1;
    if (width > pageWidth) {
        scaling = pageWidth / width;
    }
    if (height > pageHeight) {
        scaling = std::min(scaling, pageHeight / height);
    }
    scaling /= zoom100;

    image->setTransformation(xoj::util::Matrix::SCALING(scaling, scaling));

    insert(std::move(image), offsetX, offsetY);
}

void ClipboardController::insert(ElementPtr e, double offsetX, double offsetY) {
    double x = 0;
    double y = 0;
    const auto pageNr = ui.currentPage();
    if (pageNr == npos || !ui.isShown(pageNr)) {
        return;
    }

    PageRef page;
    Layer* layer = nullptr;
    double pageWidth = 0;
    double pageHeight = 0;
    {
        std::shared_lock lock(doc);
        page = doc.getPage(pageNr);
        layer = page->getSelectedLayer();
        pageWidth = page->getWidth();
        pageHeight = page->getHeight();
    }

    ui.getPasteTarget(x, y);

    const auto& box = e->getBoundingBox();

    x = std::max(0.0, x - box.width / 2);
    y = std::max(0.0, y - box.height / 2);

    if (offsetX != 0.0 || offsetY != 0.0) {
        const double maxX = std::max(0.0, pageWidth - box.width);
        const double maxY = std::max(0.0, pageHeight - box.height);
        x += offsetX;
        y += offsetY;
        if (maxX > 0.0 && x > maxX) {
            x = std::fmod(x, maxX);
        }
        if (maxY > 0.0 && y > maxY) {
            y = std::fmod(y, maxY);
        }
        x = std::clamp(x, 0.0, maxX);
        y = std::clamp(y, 0.0, maxY);
    }

    e->move(x, y);

    Element* const pasted = xoj::undo::insertAsStep(doc, undoRedo, page, *layer, std::move(e));
    ui.selectElement(page, layer, pageNr, pasted);
}

void ClipboardController::clipboardPasteXournal(ObjectInputStream& in) {
    const auto pageNr = ui.currentPage();
    if (pageNr == npos) {
        return;
    }
    PageRef page;
    Layer* layer = nullptr;
    {
        std::shared_lock lock(doc);
        page = doc.getPage(pageNr);
        layer = page ? page->getSelectedLayer() : nullptr;
    }
    if (!page) {
        return;
    }
    auto pasted = ui.newSelection(page, layer, pageNr);
    if (!pasted) {
        return;
    }

    /// The names of what was left out, and how often
    std::map<std::string, int> unknown;
    try {
        std::string version = in.readString();
        if (version != PROJECT_STRING) {
            g_warning("Paste from Xournal Version %s to Xournal Version %s", version.c_str(), PROJECT_STRING);
        }

        pasted->readSerialized(in);

        const int count = in.readInt();
        std::vector<ElementPtr> owned;  // Until all of it has been read: an error leaves the document as it was
        std::vector<SelectedElement> selected;

        for (int i = 0; i < count; i++) {
            const std::string name = in.getNextObjectName();
            const auto* format = xoj::xojfile::findClipboardFormat(name);
            if (!format) {
                in.skipObject();
                ++unknown[name];
                continue;
            }
            ElementPtr element = format->create();
            element->readSerialized(in);
            selected.push_back({element.get(), std::numeric_limits<Element::Index>::max()});
            owned.push_back(std::move(element));
        }
        if (owned.empty()) {
            ui.showError(unknown.empty() ? brokenClipboard() :
                                           _("Could not paste: this version does not know the copied elements."));
            return;
        }
        // The clipboard keeps shape ids and bindings: the paste must not share ids with the copied shapes, and its
        // arrows are bound to the pasted targets, or to nothing. Done once, as the batch is complete.
        xoj::shape::remapIds(owned);
        {
            // An address leads to the same place from anywhere, a page only from its own notebook
            std::shared_lock lock(doc);
            for (auto& e: owned) {
                e->keepLinks([this](const LinkTarget& target) { return target.isWithin(doc); });
            }
        }

        double x = 0;
        double y = 0;
        // calculate x/y of paste target, see insert()
        ui.getPasteTarget(x, y);

        x = std::max(0.0, x - pasted->getWidth() / 2);
        y = std::max(0.0, y - pasted->getHeight() / 2);

        // calculate difference between current selection position and destination
        const auto dx = x - pasted->getXOnView();
        const auto dy = y - pasted->getYOnView();

        // They get their geometry before anybody else can see them
        pasted->setElements(selected);
        const auto selectedElements = pasted->getElementsView().clone();
        pasted->moveSelection(dx, dy);
        pasted->settle();
        EditRecorder edit(doc);
        InsertionOrder onTop;
        onTop.reserve(owned.size());
        for (auto& e: owned) {
            onTop.emplace_back(std::move(e));
        }
        edit.insert(page, *layer, std::move(onTop));
        undoRedo.addUndoAction(edit.finish(xoj::undo::pasteText({selectedElements.begin(), selectedElements.end()})));

        ui.setSelection(std::move(pasted));
    } catch (const std::exception& e) {
        g_warning("could not paste, Exception occurred: %s", e.what());
        Stacktrace::printStacktrace();
        ui.showError(brokenClipboard());
        return;
    }
    if (!unknown.empty()) {
        std::string what;
        int count = 0;
        for (const auto& [name, n]: unknown) {
            what += (what.empty() ? "" : ", ") + name;
            count += n;
        }
        ui.showError(FS(_F("Some elements were not pasted, because this version does not know them ({1}: {2}).") %
                        count % what));
    }
}
