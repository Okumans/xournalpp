#include "ImageHandler.h"

#include <algorithm>  // for min
#include <limits>     // for numeric_limits
#include <memory>     // for __shared_ptr_access, make...
#include <mutex>      // for lock_guard
#include <sstream>
#include <string>   // for string
#include <utility>  // for operator==, pair

#include <glib-object.h>  // for g_object_unref
#include <glib.h>         // for g_error_free, g_free, GError, g_file_get_contents

#include "control/Control.h"              // for Control
#include "control/tools/EditSelection.h"  // for EditSelection
#include "gui/MainWindow.h"               // for MainWindow
#include "gui/PageView.h"                 // for XojPageView
#include "gui/XournalView.h"              // for XournalView
#include "gui/dialog/XojOpenDlg.h"        // for showOpenImageDialog
#include "model/Image.h"
#include "model/Layer.h"               // for Layer
#include "model/PageRef.h"             // for PageRef
#include "model/XojPage.h"             // for XojPage
#include "undo/EditRecorder.h"         // for EditRecorder
#include "undo/ElementSteps.h"         // for insertText
#include "undo/UndoRedoHandler.h"      // for UndoRedoHandler
#include "util/XojMsgBox.h"            // for XojMsgBox
#include "util/i18n.h"                 // for _
#include "util/raii/CStringWrapper.h"  // for OwnedCString
#include "util/raii/GObjectSPtr.h"     // for GObjectSPtr.h

ImageHandler::ImageHandler(Control* control): control(control) {}

ImageHandler::~ImageHandler() = default;


void ImageHandler::chooseAndCreateImage(std::function<void(std::unique_ptr<Image>)> callback) {
    xoj::OpenDlg::showOpenImageDialog(control->getGtkWindow(), control->getSettings(), false,
                                      [cb = std::move(callback), ctrl = control](fs::path p, bool) {
                                          auto img = ImageHandler::createImageFromFile(p);

                                          if (!img) {
                                              XojMsgBox::showErrorToUser(ctrl->getGtkWindow(),
                                                                         _("Failed to load image"));
                                              return;
                                          }
                                          cb(std::move(img));
                                      });
}

auto ImageHandler::createImageFromFile(const fs::path& p) -> std::unique_ptr<Image> {
    xoj::util::OwnedCString rawContents;
    gsize size = 0;
    GError* err = nullptr;
    if (!g_file_get_contents(p.string().c_str(), rawContents.contentReplacer(), &size, &err)) {
        std::stringstream msg;
        msg << _("Error while opening image file: ") << p.string();
        if (err) {
            msg << '\n' << err->message;
            g_error_free(err);
        }
        XojMsgBox::showErrorToUser(nullptr, msg.str());
        return nullptr;
    }

    auto img = std::make_unique<Image>();
    img->setImage(std::string(rawContents.get(), size));

    // Render the image.
    if (auto opt = img->renderBuffer(); opt.has_value()) {
        // An error occurred
        XojMsgBox::showErrorToUser(nullptr, opt.value());
        return nullptr;
    }

    return img;
}

bool ImageHandler::addImageToDocument(std::unique_ptr<Image> img, PageRef page, Control* control, EditRecorder& edit) {
    if (!img || !page || !control || !control->getWindow()) {
        return false;
    }

    XournalView* xournal = control->getWindow()->getXournal();
    if (!xournal) {
        return false;
    }
    auto pageNr = xournal->getCurrentPage();
    auto* view = xournal->getViewFor(pageNr);

    if (!view || view->getPage() != page) {
        g_warning("Active page changed while you selected the image. Aborting.");
        return false;
    }

    Layer* layer = page->getSelectedLayer();
    const Element* imgPtr = edit.insert(page, *layer, std::move(img));
    auto sel = SelectionFactory::createFromElementOnLayer(control, page, layer, view, imgPtr,
                                                          std::numeric_limits<Element::Index>::max());
    xournal->setSelection(sel.release());
    return true;
}

/**
 * How much to shrink the frame so that it does not reach past the right or bottom edge of the page. There is nothing
 * to fit into on the side where its position is at or beyond the edge: the size stays, rather than becoming zero or
 * negative.
 */
static inline double getScalingToFitInPage(const xoj::util::Rectangle<double>& frame, PageRef page) {
    double scaling = 1.;
    if (const double room = page->getWidth() - frame.x; room > 0 && frame.width > room) {
        scaling = room / frame.width;
    }
    if (const double room = page->getHeight() - frame.y; room > 0 && frame.height > room) {
        scaling = std::min(scaling, room / frame.height);
    }
    return scaling;
}

void ImageHandler::automaticScaling(Image& img, const xoj::util::Point<double>& p, PageRef page) {
    double scaling = getScalingToFitInPage({p, img.getNaturalSize()}, page);
    img.setTransformation({scaling, 0, 0, scaling, p});
}

void ImageHandler::automaticScaling(Image& img, const xoj::util::Rectangle<double>& frame, PageRef page) {
    double scaling = getScalingToFitInPage(frame, page);

    if (auto [width, height] = img.getNaturalSize(); width > 0 && height > 0) [[likely]] {
        img.setTransformation(
                {scaling * frame.width / width, 0, 0, scaling * frame.height / height, frame.getOrigin()});
    } else {
        img.setTransformation({scaling, 0, 0, scaling, frame.getOrigin()});
    }
}

void ImageHandler::insertImageWithSize(PageRef page, const xoj::util::Rectangle<double>& space) {
    chooseAndCreateImage([space, page, ctrl = control](std::unique_ptr<Image> img) {
        xoj_assert(img);

        if (static_cast<int>(space.width) != 0 && static_cast<int>(space.height) != 0) {
            // scale down
            auto [width, height] = img->getNaturalSize();
            const double scaling = std::min(space.height / height, space.width / width);

            // center
            xoj::util::Point<double> move = space.getOrigin();
            if (scaling * height < space.height) {
                move.y += (space.height - scaling * height) * 0.5;
            }
            if (scaling * width < space.width) {
                move.x += (space.width - scaling * width) * 0.5;
            }

            img->setTransformation({scaling, 0, 0, scaling, move});
        } else {
            // zero space is selected, scale original image size down to fit on the page
            automaticScaling(*img, space.getOrigin(), page);
        }
        std::string text = xoj::undo::insertText(*img);
        EditRecorder edit(*ctrl->getDocument());
        addImageToDocument(std::move(img), page, ctrl, edit);
        ctrl->getUndoRedoHandler()->addUndoAction(edit.finish(std::move(text)));
    });
}
