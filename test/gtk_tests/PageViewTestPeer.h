/*
 * Xournal++
 *
 * What the GTK tests read of a page view
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <typeinfo>
#include <utility>
#include <vector>

#include <cairo.h>

#include "control/Control.h"
#include "control/SearchControl.h"
#include "control/tools/CoordinateSystemHandler.h"
#include "control/tools/EraseGesture.h"
#include "control/tools/ImageSizeSelection.h"
#include "control/tools/LaserPointerHandler.h"
#include "control/tools/LatexGesture.h"
#include "control/tools/LinkGesture.h"
#include "control/tools/LinkHandler.h"
#include "control/tools/PdfElemSelection.h"
#include "control/tools/PdfTextGesture.h"
#include "control/tools/PlayObjectGesture.h"
#include "control/tools/SelectAreaGesture.h"
#include "control/tools/Selector.h"
#include "control/tools/ShapeToolHandler.h"
#include "control/tools/SmartSelectGesture.h"
#include "control/tools/SplineHandler.h"
#include "control/tools/StrokeHandler.h"
#include "control/tools/TextEditor.h"
#include "control/tools/TextGesture.h"
#include "control/tools/VerticalToolHandler.h"
#include "gui/MainWindow.h"
#include "gui/PageView.h"
#include "gui/PdfFloatingToolbox.h"
#include "gui/XournalView.h"
#include "util/Rectangle.h"
#include "view/RenderPlan.h"
#include "view/overlays/OverlayView.h"

struct PageViewTestPeer {
    /// The views which draw over the page, the lowest first
    static std::vector<const xoj::view::OverlayView*> overlayViews(const XojPageView* v) {
        std::vector<const xoj::view::OverlayView*> out;
        for (const auto& view: v->overlayViews) {
            out.push_back(view.get());
        }
        return out;
    }
    /// The boxes the search marks on this page at the moment
    static std::vector<XojPdfRectangle> searchBoxes(XojPageView* v) {
        return v->search ? v->search->getResults() : std::vector<XojPdfRectangle>{};
    }
    /// Forget everything pending, so the next rerenderRect() is recorded rather than folded into a full rerender
    static void resetPending(XojPageView* v) {
        std::lock_guard lock(v->repaintRectMutex);
        v->rerenderRects.clear();
        v->rerenderComplete = false;
    }
    static std::vector<xoj::util::Rectangle<double>> pending(XojPageView* v) {
        std::lock_guard lock(v->repaintRectMutex);
        return v->rerenderRects;
    }
    /// No render job is waiting or running, but for one of a changed area which is running
    static bool isIdle(XojPageView* v) {
        std::scoped_lock lock(v->drawingMutex, v->repaintRectMutex);
        return !v->rerenderComplete && !v->renderNewTarget && !v->rerenderTargetScheduled && v->rerenderRects.empty() &&
               !v->rendering;
    }
    /// The next render job makes the buffer anew, of this area
    static xoj::view::RenderTarget requestNewTarget(XojPageView* v) {
        const auto target = v->planRender(v->getZoom(), v->getDpiScaleFactor());
        std::lock_guard lock(v->repaintRectMutex);
        v->requestedTarget = target;
        v->requestLookLocked();
        v->renderNewTarget = true;
        return target;
    }
    static bool isRendering(XojPageView* v) {
        std::lock_guard lock(v->drawingMutex);
        return v->rendering;
    }
    /// Neither the canvas nor a render job changes the buffers meanwhile
    static std::unique_lock<std::mutex> holdDrawing(XojPageView* v) { return std::unique_lock(v->drawingMutex); }
    /// Only a render job which has it already keeps the old one then. recreatePdfCache() makes the usual one again
    static void setPdfCache(XournalView* v, std::shared_ptr<PdfCache> cache) { v->setCache(std::move(cache)); }
    /// The whole page is to be rendered again
    static bool rendersAll(XojPageView* v) {
        std::lock_guard lock(v->repaintRectMutex);
        return v->rerenderComplete;
    }
    /// The surface of the page buffer, or nullptr before the first render
    static cairo_surface_t* buffer(XojPageView* v) {
        std::lock_guard lock(v->drawingMutex);
        return v->buffer.isInitialized() ? v->buffer.getMask().getSurface() : nullptr;
    }
    static double bufferZoom(XojPageView* v) {
        std::lock_guard lock(v->drawingMutex);
        return v->buffer.isInitialized() ? v->buffer.getMask().getZoom() : 0.0;
    }
    /// The area of the page which is rendered at the zoom of the canvas
    static Range bufferExtent(XojPageView* v) {
        std::lock_guard lock(v->drawingMutex);
        return v->buffer.getExtent();
    }
    static bool hasOverview(XojPageView* v) {
        std::lock_guard lock(v->drawingMutex);
        return v->overview.isInitialized();
    }
    /// What the next texture sync copies: the whole buffer, or this area of the page
    static bool isBufferFullDirty(XojPageView* v) {
        std::lock_guard lock(v->drawingMutex);
        return v->buffer.allDirty;
    }
    static Range bufferDirtyRange(XojPageView* v) {
        std::lock_guard lock(v->drawingMutex);
        return v->buffer.dirtyArea;
    }
    /// The gesture in progress on the page view: "" for none
    static std::string gesture(XojPageView* v, Control* control) {
        std::string out;
        auto add = [&out](const std::string& name) { out += (out.empty() || name.empty() ? "" : "+") + name; };
        auto outline = [](const Selector* s) {
            return std::string(dynamic_cast<const LassoSelector*>(s) ? "lasso" : "rect") +
                   (s->isMultiLayerSelection() ? "+layers" : "");
        };
        auto handler = [&outline](InputHandler* h) -> std::string {
            if (const auto* area = dynamic_cast<SelectAreaGesture*>(h)) {
                return outline(area->getArea());
            }
            return dynamic_cast<ShapeToolHandler*>(h)        ? "shape" :
                   dynamic_cast<SplineHandler*>(h)           ? "spline" :
                   dynamic_cast<CoordinateSystemHandler*>(h) ? "coordinates" :
                   dynamic_cast<StrokeHandler*>(h)           ? "stroke" :
                   dynamic_cast<LaserPointerHandler*>(h)     ? "laser" :
                   dynamic_cast<VerticalToolHandler*>(h)     ? "vspace" :
                   dynamic_cast<ImageSizeSelection*>(h)      ? "image" :
                   dynamic_cast<LatexGesture*>(h)            ? "latex" :
                   dynamic_cast<EraseGesture*>(h)            ? "eraser" :
                   dynamic_cast<SmartSelectGesture*>(h)      ? "smart" :
                   dynamic_cast<PlayObjectGesture*>(h)       ? "" :
                   dynamic_cast<LinkGesture*>(h)             ? "" :
                   dynamic_cast<PdfTextGesture*>(h)          ? "" :  // see "pdftext" below
                   dynamic_cast<TextGesture*>(h)             ? "" :  // see "text" below
                                                               typeid(*h).name();
        };
        if (v->inputHandler) {
            add(handler(v->inputHandler.get()));
        }
        for (const auto& [family, gesture]: v->lingeringGestures) {
            add(handler(gesture.get()));
        }
        if (auto* toolbox = control->getWindow()->getPdfToolbox();
            toolbox->getSelection() && !toolbox->getSelection()->isFinalized()) {
            add("pdftext");
        }
        if (const auto* selection = v->xournal->getSelection(); selection && selection->isMoving()) {
            add("moves");
        }
        if (v->textEditor) {
            add("text");
        }
        return out;
    }
    /// What the release of the running press opens
    static std::string opensOnRelease(XojPageView* v) {
        return v->inLatexDoubleClick ? "formula" : v->startEditingOnButtonRelease ? "link" : "";
    }
    /// What is marked under the hovering pointer
    static std::string hover(XojPageView* v) {
        return std::string(v->hoverHighlight ? "element" : "") + (v->hoverBindHighlight ? "bind" : "");
    }
    /// The overlays are painted only over a rendered page
    static bool isRendered(XojPageView* v) {
        std::lock_guard lock(v->drawingMutex);
        return v->buffer.isInitialized();
    }

    static std::optional<xoj::interaction::FoundLink> linkAt(XojPageView* v, const PositionInputData& pos) {
        return v->linkAt(pos);
    }
    /// Whether the last press may follow a link on release
    static bool linkPressed(XojPageView* v) { return v->linkPress.has_value(); }
    /// Whether a link is marked under the hovering pointer
    static bool linkHovered(XojPageView* v) { return v->linkHovered && v->linkHoverLook; }
    /// Whether the popovers of the Link tool are there
    static bool hasLinkHandler(XojPageView* v) { return v->linkHandler != nullptr; }
    /// The popover of a clicked link is there
    static bool linkIsSelected(XojPageView* v) { return v->linkHandler && v->linkHandler->getSelectRect().has_value(); }
};
