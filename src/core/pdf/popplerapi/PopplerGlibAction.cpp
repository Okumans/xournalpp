#include "PopplerGlibAction.h"

#include <algorithm>  // for clamp
#include <cstddef>    // for size_t
#include <optional>   // for optional

#include <glib.h>              // for g_warning, gchar
#include <poppler-action.h>    // for poppler_dest_free, PopplerActi...
#include <poppler-document.h>  // for poppler_document_find_dest
#include <poppler-page.h>      // for poppler_page_get_size, poppler_page_get_crop_box

#include "model/LinkDestination.h"     // for LinkDestination
#include "util/Util.h"                 // for npos
#include "util/raii/CLibrariesSPtr.h"  // for ref

#include "PopplerPageRotation.h"  // for pageRotation

using std::string;

PopplerGlibAction::PopplerGlibAction(PopplerAction* action, PopplerDocument* document,
                                     std::shared_ptr<std::mutex> mutex, bool lockAlreadyHeld):
        document(document), mutex(std::move(mutex)) {
    std::unique_lock<std::mutex> lock;
    if (!lockAlreadyHeld && this->mutex) {
        lock = std::unique_lock<std::mutex>(*this->mutex);
    }
    if (this->document) {
        g_object_ref(this->document);
    }
    if (gchar* title_cstr = reinterpret_cast<PopplerActionAny*>(action)->title) {
        title = std::string{title_cstr};
    }

    destination = getDestination(action);

    if (this->document) {
        g_object_unref(this->document);
        this->document = nullptr;
    }
}

PopplerGlibAction::PopplerGlibAction(std::shared_ptr<const LinkDestination> destination, std::string title):
        destination(std::move(destination)), title(std::move(title)) {}

PopplerGlibAction::~PopplerGlibAction() = default;

auto PopplerGlibAction::getDestination(PopplerAction* action) -> std::shared_ptr<const LinkDestination> {
    auto dest = std::make_shared<LinkDestination>();
    dest->setName(getTitle());

    if (action->type == POPPLER_ACTION_URI && action->uri.uri) {
        dest->setURI(std::string{action->uri.uri});
    } else if (action->type == POPPLER_ACTION_GOTO_DEST) {
        auto* actionDest = reinterpret_cast<PopplerActionGotoDest*>(action);
        PopplerDest* pDest = actionDest->dest;

        if (pDest == nullptr) {
            return dest;
        }

        linkFromDest(*dest, pDest);
    } else {
        // Every other action is currently unsupported.
    }

    return dest;
}

auto PopplerGlibAction::getDestination() -> std::shared_ptr<const LinkDestination> { return destination; }

void PopplerGlibAction::setPosition(LinkDestination& link, const PopplerDest& dest, PopplerPage* page) {
    // The destination is measured from the bottom left of the CropBox of the page before /Rotate turns it (Poppler has
    // taken the origin of the CropBox off). The link is in the coordinates of the shown page: turned, from the top
    // left.
    PopplerRectangle crop;
    poppler_page_get_crop_box(page, &crop);
    double width = 0;
    double height = 0;
    poppler_page_get_size(page, &width, &height);  // As shown

    // As ever, 0 in the file is taken for a coordinate which the destination leaves open. Poppler takes the origin off
    // those as well: add it back before comparing.
    std::optional<double> u;  // Along the unturned page from its left edge
    std::optional<double> v;  // and from its bottom edge
    if (dest.left + crop.x1 != 0) {
        u = dest.left;
    }
    if (dest.top + crop.y1 != 0) {
        v = dest.top;
    }

    auto from = [](std::optional<double> a, double size) {  // Counted from the other edge
        return a ? std::optional(size - *a) : std::nullopt;
    };
    std::optional<double> left;
    std::optional<double> top;
    switch (xoj::popplerapi::pageRotation(document, static_cast<size_t>(dest.page_num - 1))) {
        case 90:
            left = v;
            top = u;
            break;
        case 180:
            left = from(u, width);
            top = v;
            break;
        case 270:
            left = from(v, width);
            top = from(u, height);
            break;
        default:
            left = u;
            top = from(v, height);
            break;
    }
    if (left) {
        link.setChangeLeft(std::clamp(*left, 0.0, width));
    }
    if (top) {
        link.setChangeTop(std::clamp(*top, 0.0, height));
    }
}

void PopplerGlibAction::linkFromDest(LinkDestination& link, PopplerDest* pDest) {
    switch (pDest->type) {
        case POPPLER_DEST_UNKNOWN:
            g_warning("PDF Contains unknown link destination");
            break;
        case POPPLER_DEST_XYZ: {
            // A destination without a page, such as a bookmark of a removed page
            if (pDest->page_num < 1 || pDest->page_num > poppler_document_get_n_pages(document)) {
                return;
            }
            PopplerPage* page = poppler_document_get_page(document, pDest->page_num - 1);
            if (page == nullptr) {
                return;
            }

            setPosition(link, *pDest, page);

            if (pDest->zoom != 0) {
                link.setChangeZoom(pDest->zoom);
            }
            g_object_unref(page);
        } break;
        case POPPLER_DEST_NAMED: {
            PopplerDest* pDest2 = poppler_document_find_dest(document, pDest->named_dest);
            if (pDest2 != nullptr) {
                linkFromDest(link, pDest2);
                poppler_dest_free(pDest2);
                return;
            }
        } break;

        default:
            break;
    }

    link.setPdfPage(pDest->page_num > 0 ? static_cast<size_t>(pDest->page_num - 1) : npos);
}

auto PopplerGlibAction::getTitle() -> std::string { return title; }
