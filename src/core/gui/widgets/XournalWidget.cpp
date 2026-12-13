#include "XournalWidget.h"

#include <algorithm>    // for max
#include <cmath>        // for NAN
#include <cstdio>       // for fprintf, stderr
#include <cstdlib>      // for getenv
#include <deque>        // for deque
#include <optional>     // for optional
#include <string_view>  // for string_view
#include <utility>      // for exchange, move
#include <vector>       // for vector

#include <cairo.h>     // for cairo_restore, cairo_save
#include <gdk/gdk.h>   // for GdkRectangle, gdk_rectangle_intersect
#include <graphene.h>  // for graphene_rect_t, GRAPHENE_RECT_INIT

#include "control/Control.h"                // for Control
#include "control/settings/Settings.h"      // for Settings
#include "control/tools/EditSelection.h"    // for EditSelection
#include "gui/Layout.h"                     // for Layout
#include "gui/LegacyRedrawable.h"           // for Redrawable
#include "gui/PageView.h"                   // for XojPageView
#include "gui/Shadow.h"                     // for Shadow
#include "gui/XournalView.h"                // for XournalView
#include "gui/inputdevices/InputContext.h"  // for InputContext
#include "gui/scroll/ScrollHandling.h"      // for ScrollHandling
#include "util/Color.h"                     // for cairo_set_source_rgbi
#include "util/Rectangle.h"                 // for Rectangle
#include "util/raii/CairoWrappers.h"        // for CairoSPtr, CairoSurfaceSPtr, CairoRegionSPtr
#include "util/raii/GObjectSPtr.h"          // for GObjectSPtr

#include "config-debug.h"  // for DEBUG_DRAW_WIDGET

/*
 * Declares:
 *      static void gtk_xournal_class_init(GtkXournalClass*);
 *      static void gtk_xournal_init(GtkXournal*);
 * Defines
 *      gtk_xournal_parent_class (pointer to GtkWidgetClass instance)
 *      GType gtk_xournal_get_type();
 */
G_DEFINE_TYPE_WITH_CODE(GtkXournal, gtk_xournal, GTK_TYPE_WIDGET, G_IMPLEMENT_INTERFACE(GTK_TYPE_SCROLLABLE, NULL))

static void gtk_xournal_measure(GtkWidget* widget, GtkOrientation orientation, int for_size, int* minimum, int* natural,
                                int* minimum_baseline, int* natural_baseline);
static void gtk_xournal_size_allocate(GtkWidget* widget, int width, int height, int baseline);
static void gtk_xournal_snapshot(GtkWidget* widget, GtkSnapshot* snapshot);
static void gtk_xournal_dispose(GObject* object);
static void gtk_xournal_unmap(GtkWidget* widget);
static void gtk_xournal_css_changed(GtkWidget* widget, GtkCssStyleChange* change);
static void gtk_xournal_system_setting_changed(GtkWidget* widget, GtkSystemSetting setting);

static void gtk_xournal_set_property(GObject* object, guint prop_id, const GValue* value, GParamSpec* pspec);
static void gtk_xournal_get_property(GObject* object, guint prop_id, GValue* value, GParamSpec* pspec);

// Viewport tiles cache the composited canvas, including effects such as the highlighter's multiply
// operator and the text cursor's difference operator. Both need to see the underlying page pixels.
struct GtkXournalTileCache {
    static constexpr int tileSize = 128;

    int width = 0;
    int height = 0;
    int scale = 0;
    double scrollX = 0;
    double scrollY = 0;
    bool fullRepaint = false;
    // Everything but the canvas content (pages, strokes...) that the canvas painting depends on. The tiles are
    // thrown away when it changes, as nothing reports those changes through the damage API.
    struct PaintInputs {
        bool showPageShadow = false;
        uint32_t borderColor = 0;
        uint32_t backgroundColor = 0;
        bool operator==(const PaintInputs& o) const = default;
    } paintInputs;
    xoj::util::CairoRegionSPtr damage{cairo_region_create(), xoj::util::adopt};
    using TileRef = xoj::util::GObjectSPtr<GdkTexture>;
    std::vector<TileRef> tiles;

    /// Forget the cached tiles: the next frame goes through the single-node path
    void invalidate() {
        tiles.clear();
        fullRepaint = true;
    }
};

struct GtkXournalPerfState {
    struct MotionSample {
        gint64 dispatchUs;
        gint64 eventUs;
        gint64 handlerUs;
    };

    struct Frame {
        gint64 counter = 0;
        gint64 startUs = 0;
        gint64 snapshotStartUs = 0;
        gint64 snapshotEndUs = 0;
        gint64 afterPaintUs = 0;
        int width = 0;
        int height = 0;
        int scale = 1;
        size_t pages = 0;
        size_t texturesUpdated = 0;
        gint64 rasterPixels = 0;
        const char* renderer = "unknown";
        std::vector<MotionSample> motion;
    };

    GdkFrameClock* clock = nullptr;
    Frame frame;
    std::vector<MotionSample> motion;
    std::deque<Frame> pendingFrames;
    bool wayland = false;

    void flushCompleted(bool force = false) {
        while (!pendingFrames.empty()) {
            const auto& f = pendingFrames.front();
            auto* timings = gdk_frame_clock_get_timings(clock, f.counter);
            if (!force && timings && !gdk_frame_timings_get_complete(timings) && pendingFrames.size() <= 8) {
                break;
            }

            const gint64 actualUs = timings ? gdk_frame_timings_get_presentation_time(timings) : 0;
            const gint64 predictedUs = timings ? gdk_frame_timings_get_predicted_presentation_time(timings) : 0;
            const gint64 presentUs = actualUs > 0 ? actualUs : predictedUs;
            std::fprintf(stderr,
                         "XOJ_PERF frame=%" G_GINT64_FORMAT " w=%d h=%d scale=%d renderer=%s pages=%zu "
                         "tex_up=%zu raster_px=%" G_GINT64_FORMAT " snap_us=%" G_GINT64_FORMAT
                         " post_snapshot_us=%" G_GINT64_FORMAT " paint_us=%" G_GINT64_FORMAT
                         " motion_n=%zu pres_actual=%d samples=",
                         f.counter, f.width, f.height, f.scale, f.renderer, f.pages, f.texturesUpdated, f.rasterPixels,
                         f.snapshotEndUs - f.snapshotStartUs, f.afterPaintUs - f.snapshotEndUs,
                         f.afterPaintUs - f.startUs, f.motion.size(), actualUs > 0);
            // Each sample reports event-to-present, dispatch-to-present and handler time, in microseconds.
            for (const auto& sample: f.motion) {
                std::fprintf(stderr, "%" G_GINT64_FORMAT ":%" G_GINT64_FORMAT ":%" G_GINT64_FORMAT ",",
                             presentUs && sample.eventUs ? presentUs - sample.eventUs : -1,
                             presentUs ? presentUs - sample.dispatchUs : -1, sample.handlerUs);
            }
            std::fputc('\n', stderr);
            pendingFrames.pop_front();
        }
    }

    void detachClock() {
        if (clock) {
            flushCompleted(true);
            g_signal_handlers_disconnect_by_data(clock, this);
            g_clear_object(&clock);
        }
        motion.clear();
    }

    ~GtkXournalPerfState() { detachClock(); }
};

bool gtk_xournal_perf_enabled() {
    static const auto* value = std::getenv("XOJ_PERF");
    return value && std::string_view(value) == "1";
}

void gtk_xournal_perf_record_motion(GtkWidget* widget, guint32 eventTimeMs, gint64 dispatchUs, gint64 handlerUs) {
    auto* perf = GTK_XOURNAL(widget)->perf;
    if (!perf) {
        return;
    }

    // The Wayland compositor may use monotonic milliseconds with a 32-bit wrap. Only use timestamps
    // consistent with that clock. The dispatch timestamp is available on every backend.
    const auto ageMs = static_cast<guint32>(dispatchUs / 1000) - eventTimeMs;
    const gint64 eventUs = perf->wayland && eventTimeMs && ageMs < 10000 ? (dispatchUs / 1000 - ageMs) * 1000 : 0;
    perf->motion.push_back({dispatchUs, eventUs, handlerUs});
}

static void gtk_xournal_perf_attach_clock(GtkXournal* xoj) {
    auto& perf = *xoj->perf;
    if (auto* clock = gtk_widget_get_frame_clock(GTK_WIDGET(xoj))) {
        perf.clock = GDK_FRAME_CLOCK(g_object_ref(clock));
        perf.wayland = g_type_is_a(G_OBJECT_TYPE(gtk_widget_get_display(GTK_WIDGET(xoj))),
                                   g_type_from_name("GdkWaylandDisplay"));
        g_signal_connect(clock, "before-paint", G_CALLBACK(+[](GdkFrameClock* clock, gpointer data) {
                             auto& perf = *static_cast<GtkXournalPerfState*>(data);
                             perf.flushCompleted();
                             perf.frame = {};
                             perf.frame.counter = gdk_frame_clock_get_frame_counter(clock);
                             perf.frame.startUs = g_get_monotonic_time();
                         }),
                         &perf);
        g_signal_connect(clock, "after-paint", G_CALLBACK(+[](GdkFrameClock*, gpointer data) {
                             auto& perf = *static_cast<GtkXournalPerfState*>(data);
                             if (perf.frame.snapshotEndUs) {
                                 perf.frame.afterPaintUs = g_get_monotonic_time();
                                 perf.pendingFrames.push_back(std::move(perf.frame));
                             }
                             perf.flushCompleted();
                         }),
                         &perf);
    }
}

auto gtk_xournal_new(XournalView* view, InputContext* inputContext, GtkAdjustment* vadj, GtkAdjustment* hadj)
        -> GtkWidget* {
    GtkXournal* xoj = GTK_XOURNAL(g_object_new(gtk_xournal_get_type(), nullptr));
    xoj->view = view;
    xoj->scrollHandling = inputContext->getScrollHandling();
    xoj->layout = new Layout(view, inputContext->getScrollHandling());
    xoj->selection = nullptr;
    xoj->input = inputContext;

    // Scrollable interface
    xoj->vadjustment = GTK_ADJUSTMENT(g_object_ref(vadj));
    xoj->hadjustment = GTK_ADJUSTMENT(g_object_ref(hadj));
    xoj->vscroll_policy = GTK_SCROLL_NATURAL;
    xoj->hscroll_policy = GTK_SCROLL_NATURAL;
    xoj->tileCache = new GtkXournalTileCache();
    xoj->perf = gtk_xournal_perf_enabled() ? new GtkXournalPerfState() : nullptr;

    if (xoj->perf) {
        g_signal_connect(xoj, "map",
                         G_CALLBACK(+[](GtkWidget* w, gpointer) { gtk_xournal_perf_attach_clock(GTK_XOURNAL(w)); }),
                         nullptr);
        g_signal_connect(xoj, "unmap", G_CALLBACK(+[](GtkWidget* w, gpointer) {
                             if (auto* perf = GTK_XOURNAL(w)->perf) {
                                 perf->detachClock();
                             }
                         }),
                         nullptr);
    }

    g_signal_connect(xoj, "notify::scale-factor", G_CALLBACK(+[](GtkWidget* w, GParamSpec*, gpointer) {
                         auto* self = GTK_XOURNAL(w);
                         if (!self->view || !gtk_widget_get_root(w)) {
                             return;
                         }
                         for (const auto& pv: self->view->getViewPages()) {
                             if (pv->isVisible()) {
                                 pv->rerenderPage();
                             } else {
                                 pv->deleteViewBuffer();
                             }
                         }
                         gtk_xournal_repaint(w);
                     }),
                     nullptr);

    return GTK_WIDGET(xoj);
}

enum { PROP_0, PROP_HADJUSTMENT, PROP_VADJUSTMENT, PROP_HSCROLL_POLICY, PROP_VSCROLL_POLICY };

static void gtk_xournal_class_init(GtkXournalClass* cptr) {
    auto* widget_class = reinterpret_cast<GtkWidgetClass*>(cptr);

    widget_class->measure = gtk_xournal_measure;
    widget_class->size_allocate = gtk_xournal_size_allocate;
    widget_class->snapshot = gtk_xournal_snapshot;
    widget_class->unmap = gtk_xournal_unmap;
    widget_class->css_changed = gtk_xournal_css_changed;
    widget_class->system_setting_changed = gtk_xournal_system_setting_changed;

    G_OBJECT_CLASS(cptr)->dispose = gtk_xournal_dispose;

    // Scrollable interface
    G_OBJECT_CLASS(cptr)->set_property = gtk_xournal_set_property;
    G_OBJECT_CLASS(cptr)->get_property = gtk_xournal_get_property;
    g_object_class_override_property(G_OBJECT_CLASS(cptr), PROP_HADJUSTMENT, "hadjustment");
    g_object_class_override_property(G_OBJECT_CLASS(cptr), PROP_VADJUSTMENT, "vadjustment");
    g_object_class_override_property(G_OBJECT_CLASS(cptr), PROP_HSCROLL_POLICY, "hscroll-policy");
    g_object_class_override_property(G_OBJECT_CLASS(cptr), PROP_VSCROLL_POLICY, "vscroll-policy");
}

auto gtk_xournal_get_visible_area(GtkWidget* widget, const XojPageView* p) -> xoj::util::Rectangle<double>* {
    if (!p || !p->isVisible()) {
        return nullptr;
    }

    g_return_val_if_fail(widget != nullptr, nullptr);
    g_return_val_if_fail(GTK_IS_XOURNAL(widget), nullptr);

    GtkXournal* xournal = GTK_XOURNAL(widget);

    // The widget can outlive its XournalView (and be disposed) while the window is being torn down
    GtkAdjustment* vadj = xournal->vadjustment;
    GtkAdjustment* hadj = xournal->hadjustment;
    if (!xournal->view || !vadj || !hadj) {
        return nullptr;
    }

    GdkRectangle r2;
    r2.x = static_cast<int>(gtk_adjustment_get_value(hadj));
    r2.y = static_cast<int>(gtk_adjustment_get_value(vadj));
    r2.width = static_cast<int>(gtk_adjustment_get_page_size(hadj));
    r2.height = static_cast<int>(gtk_adjustment_get_page_size(vadj));

    GdkRectangle r1;
    auto pos = p->getPixelPosition();
    r1.x = pos.x;
    r1.y = pos.y;
    r1.width = p->getDisplayWidth();
    r1.height = p->getDisplayHeight();

    GdkRectangle r3 = {0, 0, 0, 0};
    gdk_rectangle_intersect(&r1, &r2, &r3);

    if (r3.width == 0 && r3.height == 0) {
        return nullptr;
    }

    r3.x -= r1.x;
    r3.y -= r1.y;

    double zoom = xournal->view->getZoom();

    if (r3.x < 0 || r3.y < 0) {
        g_warning("XournalWidget:gtk_xournal_get_visible_area: intersection rectangle coordinates are negative which "
                  "should never happen");
    }

    return new xoj::util::Rectangle<double>(std::max(r3.x, 0) / zoom, std::max(r3.y, 0) / zoom, r3.width / zoom,
                                            r3.height / zoom);
}

auto gtk_xournal_get_layout(GtkWidget* widget) -> Layout* {
    g_return_val_if_fail(widget != nullptr, nullptr);
    g_return_val_if_fail(GTK_IS_XOURNAL(widget), nullptr);

    GtkXournal* xournal = GTK_XOURNAL(widget);
    return xournal->layout;
}

static void gtk_xournal_init(GtkXournal* xournal) {
    GtkWidget* widget = GTK_WIDGET(xournal);

    gtk_widget_set_can_focus(widget, true);
    gtk_widget_set_focusable(widget, true);
    gtk_widget_set_hexpand(widget, true);
    gtk_widget_set_vexpand(widget, true);
}

static void gtk_xournal_measure(GtkWidget* widget, GtkOrientation orientation, int /*for_size*/, int* minimum,
                                int* natural, int* minimum_baseline, int* natural_baseline) {
    g_return_if_fail(GTK_IS_XOURNAL(widget));
    GtkXournal* xournal = GTK_XOURNAL(widget);

    // No layout (or no view to compute it) once the widget has been detached from its XournalView
    const int size = !xournal->layout || !xournal->view ? 0 :
                     (orientation == GTK_ORIENTATION_HORIZONTAL)  ? xournal->layout->getMinimalPixelWidth() :
                                                                    xournal->layout->getMinimalPixelHeight();
    if (minimum) {
        *minimum = size;
    }
    if (natural) {
        *natural = size;
    }
    if (minimum_baseline) {
        *minimum_baseline = -1;
    }
    if (natural_baseline) {
        *natural_baseline = -1;
    }
}

/**
 * This method is called while scrolling or after the XournalWidget size has changed
 */
static void gtk_xournal_size_allocate(GtkWidget* widget, int width, int height, int baseline) {
    g_return_if_fail(widget != nullptr);
    g_return_if_fail(GTK_IS_XOURNAL(widget));

    GTK_WIDGET_CLASS(gtk_xournal_parent_class)->size_allocate(widget, width, height, baseline);

    for (GtkWidget* child = gtk_widget_get_first_child(widget); child != nullptr;
         child = gtk_widget_get_next_sibling(child)) {
        if (GTK_IS_POPOVER(child)) {
            gtk_popover_present(GTK_POPOVER(child));
        }
    }

    GtkXournal* xournal = GTK_XOURNAL(widget);

    if (xournal->hadjustment) {
        gtk_adjustment_set_page_size(xournal->hadjustment, width);
    }
    if (xournal->vadjustment) {
        gtk_adjustment_set_page_size(xournal->vadjustment, height);
    }

    if (auto* layout = gtk_xournal_get_layout(widget); layout && xournal->view) {
        layout->recomputeCenteringPadding(width, height);
    }
}

static void gtk_xournal_draw_shadow(GtkXournal* xournal, cairo_t* cr, int left, int top, int width, int height,
                                    bool selected) {
    Settings* settings = xournal->view->getControl()->getSettings();
    bool showShadow = settings->isShowPageShadow();
    if (selected) {
        if (showShadow) {
            Shadow::drawShadow(cr, left - 2, top - 2, width + 4, height + 4);
        }

        // Draw border
        Util::cairo_set_source_rgbi(cr, settings->getBorderColor());
        cairo_set_line_width(cr, 2.0);
        cairo_set_line_cap(cr, CAIRO_LINE_CAP_SQUARE);
        cairo_set_line_join(cr, CAIRO_LINE_JOIN_MITER);

        cairo_rectangle(cr, left - 1, top - 1, width + 2, height + 2);
        cairo_stroke(cr);
    } else if (showShadow) {
        Shadow::drawShadow(cr, left, top, width, height);
    }
}

void gtk_xournal_repaint(GtkWidget* widget) {
    g_return_if_fail(widget != nullptr);
    g_return_if_fail(GTK_IS_XOURNAL(widget));

    // The tile cache is gone once the widget is disposed: nothing left to repaint
    if (auto* cache = GTK_XOURNAL(widget)->tileCache) {
        cache->fullRepaint = true;
        gtk_widget_queue_draw(widget);
    }
}

void gtk_xournal_repaint_area(GtkWidget* widget, int x1, int y1, int x2, int y2) {
    g_return_if_fail(widget != nullptr);
    g_return_if_fail(GTK_IS_XOURNAL(widget));

    Range rg(x1, y1, x2, y2);
    if (!rg.isValid()) {
        return;
    }

    GtkXournal* xournal = GTK_XOURNAL(widget);
    if (!xournal->hadjustment || !xournal->vadjustment || !xournal->tileCache) {
        return;
    }
    const double x = gtk_adjustment_get_value(xournal->hadjustment);
    const double y = gtk_adjustment_get_value(xournal->vadjustment);
    const Range visible(x, y, x + gtk_widget_get_width(widget), y + gtk_widget_get_height(widget));

    // Include the antialiased fringe, even if the page's scroll offset is fractional.
    rg.addPadding(2);
    rg = visible.intersect(rg);
    if (rg.empty()) {
        return;
    }

    const int left = floor_cast<int>(rg.minX - x);
    const int top = floor_cast<int>(rg.minY - y);
    const cairo_rectangle_int_t rect{left, top, ceil_cast<int>(rg.maxX - x) - left, ceil_cast<int>(rg.maxY - y) - top};
    cairo_region_union_rectangle(xournal->tileCache->damage.get(), &rect);
    gtk_widget_queue_draw(widget);
}

static size_t gtk_xournal_paint_canvas(GtkXournal* xournal, cairo_t* cr) {
#ifdef DEBUG_DRAW_WIDGET
    {
        double x1 = NAN, x2 = NAN, y1 = NAN, y2 = NAN;
        cairo_clip_extents(cr, &x1, &y1, &x2, &y2);
        printf("$$$$$$$$$$$$$$$$$$$$$$$$$$$$$$$$$$$$$$$$$$$$$$$$$$$$$$$$$$$$$$$$$$$$$$$$$$$$$$$$$$$$\n\n"
               "      DRAW  %d x %d + (%d ; %d)\n\n"
               "$$$$$$$$$$$$$$$$$$$$$$$$$$$$$$$$$$$$$$$$$$$$$$$$$$$$$$$$$$$$$$&&&&&&&&&&&&&&&&&&&&&&\n",
               round_cast<int>(x2 - x1), round_cast<int>(y2 - y1), round_cast<int>(x1), round_cast<int>(y1));
    }
#endif

    cairo_translate(cr, -gtk_adjustment_get_value(xournal->hadjustment),
                    -gtk_adjustment_get_value(xournal->vadjustment));

    Range clip;
    cairo_clip_extents(cr, &clip.minX, &clip.minY, &clip.maxX, &clip.maxY);

    // Draw background
    Settings* settings = xournal->view->getControl()->getSettings();
    Util::cairo_set_source_rgbi(cr, settings->getBackgroundColor());
    cairo_paint(cr);

    // Add a padding for the shadow of the pages
    clip.addPadding(10);

    const auto& views = xournal->view->getViewPages();
    // Store the pages to release the layout mutex ASAP
    std::vector<std::pair<size_t, xoj::util::Point<int>>> pages;
    xournal->layout->forEachEntriesIntersectingRange(
            clip, [&](size_t index, const Range&, xoj::util::Point<int> pos) { pages.emplace_back(index, pos); });

    bool renderedPage = false;
    for (auto [index, pos]: pages) {
        const auto& pv = views[index];
        int pw = pv->getDisplayWidth();
        int ph = pv->getDisplayHeight();

        gtk_xournal_draw_shadow(xournal, cr, pos.x, pos.y, pw, ph, pv->isSelected());

        cairo_save(cr);
        cairo_translate(cr, pos.x, pos.y);

        pv->paintPage(cr, nullptr);
        renderedPage = renderedPage || pv->hasBuffer();
        cairo_restore(cr);
    }

    if (xournal->selection) {
        cairo_save(cr);
        double zoom = xournal->view->getZoom();

        auto pos = xournal->selection->getView()->getPixelPosition();
        cairo_translate(cr, pos.x, pos.y);

        xournal->selection->paint(cr, zoom);
        cairo_restore(cr);
    }

    std::optional<Recolor> recolor = settings->getRecolorParameters().recolorizeMainView ?
                                             std::make_optional(settings->getRecolorParameters().recolor) :
                                             std::nullopt;

    if (recolor) {
        recolor->recolorCurrentCairoRegion(cr);
    }

    if (renderedPage) {
        xournal->view->getControl()->reportFirstPageRendered();
    }

    return pages.size();
}

static GdkTexture* rasterizeTile(cairo_surface_t* recording, const cairo_rectangle_int_t& rect, int scale) {
    auto* image = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, rect.width * scale, rect.height * scale);
    cairo_surface_set_device_scale(image, scale, scale);
    auto* cr = cairo_create(image);
    cairo_set_source_surface(cr, recording, -rect.x, -rect.y);
    cairo_paint(cr);
    cairo_destroy(cr);
    cairo_surface_flush(image);

    const auto stride = static_cast<gsize>(cairo_image_surface_get_stride(image));
    // Keep the raster alive for GDK. Its pixels are immutable from this point on.
    auto* bytes = g_bytes_new_with_free_func(
            cairo_image_surface_get_data(image), stride * rect.height * scale,
            [](gpointer data) { cairo_surface_destroy(static_cast<cairo_surface_t*>(data)); }, image);
    auto* texture = gdk_memory_texture_new(rect.width * scale, rect.height * scale, GDK_MEMORY_DEFAULT, bytes, stride);
    g_bytes_unref(bytes);
    return texture;
}

static void gtk_xournal_snapshot(GtkWidget* widget, GtkSnapshot* snapshot) {
    auto* xournal = GTK_XOURNAL(widget);
    const int width = gtk_widget_get_width(widget);
    const int height = gtk_widget_get_height(widget);
    if (width <= 0 || height <= 0 || !xournal->hadjustment || !xournal->vadjustment || !xournal->view ||
        !xournal->layout || !xournal->tileCache) {
        return;
    }

    const int scale = gtk_widget_get_scale_factor(widget);
    auto* perf = xournal->perf;
    if (perf) {
        perf->frame.snapshotStartUs = g_get_monotonic_time();
        perf->frame.width = width;
        perf->frame.height = height;
        perf->frame.scale = scale;
        perf->frame.motion = std::exchange(perf->motion, {});
        if (auto* renderer = gtk_native_get_renderer(gtk_widget_get_native(widget))) {
            perf->frame.renderer = G_OBJECT_TYPE_NAME(renderer);
        }
    }

    const double scrollX = gtk_adjustment_get_value(xournal->hadjustment);
    const double scrollY = gtk_adjustment_get_value(xournal->vadjustment);
    auto& cache = *xournal->tileCache;
    auto damage = std::exchange(cache.damage, xoj::util::CairoRegionSPtr{cairo_region_create(), xoj::util::adopt});
    bool fullRepaint = std::exchange(cache.fullRepaint, false);
    const auto* settings = xournal->view->getControl()->getSettings();
    const auto& recolor = settings->getRecolorParameters();

    // The tiles are only reusable if the painting inputs that never go through the damage API are unchanged
    // (e.g. the settings dialog toggling page shadows queues a plain redraw, possibly in the same frame as damage).
    const GtkXournalTileCache::PaintInputs paintInputs{settings->isShowPageShadow(),
                                                       static_cast<uint32_t>(settings->getBorderColor()),
                                                       static_cast<uint32_t>(settings->getBackgroundColor())};
    if (!(paintInputs == cache.paintInputs)) {
        cache.paintInputs = paintInputs;
        fullRepaint = true;
    }

    // Sampling a fractionally scaled surface through integer tiles blurs. Take the tile path only when the surface
    // scale is known (GTK >= 4.12) and equals the widget's integer scale factor.
    bool integerScale = false;
#if GTK_CHECK_VERSION(4, 12, 0)
    if (auto* native = gtk_widget_get_native(widget)) {
        if (auto* surface = gtk_native_get_surface(native)) {
            integerScale = gdk_surface_get_scale(surface) == scale;
        }
    }
#endif

    // Full viewport updates (scroll, resize, layout changes) retain the single-node path. This also
    // keeps fractional-scale sampling and whole-canvas recoloring on the original Cairo path.
    if (fullRepaint || cairo_region_is_empty(damage.get()) || !integerScale || recolor.recolorizeMainView) {
        cache.tiles.clear();
        const auto bounds = GRAPHENE_RECT_INIT(0, 0, static_cast<float>(width), static_cast<float>(height));
        auto* cr = gtk_snapshot_append_cairo(snapshot, &bounds);
        const auto pages = gtk_xournal_paint_canvas(xournal, cr);
        cairo_destroy(cr);
        if (perf) {
            perf->frame.pages = pages;
            perf->frame.rasterPixels = static_cast<gint64>(width) * height * scale * scale;
        }
    } else {
        constexpr int tileSize = GtkXournalTileCache::tileSize;
        const int columns = (width + tileSize - 1) / tileSize;
        const int rows = (height + tileSize - 1) / tileSize;
        if (cache.width != width || cache.height != height || cache.scale != scale || cache.scrollX != scrollX ||
            cache.scrollY != scrollY) {
            cache.tiles.clear();
        }
        cache.width = width;
        cache.height = height;
        cache.scale = scale;
        cache.scrollX = scrollX;
        cache.scrollY = scrollY;
        cache.tiles.resize(static_cast<size_t>(columns) * rows);

        // Record once per snapshot: overlay painters can consume points from the current input batch.
        // Replay into the dirty tiles at device resolution and reuse the other textures.
        const cairo_rectangle_t extents{0, 0, static_cast<double>(width), static_cast<double>(height)};
        xoj::util::CairoSurfaceSPtr recording{cairo_recording_surface_create(CAIRO_CONTENT_COLOR_ALPHA, &extents),
                                              xoj::util::adopt};
        auto* cr = cairo_create(recording.get());
        const auto pages = gtk_xournal_paint_canvas(xournal, cr);
        cairo_destroy(cr);
        if (perf) {
            perf->frame.pages = pages;
        }

        auto needsRaster = [&](const GtkXournalTileCache::TileRef& tile, const cairo_rectangle_int_t& rect) {
            return !tile || cairo_region_contains_rectangle(damage.get(), &rect) != CAIRO_REGION_OVERLAP_OUT;
        };

        // Replaying a recording costs the same whatever the clip. When several tiles are stale (typically the first
        // damaged frame after a full repaint emptied the cache), replay it once into a flat raster and cut the
        // tiles out of that instead of replaying it for every tile.
        size_t staleTiles = 0;
        {
            auto tile = cache.tiles.begin();
            for (int y = 0; y < height; y += tileSize) {
                for (int x = 0; x < width; x += tileSize, ++tile) {
                    const cairo_rectangle_int_t rect{x, y, std::min(tileSize, width - x),
                                                     std::min(tileSize, height - y)};
                    staleTiles += needsRaster(*tile, rect);
                }
            }
        }
        xoj::util::CairoSurfaceSPtr flat;
        cairo_surface_t* source = recording.get();
        if (staleTiles > 1) {
            flat.reset(cairo_image_surface_create(CAIRO_FORMAT_ARGB32, width * scale, height * scale), xoj::util::adopt);
            cairo_surface_set_device_scale(flat.get(), scale, scale);
            auto* flatCr = cairo_create(flat.get());
            cairo_set_source_surface(flatCr, recording.get(), 0, 0);
            cairo_paint(flatCr);
            cairo_destroy(flatCr);
            cairo_surface_flush(flat.get());
            source = flat.get();
        }

        auto tile = cache.tiles.begin();
        for (int y = 0; y < height; y += tileSize) {
            for (int x = 0; x < width; x += tileSize, ++tile) {
                const cairo_rectangle_int_t rect{x, y, std::min(tileSize, width - x), std::min(tileSize, height - y)};
                if (needsRaster(*tile, rect)) {
                    tile->reset(rasterizeTile(source, rect, scale), xoj::util::adopt);
                    if (perf) {
                        ++perf->frame.texturesUpdated;
                        perf->frame.rasterPixels += static_cast<gint64>(rect.width) * rect.height * scale * scale;
                    }
                }
                const auto bounds = GRAPHENE_RECT_INIT(static_cast<float>(x), static_cast<float>(y),
                                                       static_cast<float>(rect.width), static_cast<float>(rect.height));
                gtk_snapshot_append_texture(snapshot, tile->get(), &bounds);
            }
        }
    }

    GTK_WIDGET_CLASS(gtk_xournal_parent_class)->snapshot(widget, snapshot);

    if (perf) {
        perf->frame.snapshotEndUs = g_get_monotonic_time();
    }
}

// Anything that may change how the canvas looks without going through the damage API invalidates the tiles.
static void gtk_xournal_invalidate_tiles(GtkWidget* widget) {
    if (auto* cache = GTK_XOURNAL(widget)->tileCache) {
        cache->invalidate();
    }
}

static void gtk_xournal_unmap(GtkWidget* widget) {
    // Do not keep up to a screenful of textures around while the canvas is hidden
    gtk_xournal_invalidate_tiles(widget);
    GTK_WIDGET_CLASS(gtk_xournal_parent_class)->unmap(widget);
}

static void gtk_xournal_css_changed(GtkWidget* widget, GtkCssStyleChange* change) {
    gtk_xournal_invalidate_tiles(widget);
    GTK_WIDGET_CLASS(gtk_xournal_parent_class)->css_changed(widget, change);
}

static void gtk_xournal_system_setting_changed(GtkWidget* widget, GtkSystemSetting setting) {
    gtk_xournal_invalidate_tiles(widget);
    GTK_WIDGET_CLASS(gtk_xournal_parent_class)->system_setting_changed(widget, setting);
}

static void gtk_xournal_dispose(GObject* object) {
    g_return_if_fail(object != nullptr);
    g_return_if_fail(GTK_IS_XOURNAL(object));
    GtkXournal* xournal = GTK_XOURNAL(object);

    while (GtkWidget* child = gtk_widget_get_first_child(GTK_WIDGET(xournal))) {
        gtk_widget_unparent(child);
    }

    if (xournal->vadjustment) {
        g_object_unref(xournal->vadjustment);
        xournal->vadjustment = nullptr;
    }
    if (xournal->hadjustment) {
        g_object_unref(xournal->hadjustment);
        xournal->hadjustment = nullptr;
    }

    delete xournal->selection;
    xournal->selection = nullptr;

    delete xournal->layout;
    xournal->layout = nullptr;

    delete xournal->input;
    xournal->input = nullptr;

    delete xournal->tileCache;
    xournal->tileCache = nullptr;

    delete xournal->perf;
    xournal->perf = nullptr;

    xournal->view = nullptr;

    G_OBJECT_CLASS(gtk_xournal_parent_class)->dispose(object);
}

static void gtk_xournal_set_property(GObject* object, guint prop_id, const GValue* value, GParamSpec* pspec) {
    GtkXournal* xournal = GTK_XOURNAL(object);

    switch (prop_id) {
        case PROP_HADJUSTMENT:
            g_set_object(&xournal->hadjustment, GTK_ADJUSTMENT(g_value_get_object(value)));
            break;
        case PROP_VADJUSTMENT:
            g_set_object(&xournal->vadjustment, GTK_ADJUSTMENT(g_value_get_object(value)));
            break;
        case PROP_HSCROLL_POLICY:
            if (xournal->hscroll_policy != g_value_get_enum(value)) {
                xournal->hscroll_policy = static_cast<GtkScrollablePolicy>(g_value_get_enum(value));
                gtk_widget_queue_resize(GTK_WIDGET(xournal));
                g_object_notify_by_pspec(object, pspec);
            }
            break;
        case PROP_VSCROLL_POLICY:
            if (xournal->vscroll_policy != g_value_get_enum(value)) {
                xournal->vscroll_policy = static_cast<GtkScrollablePolicy>(g_value_get_enum(value));
                gtk_widget_queue_resize(GTK_WIDGET(xournal));
                g_object_notify_by_pspec(object, pspec);
            }
            break;
        default:
            G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
            break;
    }
}
static void gtk_xournal_get_property(GObject* object, guint prop_id, GValue* value, GParamSpec* pspec) {
    GtkXournal* xournal = GTK_XOURNAL(object);

    switch (prop_id) {
        case PROP_HADJUSTMENT:
            g_value_set_object(value, xournal->hadjustment);
            break;
        case PROP_VADJUSTMENT:
            g_value_set_object(value, xournal->vadjustment);
            break;
        case PROP_HSCROLL_POLICY:
            g_value_set_enum(value, xournal->hscroll_policy);
            break;
        case PROP_VSCROLL_POLICY:
            g_value_set_enum(value, xournal->vscroll_policy);
            break;
        default:
            G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
            break;
    }
}
