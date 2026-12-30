#include "PreviewJob.h"

#include <algorithm>  // for max
#include <memory>     // for __s...
#include <mutex>      // for mutex
#include <utility>    // for exchange
#include <vector>     // for vector

#include <glib-object.h>  // for g_o...
#include <gtk/gtk.h>      // for Gtk...

#include "control/Control.h"                                      // for Con...
#include "control/PdfPageDrawing.h"                               // for dra...
#include "control/jobs/Job.h"                                     // for JOB...
#include "control/settings/Settings.h"                            // for Set...
#include "gui/Shadow.h"                                           // for Shadow
#include "gui/sidebar/previews/base/SidebarPreviewBase.h"         // for Sid...
#include "gui/sidebar/previews/base/SidebarPreviewBaseEntry.h"    // for Sid...
#include "model/Document.h"                                       // for Doc...
#include "model/Layer.h"                                          // for Layer
#include "model/PageRef.h"                                        // for Pag...
#include "model/XojPage.h"                                        // for Xoj...
#include "util/Util.h"                                            // for exe...
#include "view/DocumentView.h"                                    // for Doc...
#include "view/LayerView.h"                                       // for Lay...
#include "view/View.h"                                            // for Con...
#include "view/background/BackgroundFlags.h"                      // for BAC...

PreviewJob::PreviewJob(SidebarPreviewBaseEntry* sidebar): sidebarPreview(sidebar) {
    if (sidebar) {
        this->params = {
                std::max(1, sidebar->imageWidth),
                std::max(1, sidebar->imageHeight),
                std::max(1, sidebar->DPIscaling),
                sidebar->getPreviewZoom(),
                sidebar->targetRecolor(),
                sidebar->getRenderType(),
                sidebar->getLayer(),
                sidebar->sidebar->getCache(),
        };
    }
}

PreviewJob::~PreviewJob() { this->sidebarPreview = nullptr; }

void PreviewJob::onDelete() { this->sidebarPreview = nullptr; }

auto PreviewJob::getSource() -> void* { return this->sidebarPreview; }

auto PreviewJob::getType() -> JobType { return JOB_TYPE_PREVIEW; }

void PreviewJob::initGraphics() {
    const auto w = this->params.imageWidth;
    const auto h = this->params.imageHeight;
    const auto DPIscaling = this->params.dpiScale;
    buffer.reset(cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w * DPIscaling, h * DPIscaling), xoj::util::adopt);
    cairo_surface_set_device_scale(buffer.get(), DPIscaling, DPIscaling);
    cr.reset(cairo_create(buffer.get()), xoj::util::adopt);
    const double zoom = this->params.zoom;
    cairo_scale(cr.get(), zoom, zoom);
}

void PreviewJob::finishPaint() {
    // The context holds a reference: the surface is to be released by the UI thread only
    this->cr.reset();
    SidebarPreviewBaseEntry::Miniature previous;
    {
        auto lock = std::lock_guard(this->sidebarPreview->drawingMutex);
        previous = std::exchange(this->sidebarPreview->miniature,
                                 {std::move(this->buffer), this->params.recolor, this->params.dpiScale});
    }
    // GTK may still hold a render node that was painted from the old picture
    Util::releaseInUiThread(std::move(previous.surface));
    Util::execInUiThread([btn = this->sidebarPreview->button]() { gtk_widget_queue_draw(btn.get()); });
}

bool PreviewJob::drawPage() {
    Document& doc = *this->sidebarPreview->sidebar->getControl()->getDocument();
    xoj::view::PdfPart pdf;
    bool drawn = false;
    const bool finished = xoj::drawWithPdf(
            doc, this->params.pdfCache, pdf,
            [&]() -> std::optional<xoj::view::PdfPartRequest> {
                auto flags = xoj::view::BACKGROUND_SHOW_ALL;
                if (this->params.type != RENDER_TYPE_PAGE_PREVIEW) {
                    if (this->params.type == RENDER_TYPE_PAGE_LAYER && this->params.layer != 0) {
                        return std::nullopt;
                    }
                    flags.forceVisible = xoj::view::FORCE_VISIBLE;
                }
                xoj::util::CairoSaveGuard const saveGuard(cr.get());
                clipToPage();
                return xoj::view::PdfPartRequest::of(*this->sidebarPreview->page, cr.get(), flags);
            },
            [&] { drawn = drawLocked(pdf); },
            [this](const std::function<void()>& work) { return runOutsideLane(work); });
    if (!finished || !drawn) {
        return false;
    }

    if (this->params.recolor) {
        xoj::util::CairoSaveGuard const saveGuard(cr.get());
        this->params.recolor->recolorCurrentCairoRegion(cr.get());
    }
    return true;
}

bool PreviewJob::drawLocked(const xoj::view::PdfPart& pdf) {
    ConstPageRef page = this->sidebarPreview->page;
    DocumentView view;
    view.setPdfPart(&pdf);
    const Layer::Index layer = this->params.layer;

    // The layer can have been deleted since the job was made. Its row is then about to be rebuilt.
    if (layer > page->getLayerCount()) {
        return false;
    }
    clipToPage();  // The page's size is read under the lock too

    auto context = xoj::view::Context::createDefault(cr.get());
    context.highlighterOperator = page->getHighlighterOperator();

    switch (this->params.type) {
        case RENDER_TYPE_PAGE_PREVIEW:
            // render all layers
            view.drawPage(page, cr.get(), true);
            break;

        case RENDER_TYPE_PAGE_LAYER:
            // render single layer
            view.initDrawing(page, cr.get(), true);
            if (layer == 0) {
                auto flags = xoj::view::BACKGROUND_SHOW_ALL;
                flags.forceVisible = xoj::view::FORCE_VISIBLE;
                view.drawBackground(flags);
            } else {
                view.drawBackground(xoj::view::BACKGROUND_FORCE_PAINT_BACKGROUND_COLOR_ONLY);
                const Layer* drawLayer = page->getLayersView()[layer - 1];
                xoj::view::LayerView layerView(drawLayer);
                layerView.draw(context);
            }
            view.finializeDrawing();
            break;

        case RENDER_TYPE_PAGE_LAYERSTACK: {
            // render all layers up to layer
            view.initDrawing(page, cr.get(), true);
            auto flags = xoj::view::BACKGROUND_SHOW_ALL;
            flags.forceVisible = xoj::view::FORCE_VISIBLE;
            view.drawBackground(flags);
            const auto layers = page->getLayersView();
            for (Layer::Index i = 0; i < layer; i++) {
                const Layer* drawLayer = layers[i];
                xoj::view::LayerView layerView(drawLayer);
                layerView.draw(context);
            }
            view.finializeDrawing();
            break;
        }
        default:
            // unknown type
            break;
    }

    return true;
}

void PreviewJob::clipToPage() {
    // Only render within the preview page. Without this, the when preview jobs attempt
    // to clear the display, we fill a region larger than the inside of the preview page!
    cairo_rectangle(cr.get(), 0, 0, this->sidebarPreview->page->getWidth(), this->sidebarPreview->page->getHeight());
    cairo_clip(cr.get());
}

void PreviewJob::run() {
    if (this->sidebarPreview == nullptr) {
        return;
    }

    initGraphics();
    if (drawPage()) {
        finishPaint();
    }
}
