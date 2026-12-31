#include "SidebarPreviewBaseEntry.h"

#include <algorithm>  // for max, min
#include <optional>   // for optional

#include <glib-object.h>  // for G_CALLBACK, g_object_ref
#include <gtk/gtk.h>      //

#include "control/Control.h"                // for Control
#include "control/jobs/XournalScheduler.h"  // for XournalScheduler
#include "control/settings/Settings.h"      // for Settings
#include "gui/Shadow.h"                     // for Shadow
#include "model/XojPage.h"                  // for XojPage
#include "util/Color.h"                     // for cairo_set_source_rgbi
#include "util/i18n.h"                      // for _
#include "util/safe_casts.h"                // for floor_cast
#include "view/background/BackgroundFlags.h"  // for FORCE_VISIBLE
#include "view/background/BackgroundView.h"   // for BackgroundView

#include "SidebarPreviewBase.h"  // for SidebarPreviewBase

static constexpr int MAX_MINIATURE_SIZE = 500;  ///< in pixels - avoid things going very wrong when pages are huge

SidebarPreviewBaseEntry::SidebarPreviewBaseEntry(SidebarPreviewBase* sidebar, const PageRef& page):
        sidebar(sidebar), page(page), button(gtk_drawing_area_new(), xoj::util::adopt) {

    updateSize();
    gtk_widget_set_cursor_from_name(this->button.get(), "pointer");
    gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(this->button.get()), drawCallback, this, nullptr);

    this->scaleNotifyId = g_signal_connect(
            this->button.get(), "notify::scale-factor", G_CALLBACK(+[](GObject* obj, GParamSpec*, gpointer self) {
                auto* entry = static_cast<SidebarPreviewBaseEntry*>(self);
                if (!gtk_widget_get_root(GTK_WIDGET(obj))) {
                    return;
                }
                const int newScale = std::max(1, gtk_widget_get_scale_factor(GTK_WIDGET(obj)));
                if (newScale != entry->DPIscaling) {
                    entry->DPIscaling = newScale;
                    // A picture of the old scale stays until the new one is rendered. A new widget has the scale 1
                    // until it is in a window: its picture may have been taken over and be right already
                    const Miniature shown = entry->getMiniature();
                    if (shown.dpiScale != newScale || !entry->picture->isUpToDate(shown)) {
                        entry->repaint();
                    }
                }
            }),
            this);
    this->picture->setWidget(this->button.get());
}

SidebarPreviewBaseEntry::~SidebarPreviewBaseEntry() {
    if (this->scaleNotifyId != 0 && this->button) {
        g_signal_handler_disconnect(this->button.get(), this->scaleNotifyId);
        this->scaleNotifyId = 0;
    }
    this->picture->setWidget(nullptr);
    this->sidebar->getControl()->getScheduler()->removeSidebar(this);
}

void SidebarPreviewBaseEntry::drawCallback(GtkDrawingArea* /*area*/, cairo_t* cr, int /*width*/, int /*height*/,
                                           gpointer userData) {
    static_cast<SidebarPreviewBaseEntry*>(userData)->paint(cr);
}

void SidebarPreviewBaseEntry::setSelected(bool selected) {
    if (this->selected == selected) {
        return;
    }
    this->selected = selected;

    gtk_widget_queue_draw(this->button.get());
}

void SidebarPreviewBaseEntry::repaint() {
    this->picture->contentChanged();
    orderPicture();
}

void SidebarPreviewBaseEntry::orderPicture() {
    if (!this->sidebar->isDisplayed()) {
        this->needsRepaint = true;
        return;
    }
    this->needsRepaint = false;
    sidebar->getControl()->getScheduler()->addRepaintSidebar(this);
}

void SidebarPreviewBaseEntry::repaintIfDirty() {
    if (this->needsRepaint) {
        orderPicture();
    }
}

double SidebarPreviewBaseEntry::getPreviewZoom() const { return sidebar->getZoom(); }

std::optional<Recolor> SidebarPreviewBaseEntry::targetRecolor() const {
    const auto& params = sidebar->getControl()->getSettings()->getRecolorParameters();
    return params.recolorizeSidebarMiniatures ? std::make_optional(params.recolor) : std::nullopt;
}

bool SidebarPreviewBaseEntry::fits(const Miniature& miniature) const {
    return (!miniature.recolor || miniature.recolor == targetRecolor()) &&
           cairo_image_surface_get_width(miniature.surface.get()) == this->imageWidth * miniature.dpiScale &&
           cairo_image_surface_get_height(miniature.surface.get()) == this->imageHeight * miniature.dpiScale;
}

void SidebarPreviewBaseEntry::restoreMiniature(Miniature previous) {
    if (previous.surface && fits(previous)) {
        this->picture->setPlaceholder(std::move(previous));
        this->needsRepaint = true;
    }
}

void SidebarPreviewBaseEntry::takePicture(const std::shared_ptr<SidebarPreviewPicture>& earlier) {
    const Miniature shown = earlier->get();
    if (shown.surface && !fits(shown)) {
        return;
    }
    this->picture->setWidget(nullptr);
    this->picture = earlier;
    this->picture->setWidget(this->button.get());
    // An old one, or none yet: a job may still be about to finish it, or was taken from the queue
    this->needsRepaint = !this->picture->isUpToDate(shown);
}

void SidebarPreviewBaseEntry::paintMiniature(cairo_t* cr, const Miniature& miniature,
                                             const std::optional<Recolor>& recolor, int width, int height) {
    cairo_set_source_surface(cr, miniature.surface.get(), 0, 0);
    cairo_paint(cr);

    if (recolor && !miniature.recolor) {
        // Fallback while waiting for the background PreviewJob to deliver a pre-recolored buffer
        xoj::util::CairoSaveGuard const saveGuard(cr);
        cairo_rectangle(cr, 0, 0, width, height);
        cairo_clip(cr);
        recolor->recolorCurrentCairoRegion(cr);
    }
}

GtkWidget* SidebarPreviewBaseEntry::createThumbnailCopy(double scale) {
    struct Copy {
        Miniature miniature;
        std::optional<Recolor> recolor;
        int width;
        int height;
        double scale;
    };
    if (!getMiniature().surface) {
        drawLoadingPage();
    }
    auto* copy = new Copy{getMiniature(), targetRecolor(), this->imageWidth, this->imageHeight, scale};
    GtkWidget* area = gtk_drawing_area_new();
    gtk_widget_set_size_request(area, std::max(1, floor_cast<int>(this->imageWidth * scale)),
                                std::max(1, floor_cast<int>(this->imageHeight * scale)));
    gtk_drawing_area_set_draw_func(
            GTK_DRAWING_AREA(area),
            +[](GtkDrawingArea*, cairo_t* cr, int, int, gpointer d) {
                auto* copy = static_cast<Copy*>(d);
                cairo_scale(cr, copy->scale, copy->scale);
                paintMiniature(cr, copy->miniature, copy->recolor, copy->width, copy->height);
            },
            copy, +[](gpointer d) { delete static_cast<Copy*>(d); });
    return area;
}

void SidebarPreviewBaseEntry::drawLoadingPage() {
    const int w = std::max(1, this->imageWidth);
    const int h = std::max(1, this->imageHeight);
    const int scale = std::max(1, this->DPIscaling);
    xoj::util::CairoSurfaceSPtr surface(cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w * scale, h * scale),
                                        xoj::util::adopt);
    cairo_surface_set_device_scale(surface.get(), scale, scale);

    xoj::util::CairoSPtr cr(cairo_create(surface.get()), xoj::util::adopt);
    cairo_scale(cr.get(), getPreviewZoom(), getPreviewZoom());
    // The layer previews show the background also when the page hides it
    const auto visibility =
            getRenderType() == RENDER_TYPE_PAGE_PREVIEW ? xoj::view::USE_DOCUMENT_VISIBILITY : xoj::view::FORCE_VISIBLE;
    xoj::view::BackgroundView::drawPaper(cr.get(), this->page, visibility);

    this->picture->setPlaceholder({std::move(surface), std::nullopt, scale, 0});
    this->needsRepaint = true;
}

void SidebarPreviewBaseEntry::paint(cairo_t* cr) {
    const int currentScale = std::max(1, gtk_widget_get_scale_factor(this->button.get()));
    if (currentScale != this->DPIscaling) {
        this->DPIscaling = currentScale;
    }

    if (!getMiniature().surface) {
        drawLoadingPage();
    }
    const Miniature shown = getMiniature();
    const auto recolor = targetRecolor();
    paintMiniature(cr, shown, recolor, this->imageWidth, this->imageHeight);

    if (this->picture->isUpToDate(shown)) {
        this->needsRepaint = false;  // The job of an earlier entry has finished it
    }
    if (this->needsRepaint || shown.dpiScale != this->DPIscaling || shown.recolor != recolor) {
        orderPicture();
    }
}

auto SidebarPreviewBaseEntry::imageSize(const XojPage& page, double zoom) -> xoj::widgets::FlowLayout::Size {
    return {std::max(1, std::min(floor_cast<int>(page.getWidth() * zoom), MAX_MINIATURE_SIZE)),
            std::max(1, std::min(floor_cast<int>(page.getHeight() * zoom), MAX_MINIATURE_SIZE))};
}

void SidebarPreviewBaseEntry::updateSize() {
    this->DPIscaling = std::max(1, gtk_widget_get_scale_factor(this->button.get()));

    const auto size = imageSize(*this->page, getPreviewZoom());
    this->imageWidth = size.width;
    this->imageHeight = size.height;
    gtk_widget_set_size_request(this->button.get(), imageWidth, imageHeight);
}

auto SidebarPreviewBaseEntry::getWidget() const -> GtkWidget* { return this->button.get(); }

auto SidebarPreviewBaseEntry::getWidth() const -> int { return imageWidth; }

auto SidebarPreviewBaseEntry::getHeight() const -> int { return imageHeight; }
