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
                    {
                        std::lock_guard lock(entry->drawingMutex);
                        entry->buffer.reset();
                    }
                    entry->repaint();
                }
            }),
            this);
}

SidebarPreviewBaseEntry::~SidebarPreviewBaseEntry() {
    if (this->scaleNotifyId != 0 && this->button) {
        g_signal_handler_disconnect(this->button.get(), this->scaleNotifyId);
        this->scaleNotifyId = 0;
    }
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
    if (!this->sidebar->isDisplayed()) {
        this->needsRepaint = true;
        return;
    }
    this->needsRepaint = false;
    sidebar->getControl()->getScheduler()->addRepaintSidebar(this);
}

void SidebarPreviewBaseEntry::repaintIfDirty() {
    if (this->needsRepaint) {
        this->repaint();
    }
}

double SidebarPreviewBaseEntry::getPreviewZoom() const { return sidebar->getZoom(); }

GtkWidget* SidebarPreviewBaseEntry::createThumbnailCopy(double scale) {
    struct Copy {
        xoj::util::CairoSurfaceSPtr surface;
        double scale;
    };
    auto* copy = new Copy{nullptr, scale};
    {
        std::lock_guard lock(this->drawingMutex);
        copy->surface = this->buffer;
    }
    GtkWidget* area = gtk_drawing_area_new();
    gtk_widget_set_size_request(area, std::max(1, floor_cast<int>(this->imageWidth * scale)),
                                std::max(1, floor_cast<int>(this->imageHeight * scale)));
    gtk_drawing_area_set_draw_func(
            GTK_DRAWING_AREA(area),
            +[](GtkDrawingArea*, cairo_t* cr, int, int, gpointer d) {
                auto* copy = static_cast<Copy*>(d);
                if (copy->surface) {
                    cairo_scale(cr, copy->scale, copy->scale);
                    cairo_set_source_surface(cr, copy->surface.get(), 0, 0);
                } else {
                    cairo_set_source_rgb(cr, 1, 1, 1);
                }
                cairo_paint(cr);
            },
            copy, +[](gpointer d) { delete static_cast<Copy*>(d); });
    return area;
}

void SidebarPreviewBaseEntry::drawLoadingPage() {
    const int w = std::max(1, this->imageWidth);
    const int h = std::max(1, this->imageHeight);
    const int scale = std::max(1, this->DPIscaling);
    this->buffer.reset(cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w * scale, h * scale), xoj::util::adopt);
    cairo_surface_set_device_scale(this->buffer.get(), scale, scale);
    this->bufferDpiScale = scale;
    this->bufferRecolor.reset();

    cairo_t* cr2 = cairo_create(this->buffer.get());
    cairo_set_source_rgba(cr2, 1.0, 1.0, 1.0, 0.92);
    cairo_rectangle(cr2, 0, 0, w, h);
    cairo_fill(cr2);
    cairo_destroy(cr2);
}

void SidebarPreviewBaseEntry::paint(cairo_t* cr) {
    const int currentScale = std::max(1, gtk_widget_get_scale_factor(this->button.get()));
    if (currentScale != this->DPIscaling) {
        this->DPIscaling = currentScale;
    }

    const auto& recolorParams = sidebar->getControl()->getSettings()->getRecolorParameters();
    const auto targetRecolor =
            recolorParams.recolorizeSidebarMiniatures ? std::make_optional(recolorParams.recolor) : std::nullopt;

    bool doRepaint = false;
    bool needsInlineRecolorFallback = false;
    {
        std::lock_guard lock(this->drawingMutex);
        if (!this->buffer) {
            drawLoadingPage();
            doRepaint = true;
        } else if (this->needsRepaint || this->bufferDpiScale != this->DPIscaling ||
                   this->bufferRecolor != targetRecolor) {
            doRepaint = true;
        }

        needsInlineRecolorFallback = targetRecolor.has_value() && !this->bufferRecolor.has_value();
        cairo_set_source_surface(cr, this->buffer.get(), 0, 0);
        cairo_paint(cr);
    }

    if (needsInlineRecolorFallback) {
        // Fallback while waiting for the background PreviewJob to deliver a pre-recolored buffer
        xoj::util::CairoSaveGuard const saveGuard(cr);
        cairo_rectangle(cr, 0, 0, this->imageWidth, this->imageHeight);
        cairo_clip(cr);
        targetRecolor->recolorCurrentCairoRegion(cr);
    }

    if (doRepaint) {
        this->repaint();
    }
}

void SidebarPreviewBaseEntry::updateSize() {
    this->DPIscaling = std::max(1, gtk_widget_get_scale_factor(this->button.get()));

    const double zoom = getPreviewZoom();
    this->imageWidth = std::max(1, std::min(floor_cast<int>(page->getWidth() * zoom), MAX_MINIATURE_SIZE));
    this->imageHeight = std::max(1, std::min(floor_cast<int>(page->getHeight() * zoom), MAX_MINIATURE_SIZE));
    gtk_widget_set_size_request(this->button.get(), imageWidth, imageHeight);
}

auto SidebarPreviewBaseEntry::getWidget() const -> GtkWidget* { return this->button.get(); }

auto SidebarPreviewBaseEntry::getWidth() const -> int { return imageWidth; }

auto SidebarPreviewBaseEntry::getHeight() const -> int { return imageHeight; }
