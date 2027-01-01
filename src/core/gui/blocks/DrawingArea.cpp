#include "DrawingArea.h"

#include <algorithm>  // for find, clamp, max
#include <cmath>      // for ceil, round
#include <utility>    // for move
#include <vector>     // for vector

#include <adwaita.h>

#include "gui/ThemeAccent.h"  // for systemAccentColor
#include "util/i18n.h"        // for _, FS, _F
#include "util/raii/AliveFlag.h"
#include "util/raii/GObjectSPtr.h"
#include "util/raii/GSourceURef.h"

#include "AreaPaint.h"  // for PaintJob, paint, paintBeside
#include "Colors.h"     // for namedColor

namespace xoj::blocks {
namespace {

constexpr int LEAST_HEIGHT = 120;  ///< Of an area which takes the room which is left
constexpr int MOST_HEIGHT = 2000;
constexpr int NARROWEST = 40;
constexpr auto ASK_AGAIN = std::chrono::milliseconds(100);
constexpr auto SLOW = std::chrono::milliseconds(16);

std::chrono::milliseconds keepUnseen{10000};
double scaleForTests = 0;
size_t maxTextureBytes = MAX_TEXTURE_BYTES;

/// Bytes counted against the limit of their owner while this is there
class Claim {
public:
    Claim(std::shared_ptr<std::atomic<size_t>> total, size_t bytes): total(std::move(total)), bytes(bytes) {
        *this->total += bytes;
    }
    ~Claim() { *total -= bytes; }
    Claim(const Claim&) = delete;
    Claim& operator=(const Claim&) = delete;

private:
    std::shared_ptr<std::atomic<size_t>> total;
    const size_t bytes;
};

class Area;
/// All there are, for what frees pixels when a plugin has too many. Only the main thread
std::vector<Area*>& areas() {
    static std::vector<Area*> all;
    return all;
}

class Area {
public:
    Area(GtkWidget* widget, std::shared_ptr<AreaState> state): widget(widget), state(std::move(state)) {
        areas().push_back(this);
        AdwStyleManager* style = adw_style_manager_get_default();
        GtkSettings* settings = gtk_widget_get_settings(widget);
        listen(G_OBJECT(style), "notify::dark");
        listen(G_OBJECT(style), "notify::high-contrast");
#if ADW_CHECK_VERSION(1, 6, 0)
        if (adw_get_minor_version() >= 6) {
            listen(G_OBJECT(style), "notify::accent-color");
        }
#endif
        listen(G_OBJECT(settings), "notify::gtk-xft-dpi");
        listen(G_OBJECT(settings), "notify::gtk-font-name");
        listen(G_OBJECT(settings), "notify::gtk-enable-animations");
        // Not listen(), which holds a reference: the widget would never go
        g_signal_connect_swapped(widget, "notify::scale-factor", G_CALLBACK(+[](Area* self) { self->poke(); }), this);
    }

    ~Area() {
        unwatch();
        for (const auto& [from, id]: signals) {
            g_signal_handler_disconnect(from.get(), id);
        }
        giveUpPainting();
        std::erase(areas(), this);
    }

    void update(const std::string& label, const AreaSize& newSize) {
        this->label = label;
        if (newSize.height != size.height || newSize.aspect != size.aspect) {
            size = newSize;
            gtk_widget_set_vexpand(widget, !size.height && !size.aspect);
            gtk_widget_queue_resize(widget);
        }
        describe();
        poke();
    }

    /// Before GTK draws the next frame
    void poke() {
        if (!idle) {
            idle = g_idle_add_full(
                    G_PRIORITY_HIGH_IDLE,
                    +[](gpointer d) -> gboolean {
                        auto* self = static_cast<Area*>(d);
                        self->idle.consume();
                        self->run();
                        return G_SOURCE_REMOVE;
                    },
                    this, nullptr);
        }
    }

    void measure(GtkOrientation orientation, int forSize, int* minimum, int* natural) const {
        if (orientation == GTK_ORIENTATION_HORIZONTAL) {
            *minimum = NARROWEST;
            *natural = 240;
            return;
        }
        if (size.height) {
            *minimum = *natural = static_cast<int>(std::round(*size.height));
        } else if (size.aspect) {
            const double width = forSize > 0 ? forSize : NARROWEST;
            *minimum = *natural =
                    std::clamp(static_cast<int>(std::ceil(width / *size.aspect)), 1, MOST_HEIGHT);
        } else {
            *minimum = *natural = LEAST_HEIGHT;
        }
    }

    bool isHeightForWidth() const { return size.aspect && !size.height; }

    void snapshot(GtkSnapshot* snapshot) const {
        const float width = static_cast<float>(gtk_widget_get_width(widget));
        const float height = static_cast<float>(gtk_widget_get_height(widget));
        const graphene_rect_t all = GRAPHENE_RECT_INIT(0, 0, width, height);
        gtk_snapshot_push_clip(snapshot, &all);
        if (state->failed) {
            showError(snapshot, static_cast<int>(width));
        } else if (texture) {
            // Never scaled to another size: scaled text looks broken
            const graphene_rect_t at = GRAPHENE_RECT_INIT(
                    0, 0, static_cast<float>(gdk_texture_get_width(texture.get()) / textureScale),
                    static_cast<float>(gdk_texture_get_height(texture.get()) / textureScale));
            gtk_snapshot_append_texture(snapshot, texture.get(), &at);
        }
        gtk_snapshot_pop(snapshot);
    }

    void mapped() {
        watch();
        poke();
    }
    void unmapped() {
        unwatch();
        unseen();
    }

    GdkTexture* shownTexture() const { return state->failed ? nullptr : texture.get(); }
    std::string shownError() const { return state->failed ? state->error : std::string(); }
    bool isPainting() const { return painting != nullptr; }

private:
    void listen(GObject* from, const char* signal) {
        signals.emplace_back(xoj::util::GObjectSPtr<GObject>(from, xoj::util::ref),
                             g_signal_connect_swapped(from, signal, G_CALLBACK(+[](Area* self) { self->poke(); }),
                                                      this));
    }

    /// Scrolling brings an area into sight and out of it
    void watch() {
        unwatch();
        for (GtkWidget* w = gtk_widget_get_parent(widget); w; w = gtk_widget_get_parent(w)) {
            if (GTK_IS_SCROLLED_WINDOW(w)) {
                auto* scrolled = GTK_SCROLLED_WINDOW(w);
                for (GtkAdjustment* a: {gtk_scrolled_window_get_vadjustment(scrolled),
                                        gtk_scrolled_window_get_hadjustment(scrolled)}) {
                    for (const char* signal: {"value-changed", "changed"}) {
                        watched.emplace_back(
                                xoj::util::GObjectSPtr<GObject>(G_OBJECT(a), xoj::util::ref),
                                g_signal_connect_swapped(a, signal,
                                                         G_CALLBACK(+[](Area* self) { self->pokeAfterFrame(); }),
                                                         this));
                    }
                }
            }
        }
    }
    /// Where the area is after a scroll is known once the next frame is laid out
    void pokeAfterFrame() {
        GdkFrameClock* clock = gtk_widget_get_frame_clock(widget);
        if (!clock || frameSignal) {
            return;
        }
        frameClock = xoj::util::GObjectSPtr<GdkFrameClock>(clock, xoj::util::ref);
        frameSignal = g_signal_connect_swapped(clock, "after-paint", G_CALLBACK(+[](Area* self) {
                                                   self->forgetFrame();
                                                   self->poke();
                                               }),
                                               this);
        gdk_frame_clock_request_phase(clock, GDK_FRAME_CLOCK_PHASE_AFTER_PAINT);
    }
    void forgetFrame() {
        if (frameSignal) {
            g_signal_handler_disconnect(frameClock.get(), frameSignal);
            frameSignal = 0;
            frameClock.reset();
        }
    }

    void unwatch() {
        forgetFrame();
        for (const auto& [from, id]: watched) {
            g_signal_handler_disconnect(from.get(), id);
        }
        watched.clear();
    }

    bool isInSight() const {
        if (!gtk_widget_get_mapped(widget) || gtk_widget_get_width(widget) <= 0 ||
            gtk_widget_get_height(widget) <= 0) {
            return false;
        }
        for (GtkWidget* w = gtk_widget_get_parent(widget); w; w = gtk_widget_get_parent(w)) {
            graphene_rect_t bounds;
            if (GTK_IS_SCROLLED_WINDOW(w) && gtk_widget_compute_bounds(widget, w, &bounds)) {
                const graphene_rect_t view = GRAPHENE_RECT_INIT(0, 0, static_cast<float>(gtk_widget_get_width(w)),
                                                                static_cast<float>(gtk_widget_get_height(w)));
                if (!graphene_rect_intersection(&bounds, &view, nullptr)) {
                    return false;
                }
            }
        }
        return true;
    }

    double screenScale() const {
        if (scaleForTests > 0) {
            return scaleForTests;
        }
        GtkNative* native = gtk_widget_get_native(widget);
        GdkSurface* surface = native ? gtk_native_get_surface(native) : nullptr;
        return surface ? gdk_surface_get_scale(surface) : gtk_widget_get_scale_factor(widget);
    }

    AreaLook lookNow() const {
        AreaLook look;
        look.width = gtk_widget_get_width(widget);
        look.height = gtk_widget_get_height(widget);
        GtkSettings* settings = gtk_widget_get_settings(widget);
        const PangoFontDescription* font = pango_context_get_font_description(gtk_widget_get_pango_context(widget));
        int dpi = 0;
        gboolean animations = true;
        g_object_get(settings, "gtk-xft-dpi", &dpi, "gtk-enable-animations", &animations, nullptr);
        double pixels = pango_font_description_get_size(font) / static_cast<double>(PANGO_SCALE);
        if (!pango_font_description_get_size_is_absolute(font)) {
            pixels *= (dpi > 0 ? dpi / 1024.0 : 96.0) / 72;
        }
        PangoFontDescription* named = pango_font_description_copy(font);
        pango_font_description_unset_fields(named, PANGO_FONT_MASK_SIZE);
        char* name = pango_font_description_to_string(named);
        look.font = XojFont(name, pixels > 0 ? pixels : 14);
        g_free(name);
        pango_font_description_free(named);
        AdwStyleManager* style = adw_style_manager_get_default();
        look.dark = adw_style_manager_get_dark(style);
        look.highContrast = adw_style_manager_get_high_contrast(style);
        look.reducedMotion = !animations;
        if (const auto accent = xoj::theme::systemAccentColor()) {
            look.accent = std::to_string(accent->red) + " " + std::to_string(accent->green) + " " +
                          std::to_string(accent->blue);
        }
        return look;
    }

    void run() {
        if (!isInSight()) {
            unseen();
            return;
        }
        forget.cancel();
        if (!state->painter || painting) {
            return;  // What is wanted waits until the painting is over
        }
        const AreaLook look = lookNow();
        // A failed drawing is not tried again for another size or theme: only when it is wanted
        if (state->wanted || (!state->failed && state->look != look)) {
            draw(look);
        }
        if (!state->failed && state->drawing &&
            (state->drawing != painted || screenScale() != textureScale || look.width != paintedWidth ||
             look.height != paintedHeight)) {
            startPainting(look);
        }
    }

    void draw(const AreaLook& look) {
        const auto painter = state->painter;
        const auto kept = state;
        const auto stillHere = alive.token();
        std::optional<AreaDrawn> drawn = painter->draw(look);
        if (!stillHere) {
            return;
        }
        if (!drawn) {
            later(ASK_AGAIN);
            return;
        }
        kept->wanted = false;
        kept->look = look;
        kept->failed = !drawn->error.empty();
        kept->error = std::move(drawn->error);
        kept->drawing = std::move(drawn->drawing);
        kept->words = std::move(drawn->words);
        if (kept->failed || !kept->drawing) {
            dropTexture();
        }
        if (!kept->failed && kept->words.empty() && !kept->notedNoWords) {
            kept->notedNoWords = true;
            painter->note("drawing \"" + label + "\" returns no words for a screen reader.");
        }
        describe();
        gtk_widget_queue_draw(widget);
    }

    void later(std::chrono::milliseconds wait) {
        if (!retry) {
            retry = g_timeout_add(
                    static_cast<guint>(wait.count()),
                    +[](gpointer d) -> gboolean {
                        auto* self = static_cast<Area*>(d);
                        self->retry.consume();
                        self->poke();
                        return G_SOURCE_REMOVE;
                    },
                    this);
        }
    }

    void fail(std::string why) {
        state->failed = true;
        state->wanted = false;
        state->error = std::move(why);
        dropTexture();
        describe();
        gtk_widget_queue_draw(widget);
    }

    /// Pixels of the plugin which nobody sees go before something in sight does not get its own
    void freeUnseen(const std::shared_ptr<std::atomic<size_t>>& total) {
        for (Area* area: areas()) {
            if (area != this && area->claimedFrom == total && !area->isInSight()) {
                area->dropTexture();
            }
        }
    }

    void startPainting(const AreaLook& look) {
        const double scale = screenScale();
        const auto bytes = static_cast<size_t>(std::ceil(look.width * scale)) *
                           static_cast<size_t>(std::ceil(look.height * scale)) * 4;
        const auto total = state->painter->textureBytes();
        // What is shown now is replaced, so it does not count
        claim.reset();
        if (*total + bytes > maxTextureBytes) {
            freeUnseen(total);
        }
        if (*total + bytes > maxTextureBytes) {
            fail(_("The drawings of this plugin take too much memory."));
            return;
        }
        claimedFrom = total;
        auto job = std::make_shared<PaintJob>();
        job->drawing = state->drawing;
        job->width = look.width;
        job->height = look.height;
        job->scale = scale;
        job->budget = paintBudget();
        claim = std::make_unique<Claim>(total, bytes);
        if (isCheap(*state->drawing) && state->lastPaint <= PAINT_AT_ONCE) {
            job->budget = PAINT_AT_ONCE;
            paint(*job);
            if (job->pixels) {
                show(*job);
                return;
            }
            job->budget = paintBudget();
            state->lastPaint = PAINT_AT_ONCE * 2;  // not tried here again
        }
        if (countPaintingsBeside() >= MOST_BESIDE) {
            claim.reset();
            later(ASK_AGAIN);
            return;
        }
        painting = job;
        giveUp = g_timeout_add(
                static_cast<guint>(job->budget.count()),
                +[](gpointer d) -> gboolean {
                    auto* self = static_cast<Area*>(d);
                    self->giveUp.consume();
                    // A single stroke cannot be stopped: the thread goes on with it, and nobody waits for it
                    self->painting->cancelled = true;
                    self->tooSlow();
                    return G_SOURCE_REMOVE;
                },
                this);
        paintBeside(job, alive.bind([this, job]() {
            painting = nullptr;
            giveUp.cancel();
            if (!job->cancelled) {
                if (job->pixels) {
                    show(*job);
                } else {
                    tooSlow();
                }
            }
            poke();
        }));
    }

    void tooSlow() {
        state->lastPaint = paintBudget();
        char seconds[16];
        g_snprintf(seconds, sizeof(seconds), "%g", static_cast<double>(paintBudget().count()) / 1000);
        const std::string why = FS(_F("Painting it takes longer than {1} seconds.") % seconds);
        state->painter->note("drawing \"" + label + "\": " + why);
        fail(why);
    }

    void show(const PaintJob& job) {
        cairo_surface_t* surface = cairo_surface_reference(job.pixels.get());
        const int width = cairo_image_surface_get_width(surface);
        const int height = cairo_image_surface_get_height(surface);
        const int stride = cairo_image_surface_get_stride(surface);
        const xoj::util::GObjectSPtr<GdkTexture> made = [&]() {
            GBytes* bytes = g_bytes_new_with_free_func(
                    cairo_image_surface_get_data(surface), static_cast<gsize>(stride) * height,
                    +[](gpointer s) { cairo_surface_destroy(static_cast<cairo_surface_t*>(s)); }, surface);
            xoj::util::GObjectSPtr<GdkTexture> texture(
                    gdk_memory_texture_new(width, height, GDK_MEMORY_DEFAULT, bytes, static_cast<gsize>(stride)),
                    xoj::util::adopt);
            g_bytes_unref(bytes);
            return texture;
        }();
        texture = made;
        textureScale = job.scale;
        painted = job.drawing;
        paintedWidth = job.width;
        paintedHeight = job.height;
        state->lastPaint = job.took;
        if (job.took > SLOW && !state->notedSlow) {
            state->notedSlow = true;
            state->painter->note("drawing \"" + label + "\" took " + std::to_string(job.took.count()) +
                                 " ms to paint.");
        }
        gtk_widget_queue_draw(widget);
    }

    void giveUpPainting() {
        if (painting) {
            painting->cancelled = true;
        }
        giveUp.cancel();
    }

    void dropTexture() {
        texture.reset();
        painted.reset();
        claim.reset();
    }

    void unseen() {
        if (texture && !forget) {
            forget = g_timeout_add(
                    static_cast<guint>(keepUnseen.count()),
                    +[](gpointer d) -> gboolean {
                        auto* self = static_cast<Area*>(d);
                        self->forget.consume();
                        self->dropTexture();
                        return G_SOURCE_REMOVE;
                    },
                    this);
        }
    }

    void showError(GtkSnapshot* snapshot, int width) const {
        const bool dark = adw_style_manager_get_dark(adw_style_manager_get_default());
        const std::string title = FS(_F("“{1}” cannot be drawn.") % label);
        float y = 4;
        const auto text = [&](const std::string& words, const char* color) {
            const xoj::util::GObjectSPtr<PangoLayout> layout(gtk_widget_create_pango_layout(widget, words.c_str()),
                                                             xoj::util::adopt);
            pango_layout_set_width(layout.get(), std::max(width - 8, 1) * PANGO_SCALE);
            pango_layout_set_wrap(layout.get(), PANGO_WRAP_WORD_CHAR);
            const GdkRGBA rgba = *namedColor(color, dark, false);
            const graphene_point_t at = GRAPHENE_POINT_INIT(4, y);
            gtk_snapshot_save(snapshot);
            gtk_snapshot_translate(snapshot, &at);
            gtk_snapshot_append_layout(snapshot, layout.get(), &rgba);
            gtk_snapshot_restore(snapshot);
            int height = 0;
            pango_layout_get_pixel_size(layout.get(), nullptr, &height);
            y += static_cast<float>(height) + 6;
        };
        text(title, "text");
        text(state->error, "dimmed");
    }

    void describe() {
        const std::string description =
                state->failed ? FS(_F("“{1}” cannot be drawn.") % label) + " " + state->error : state->words;
        gtk_accessible_update_property(GTK_ACCESSIBLE(widget), GTK_ACCESSIBLE_PROPERTY_LABEL, label.c_str(),
                                       GTK_ACCESSIBLE_PROPERTY_DESCRIPTION, description.c_str(), -1);
    }

    GtkWidget* const widget;
    const std::shared_ptr<AreaState> state;
    std::string label;
    AreaSize size;

    xoj::util::GObjectSPtr<GdkTexture> texture;
    double textureScale = 0;
    std::shared_ptr<const Drawing> painted;  ///< What the texture shows
    int paintedWidth = 0;
    int paintedHeight = 0;
    std::unique_ptr<Claim> claim;
    std::shared_ptr<std::atomic<size_t>> claimedFrom;
    std::shared_ptr<PaintJob> painting;  ///< Set while a thread paints, also after it was given up

    xoj::util::GSourceURef idle;
    xoj::util::GSourceURef retry;
    xoj::util::GSourceURef giveUp;
    xoj::util::GSourceURef forget;
    std::vector<std::pair<xoj::util::GObjectSPtr<GObject>, gulong>> signals;
    std::vector<std::pair<xoj::util::GObjectSPtr<GObject>, gulong>> watched;
    xoj::util::GObjectSPtr<GdkFrameClock> frameClock;
    gulong frameSignal = 0;
    xoj::util::AliveFlag alive;
};

}  // namespace
}  // namespace xoj::blocks

struct _XojDrawingArea {
    GtkWidget parent;
    xoj::blocks::Area* area;
};
G_DECLARE_FINAL_TYPE(XojDrawingArea, xoj_drawing_area, XOJ, DRAWING_AREA, GtkWidget)
G_DEFINE_TYPE(XojDrawingArea, xoj_drawing_area, GTK_TYPE_WIDGET)

static void xoj_drawing_area_init(XojDrawingArea*) {}

static void xoj_drawing_area_class_init(XojDrawingAreaClass* klass) {
    auto* widget = GTK_WIDGET_CLASS(klass);
    widget->measure = +[](GtkWidget* w, GtkOrientation orientation, int forSize, int* minimum, int* natural,
                          int* minimumBaseline, int* naturalBaseline) {
        XOJ_DRAWING_AREA(w)->area->measure(orientation, forSize, minimum, natural);
        *minimumBaseline = *naturalBaseline = -1;
    };
    widget->get_request_mode = +[](GtkWidget* w) {
        const auto* area = XOJ_DRAWING_AREA(w)->area;
        return area && area->isHeightForWidth() ? GTK_SIZE_REQUEST_HEIGHT_FOR_WIDTH : GTK_SIZE_REQUEST_CONSTANT_SIZE;
    };
    widget->size_allocate = +[](GtkWidget* w, int, int, int) { XOJ_DRAWING_AREA(w)->area->poke(); };
    widget->snapshot = +[](GtkWidget* w, GtkSnapshot* snapshot) { XOJ_DRAWING_AREA(w)->area->snapshot(snapshot); };
    widget->map = +[](GtkWidget* w) {
        GTK_WIDGET_CLASS(xoj_drawing_area_parent_class)->map(w);
        XOJ_DRAWING_AREA(w)->area->mapped();
    };
    widget->unmap = +[](GtkWidget* w) {
        XOJ_DRAWING_AREA(w)->area->unmapped();
        GTK_WIDGET_CLASS(xoj_drawing_area_parent_class)->unmap(w);
    };
    G_OBJECT_CLASS(klass)->finalize = +[](GObject* object) {
        delete XOJ_DRAWING_AREA(object)->area;
        G_OBJECT_CLASS(xoj_drawing_area_parent_class)->finalize(object);
    };
    gtk_widget_class_set_accessible_role(widget, GTK_ACCESSIBLE_ROLE_IMG);
}

namespace xoj::blocks {

namespace {
Area* areaOf(GtkWidget* widget) { return XOJ_DRAWING_AREA(widget)->area; }
}  // namespace

GtkWidget* newDrawingArea(std::shared_ptr<AreaState> state) {
    auto* widget = GTK_WIDGET(g_object_new(xoj_drawing_area_get_type(), nullptr));
    XOJ_DRAWING_AREA(widget)->area = new Area(widget, std::move(state));
    return widget;
}

void updateDrawingArea(GtkWidget* area, const std::string& label, const AreaSize& size) {
    areaOf(area)->update(label, size);
}

void pokeDrawingArea(GtkWidget* area) { areaOf(area)->poke(); }

namespace test {
GdkTexture* areaTexture(GtkWidget* area) { return areaOf(area)->shownTexture(); }
std::string areaError(GtkWidget* area) { return areaOf(area)->shownError(); }
bool areaIsPainting(GtkWidget* area) { return areaOf(area)->isPainting(); }
size_t countAreas() { return areas().size(); }
void setAreaScale(double scale) { scaleForTests = scale; }
void setKeepUnseen(std::chrono::milliseconds time) { keepUnseen = time; }
void setMaxTextureBytes(size_t bytes) { maxTextureBytes = bytes; }
}  // namespace test

}  // namespace xoj::blocks
