#include "DrawingArea.h"

#include <algorithm>  // for find, clamp, max
#include <cmath>      // for ceil, round
#include <utility>    // for move, exchange
#include <vector>     // for vector

#include <adwaita.h>

#include "gui/ThemeAccent.h"  // for systemAccentColor
#include "util/i18n.h"        // for _, FS, _F
#include "util/raii/AliveFlag.h"
#include "util/raii/GObjectSPtr.h"
#include "util/raii/GSourceURef.h"

#include "AreaClock.h"  // for AreaClock
#include "AreaInput.h"  // for AreaInput
#include "AreaPaint.h"  // for PaintJob, paint, paintBeside, paintOverlay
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
int stateForTests = 0;
size_t maxTextureBytes = MAX_TEXTURE_BYTES;
bool highContrastForTests = false;
constexpr int SHORTEST_ERROR = 48;  ///< Below it the title and the reason are one line

/// Bytes counted against the limit of their owner while this is there
class Claim {
public:
    Claim(std::shared_ptr<std::atomic<size_t>> total, size_t bytes): total(std::move(total)), bytes(bytes) {
        *this->total += bytes;
    }
    ~Claim() { *total -= bytes; }
    Claim(const Claim&) = delete;
    Claim& operator=(const Claim&) = delete;

    const std::shared_ptr<std::atomic<size_t>> total;
    const size_t bytes;
};

class Area;
/// Where an area is. One which is CLOSE_BY is not seen yet, but has its picture for when it is
enum class Sight { NONE, CLOSE_BY, SEEN };
/// All there are, for what frees pixels when a plugin has too many. Only the main thread
std::vector<Area*>& areas() {
    static std::vector<Area*> all;
    return all;
}

class Area {
public:
    Area(GtkWidget* widget, std::shared_ptr<AreaState> state): widget(widget), state(std::move(state)) {
        areas().push_back(this);
        gtk_widget_add_css_class(widget, "blocks-drawing");
        AdwStyleManager* style = adw_style_manager_get_default();
        GtkSettings* settings = gtk_widget_get_settings(widget);
        listen(G_OBJECT(style), "notify::dark");
        listen(G_OBJECT(style), "notify::high-contrast");
#if ADW_CHECK_VERSION(1, 6, 0)
        if (adw_get_minor_version() >= 6) {
            listen(G_OBJECT(style), "notify::accent-color");
        }
#endif
        // Another font or text size of the desktop needs no listener: GTK lays out anew, and the look is compared
        listen(G_OBJECT(settings), "notify::gtk-enable-animations");
        // Not listen(), which holds a reference: the widget would never go
        g_signal_connect_swapped(widget, "notify::scale-factor", G_CALLBACK(+[](Area* self) { self->poke(); }), this);
        AreaInputHost inputHost;
        inputHost.painter = [this]() { return this->state->painter; };
        inputHost.look = [this]() { return lookNow(); };
        inputHost.lastError = [this](AreaHandler h) -> std::string& {
            return this->state->lastInputErrors[static_cast<size_t>(h)];
        };
        inputHost.setOverlay = [this](std::shared_ptr<const Drawing> next) { setOverlay(std::move(next)); };
        inputHost.clearOverlay = [this]() { clearOverlay(); };
        inputHost.redrawSerial = [this]() { return this->state->redrawSerial; };
        inputHost.markHoverRedraw = [this]() { this->state->drawnForHover = true; };
        inputHost.isDrawFailed = [this]() { return this->state->failed; };
        inputHost.tickFailed = [this]() -> bool& { return this->state->tickFailed; };
        input = std::make_unique<AreaInput>(widget, std::move(inputHost));
    }

    ~Area() {
        input.reset();
        unwatch();
        for (const auto& [from, id]: signals) {
            g_signal_handler_disconnect(from.get(), id);
        }
        giveUpPainting();
        std::erase(areas(), this);
        dropOverlayTexture();
        release();
    }

    void update(const std::string& label, const AreaSize& newSize, const std::string& newCursor) {
        this->label = label;
        if (newSize.height != size.height || newSize.aspect != size.aspect) {
            size = newSize;
            gtk_widget_set_vexpand(widget, !size.height && !size.aspect);
            gtk_widget_queue_resize(widget);
        }
        if (newCursor != cursor) {
            cursor = newCursor;
            gtk_widget_set_cursor_from_name(widget, cursor.empty() ? nullptr : cursor.c_str());
        }
        input->sync();
        describe();
        poke();
    }

    /**
     * Looks at the area in the next frame, once it is laid out: however often this is asked, that is once a frame. An
     * area which is not mapped, or whose window gets no frames, waits until it is or does.
     */
    void poke() {
        pending = true;
        // No frame for one which is not in sight and was not: what brings it into sight lays out a frame
        if (!tick && gtk_widget_get_mapped(widget) && (lastSight != Sight::NONE || sight() != Sight::NONE)) {
            tick = gtk_widget_add_tick_callback(
                    widget,
                    +[](GtkWidget*, GdkFrameClock* clock, gpointer d) -> gboolean {
                        static_cast<Area*>(d)->tick = 0;
                        gdk_frame_clock_request_phase(clock, GDK_FRAME_CLOCK_PHASE_LAYOUT);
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
            *minimum = *natural = std::clamp(static_cast<int>(std::ceil(width / *size.aspect)), 1, MOST_HEIGHT);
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
        if (showsError()) {
            showError(snapshot, static_cast<int>(width));
        } else {
            if (texture) {
                // Never scaled to another size: scaled text looks broken
                const graphene_rect_t at = GRAPHENE_RECT_INIT(
                        0, 0, static_cast<float>(gdk_texture_get_width(texture.get()) / textureScale),
                        static_cast<float>(gdk_texture_get_height(texture.get()) / textureScale));
                gtk_snapshot_append_texture(snapshot, texture.get(), &at);
            }
            if (overlayTexture) {
                const graphene_rect_t at = GRAPHENE_RECT_INIT(
                        static_cast<float>(overlayX), static_cast<float>(overlayY),
                        static_cast<float>(gdk_texture_get_width(overlayTexture.get()) / overlayScale),
                        static_cast<float>(gdk_texture_get_height(overlayTexture.get()) / overlayScale));
                gtk_snapshot_append_texture(snapshot, overlayTexture.get(), &at);
            }
        }
        gtk_snapshot_pop(snapshot);
    }

    void mapped() {
        watch();
        poke();
    }
    void unmapped() {
        input->unmapped();
        unwatch();
        unseen();
    }

    GdkTexture* shownTexture() const { return showsError() ? nullptr : texture.get(); }
    GdkTexture* shownOverlayTexture() const { return showsError() ? nullptr : overlayTexture.get(); }
    void overlayOrigin(int& x, int& y) const {
        x = overlayX;
        y = overlayY;
    }
    AreaInput& inputHandler() { return *input; }
    std::string shownError() const { return showsError() ? state->error : std::string(); }
    bool isPainting() const { return painting != nullptr; }
    size_t claimed() const { return (claim ? claim->bytes : 0) + (overlayClaim ? overlayClaim->bytes : 0); }

private:
    bool showsError() const { return state->failed || state->noRoom; }

    void listen(GObject* from, const char* signal) {
        signals.emplace_back(
                xoj::util::GObjectSPtr<GObject>(from, xoj::util::ref),
                g_signal_connect_swapped(from, signal, G_CALLBACK(+[](Area* self) { self->poke(); }), this));
    }

    /**
     * An area comes into sight and goes out of it by scrolling, by a tab which slides in, by anything above it which
     * changes its place without its size: none of these says anything to the area. Each of them lays out a frame.
     */
    void watch() {
        unwatch();
        if (GdkFrameClock* clock = gtk_widget_get_frame_clock(widget)) {
            frameClock = xoj::util::GObjectSPtr<GdkFrameClock>(clock, xoj::util::ref);
            // After GTK's own handler: the sizes and places are those of this frame, which is painted afterwards
            layoutSignal = g_signal_connect_data(clock, "layout",
                                                 G_CALLBACK(+[](GdkFrameClock*, Area* self) { self->afterLayout(); }),
                                                 this, nullptr, G_CONNECT_AFTER);
        }
        GtkNative* native = gtk_widget_get_native(widget);
        if (GdkSurface* s = native ? gtk_native_get_surface(native) : nullptr) {
            // A fractional scale changes while scale-factor, a whole number, stays
            surface = xoj::util::GObjectSPtr<GdkSurface>(s, xoj::util::ref);
            scaleSignal =
                    g_signal_connect_swapped(s, "notify::scale", G_CALLBACK(+[](Area* self) { self->poke(); }), this);
            // A window which comes back may do so without a layout
            if (GDK_IS_TOPLEVEL(s)) {
                stateSignal = g_signal_connect_swapped(s, "notify::state",
                                                       G_CALLBACK(+[](Area* self) { self->poke(); }), this);
            }
        }
    }
    void unwatch() {
        if (tick) {
            gtk_widget_remove_tick_callback(widget, tick);
            tick = 0;
        }
        if (layoutSignal) {
            g_signal_handler_disconnect(frameClock.get(), layoutSignal);
            layoutSignal = 0;
            frameClock.reset();
        }
        if (scaleSignal) {
            g_signal_handler_disconnect(surface.get(), scaleSignal);
            scaleSignal = 0;
            if (stateSignal) {
                g_signal_handler_disconnect(surface.get(), stateSignal);
                stateSignal = 0;
            }
            surface.reset();
        }
        lastSight = Sight::NONE;
    }

    void afterLayout() {
        const gint64 frame = gdk_frame_clock_get_frame_counter(frameClock.get());
        if (!pending && sight() == lastSight) {
            return;
        }
        if (frame == ranInFrame) {  // a second pass of the layout: that is for the next frame
            poke();
        } else {
            ranInFrame = frame;
            pending = false;
            run();  // The area may be gone afterwards
        }
    }

    /// Whether the window is where nobody sees it
    bool isWindowAway() const {
        GtkNative* native = gtk_widget_get_native(widget);
        GdkSurface* s = native ? gtk_native_get_surface(native) : nullptr;
        if (!s || !GDK_IS_TOPLEVEL(s)) {
            return false;
        }
        int away = GDK_TOPLEVEL_STATE_MINIMIZED;
#if GTK_CHECK_VERSION(4, 12, 0)
        away |= GDK_TOPLEVEL_STATE_SUSPENDED;
#endif
        return (gdk_toplevel_get_state(GDK_TOPLEVEL(s)) | stateForTests) & away;
    }

    Sight sight() const {
        if (!gtk_widget_get_mapped(widget) || gtk_widget_get_width(widget) <= 0 || gtk_widget_get_height(widget) <= 0 ||
            isWindowAway()) {
            return Sight::NONE;
        }
        Sight result = Sight::SEEN;
        for (GtkWidget* w = gtk_widget_get_parent(widget); w; w = gtk_widget_get_parent(w)) {
            graphene_rect_t bounds;
            if (GTK_IS_SCROLLED_WINDOW(w) && gtk_widget_compute_bounds(widget, w, &bounds)) {
                const auto wide = static_cast<float>(gtk_widget_get_width(w));
                const auto high = static_cast<float>(gtk_widget_get_height(w));
                // Half a view before it comes, so that it has its picture when it does
                const graphene_rect_t around = GRAPHENE_RECT_INIT(0, -high / 2, wide, 2 * high);
                if (!graphene_rect_intersection(&bounds, &around, nullptr)) {
                    return Sight::NONE;
                }
                const graphene_rect_t view = GRAPHENE_RECT_INIT(0, 0, wide, high);
                if (!graphene_rect_intersection(&bounds, &view, nullptr)) {
                    result = Sight::CLOSE_BY;
                }
            }
        }
        // Before libadwaita 1.6 a hidden sidebar stays mapped, beside the window
        if (GtkWidget* window = GTK_WIDGET(gtk_widget_get_root(widget))) {
            graphene_rect_t bounds;
            const graphene_rect_t inside = GRAPHENE_RECT_INIT(0, 0, static_cast<float>(gtk_widget_get_width(window)),
                                                              static_cast<float>(gtk_widget_get_height(window)));
            if (result == Sight::SEEN && gtk_widget_compute_bounds(widget, window, &bounds) &&
                !graphene_rect_intersection(&bounds, &inside, nullptr)) {
                return Sight::NONE;
            }
        }
        return result;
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
        look.highContrast = highContrastForTests || adw_style_manager_get_high_contrast(style);
        look.reducedMotion = !animations;
        if (const auto accent = xoj::theme::systemAccentColor()) {
            look.accent = std::to_string(accent->red) + " " + std::to_string(accent->green) + " " +
                          std::to_string(accent->blue);
        }
        return look;
    }

    /// What of a look decides the colors
    static std::string colorsOf(const AreaLook& look) {
        return (look.dark ? "d" : "l") + std::string(look.highContrast ? "h" : "") + look.accent;
    }

    void run() {
        const Sight before = std::exchange(lastSight, sight());
        // Its pixels may go to another one now, which may be in sight all along
        if (before == Sight::SEEN && lastSight != Sight::SEEN && claim) {
            wakeWithoutRoom();
        }
        input->setSeen(lastSight == Sight::SEEN);
        if (lastSight == Sight::NONE) {
            if (before != Sight::NONE) {
                input->outOfSight();
            }
            unseen();
            return;
        }
        forget.cancel();
        if (!state->painter) {
            return;
        }
        const AreaLook look = lookNow();
        // A picture in the colors of before does not stay while another one is on its way
        if (texture && colorsOf(look) != paintedColors) {
            dropTexture();
            gtk_widget_queue_draw(widget);
        }
        if (overlayTexture && colorsOf(look) != overlayColors) {
            clearOverlay();
            gtk_widget_queue_draw(widget);
        }
        if (painting) {
            return;  // What is wanted waits until the painting is over
        }
        // A failed drawing is not tried again for another size or theme: only when it is wanted
        if (state->wanted || (!state->failed && state->look != look)) {
            if (AreaClock::deferIfQuiet(widget, this, [this, here = alive.token()]() {
                    if (here) {
                        poke();
                    }
                    return here && tick;
                })) {
                return;
            }
            if (!draw(look)) {
                return;
            }
        }
        if (!state->failed && state->drawing &&
            (state->drawing != painted || screenScale() != textureScale || look.width != paintedWidth ||
             look.height != paintedHeight)) {
            startPainting(look);
        }
        if (!state->failed && overlay &&
            (!overlayTexture || screenScale() != overlayScale || look.width != overlayAreaWidth ||
             look.height != overlayAreaHeight)) {
            paintOverlayNow();
            gtk_widget_queue_draw(widget);
        }
    }

    /// @return false if the area is gone
    bool draw(const AreaLook& look) {
        const auto painter = state->painter;
        const auto kept = state;
        const auto stillHere = alive.token();
        const bool fromHover = std::exchange(kept->drawnForHover, false);
        const auto t0 = std::chrono::steady_clock::now();
        std::optional<AreaDrawn> drawn = painter->draw(look);
        const auto elapsed = std::chrono::steady_clock::now() - t0;
        if (!stillHere) {
            return false;
        }
        if (drawn) {
            AreaClock::recordWork(widget, elapsed);
        }
        if (!drawn) {
            if (fromHover) {
                kept->drawnForHover = true;
            }
            if (!waitingForFree) {  // once, however often it is looked at until then
                waitingForFree = painter->whenFree(alive.bind([this]() {
                    waitingForFree = false;
                    poke();
                }));
                if (!waitingForFree) {
                    later(ASK_AGAIN);
                }
            }
            return true;
        }
        kept->wanted = false;
        kept->look = look;
        kept->failed = !drawn->error.empty();
        kept->noRoom = false;
        kept->error = std::move(drawn->error);
        kept->drawing = std::move(drawn->drawing);
        kept->words = std::move(drawn->words);
        if (kept->failed || !kept->drawing) {
            dropTexture();
        }
        if (kept->failed) {
            noteProblem(kept->error);
        } else if (!kept->drawing) {  // with a picture to paint, it is over only when that is there: see show()
            kept->noted.clear();
        }
        if (!kept->failed && kept->words.empty() && !kept->notedNoWords) {
            kept->notedNoWords = true;
            painter->note("drawing \"" + label + "\" returns no words for a screen reader.");
        }
        describe();
        gtk_widget_queue_draw(widget);
        input->sync();
        if (!kept->failed) {
            input->afterDraw(fromHover);
        }
        return true;
    }

    /// Once: a timer which draws again and again would fill the log
    void noteProblem(const std::string& problem) {
        if (problem != state->noted) {
            state->noted = problem;
            state->painter->note("drawing \"" + label + "\": " + problem);
        }
    }

    /// Once: repeated hover or drag motions with an unpaintable overlay must not spam the log
    void noteOverlayProblem(const std::string& problem) {
        if (problem != state->notedOverlay) {
            state->notedOverlay = problem;
            state->painter->note("overlay of drawing \"" + label + "\": " + problem);
        }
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
        noteProblem(state->error);
        describe();
        input->sync();
        gtk_widget_queue_draw(widget);
    }

    /// The drawing is kept, and painted when there is room
    void haveNoRoom() {
        dropTexture();
        if (!state->noRoom) {
            state->noRoom = true;
            state->error = _("The drawings of this plugin take too much memory.");
            noteProblem(state->error);
            describe();
        }
        gtk_widget_queue_draw(widget);
    }

    /**
     * Pixels of the plugin which nobody sees go before something in sight does not get its own. One which is itself
     * only near takes none from others which are near
     */
    void freeUnseen(const std::shared_ptr<std::atomic<size_t>>& total) {
        const Sight keep = sight() == Sight::SEEN ? Sight::SEEN : Sight::CLOSE_BY;
        for (Area* area: areas()) {
            const bool sameOwner = (area->claim && area->claim->total == total) ||
                                   (area->overlayClaim && area->overlayClaim->total == total);
            if (area != this && sameOwner && area->sight() < keep) {
                area->dropTexture();
                area->dropOverlayTexture();
            }
        }
    }

    /// Those which could not be painted for lack of room try again
    static void wakeWithoutRoom() {
        for (Area* area: areas()) {
            if (area->state->noRoom) {
                area->poke();
            }
        }
    }
    static void wakeWaitingForPlace() {
        for (Area* area: areas()) {
            if (std::exchange(area->waitingForPlace, false)) {
                area->poke();
            }
        }
    }

    void release() {
        if (claim) {
            claim.reset();
            wakeWithoutRoom();
        }
    }

    /// Counts the pixels of the painting which starts instead of those which are shown
    void claimFor(const std::shared_ptr<std::atomic<size_t>>& total, size_t bytes) {
        const size_t before = claim ? claim->bytes : 0;
        claim.reset();
        claim = std::make_unique<Claim>(total, bytes);
        if (bytes < before) {
            wakeWithoutRoom();
        }
    }

    void startPainting(const AreaLook& look) {
        const double scale = screenScale();
        const auto bytes = static_cast<size_t>(std::ceil(look.width * scale)) *
                           static_cast<size_t>(std::ceil(look.height * scale)) * 4;
        const auto total = state->painter->textureBytes();
        // What is shown now is replaced, so it does not count. The old pixels are there until the new ones are, which
        // is not counted either: the real use can be twice the limit for that long
        const size_t own = claim && claim->total == total ? claim->bytes : 0;
        const auto tooMuch = [&]() { return *total - own + bytes > maxTextureBytes; };
        if (tooMuch()) {
            freeUnseen(total);
        }
        if (tooMuch()) {
            haveNoRoom();
            return;
        }
        auto job = std::make_shared<PaintJob>();
        job->drawing = state->drawing;
        job->width = look.width;
        job->height = look.height;
        job->scale = scale;
        job->owner = total.get();
        const std::string colors = colorsOf(look);
        if (isCheap(*state->drawing) && state->lastPaint <= PAINT_AT_ONCE) {
            job->budget = PAINT_AT_ONCE;
            paint(*job);
            AreaClock::recordWork(widget, job->took);
            if (job->pixels) {
                claimFor(total, bytes);
                show(*job, colors);
                return;
            }
            state->lastPaint = PAINT_AT_ONCE * 2;  // not tried here again
        }
        if (countPaintingsBeside() >= MOST_BESIDE || countPaintingsBeside(total.get()) >= MOST_BESIDE_OF_ONE) {
            waitingForPlace = true;
            return;
        }
        job->budget = paintBudget();
        job->pixels.reset();
        claimFor(total, bytes);
        painting = job;
        giveUp = g_timeout_add(
                static_cast<guint>(job->budget.count()),
                +[](gpointer d) -> gboolean {
                    auto* self = static_cast<Area*>(d);
                    self->giveUp.consume();
                    // A single fill cannot be stopped: the thread goes on with it, and nobody waits for it
                    self->painting->cancelled = true;
                    self->tooSlow();
                    return G_SOURCE_REMOVE;
                },
                this);
        auto mine = alive.bind([this, job, colors]() {
            painting = nullptr;
            giveUp.cancel();
            if (!job->cancelled) {
                if (job->pixels) {
                    show(*job, colors);
                } else if (job->noMemory) {
                    fail(_("There is not enough memory to paint it."));
                } else {
                    tooSlow();
                }
            }
            poke();
        });
        // Also if this area is gone: its place is free for another one
        if (!paintBeside(job, [mine]() mutable {
                mine();
                wakeWaitingForPlace();
            })) {
            painting = nullptr;
            giveUp.cancel();
            fail(_("It cannot be painted: no thread can be started."));
        }
    }

    void tooSlow() {
        state->lastPaint = paintBudget();
        char seconds[16];
        g_snprintf(seconds, sizeof(seconds), "%g", static_cast<double>(paintBudget().count()) / 1000);
        fail(FS(_F("Painting it takes longer than {1} seconds.") % seconds));
    }

    static xoj::util::GObjectSPtr<GdkTexture> textureFromSurface(cairo_surface_t* raw) {
        cairo_surface_t* surface = cairo_surface_reference(raw);
        const int width = cairo_image_surface_get_width(surface);
        const int height = cairo_image_surface_get_height(surface);
        const int stride = cairo_image_surface_get_stride(surface);
        GBytes* bytes = g_bytes_new_with_free_func(
                cairo_image_surface_get_data(surface), static_cast<gsize>(stride) * height,
                +[](gpointer s) { cairo_surface_destroy(static_cast<cairo_surface_t*>(s)); }, surface);
        xoj::util::GObjectSPtr<GdkTexture> tex(
                gdk_memory_texture_new(width, height, GDK_MEMORY_DEFAULT, bytes, static_cast<gsize>(stride)),
                xoj::util::adopt);
        g_bytes_unref(bytes);
        return tex;
    }

    void show(const PaintJob& job, const std::string& colors) {
        texture = textureFromSurface(job.pixels.get());
        textureScale = job.scale;
        painted = job.drawing;
        paintedWidth = job.width;
        paintedHeight = job.height;
        paintedColors = colors;
        state->lastPaint = job.took;
        state->noted.clear();
        if (std::exchange(state->noRoom, false)) {
            state->error.clear();
            describe();
        }
        if (job.took > SLOW && !state->notedSlow) {
            state->notedSlow = true;
            state->painter->note("drawing \"" + label + "\" took " + std::to_string(job.took.count()) +
                                 " ms to paint.");
        }
        gtk_widget_queue_draw(widget);
    }

    void setOverlay(std::shared_ptr<const Drawing> next) {
        overlay = std::move(next);
        paintOverlayNow();
        gtk_widget_queue_draw(widget);
    }

    void clearOverlay() {
        if (overlay || overlayTexture) {
            overlay.reset();
            dropOverlayTexture();
            gtk_widget_queue_draw(widget);
        }
    }

    void dropOverlayTexture() {
        overlayTexture.reset();
        if (overlayClaim) {
            overlayClaim.reset();
            wakeWithoutRoom();
        }
    }

    void paintOverlayNow() {
        if (!overlay || !state->painter) {
            dropOverlayTexture();
            return;
        }
        const int width = gtk_widget_get_width(widget);
        const int height = gtk_widget_get_height(widget);
        const double scale = screenScale();
        int bx = 0;
        int by = 0;
        int bw = 0;
        int bh = 0;
        if (!overlayBox(*overlay, width, height, scale, bx, by, bw, bh)) {
            dropOverlayTexture();
            return;
        }
        const auto bytes = static_cast<size_t>(std::ceil(bw * scale)) * static_cast<size_t>(std::ceil(bh * scale)) * 4;
        const auto total = state->painter->textureBytes();
        const size_t own = overlayClaim && overlayClaim->total == total ? overlayClaim->bytes : 0;
        if (*total - own + bytes > maxTextureBytes) {
            freeUnseen(total);
        }
        if (*total - own + bytes > maxTextureBytes) {
            dropOverlayTexture();
            noteOverlayProblem("not enough memory within the 64 MiB limit.");
            return;
        }
        const OverlayPaint paintedOverlay = paintOverlay(*overlay, width, height, scale);
        if (!paintedOverlay.pixels) {
            dropOverlayTexture();
            switch (paintedOverlay.status) {
                case OverlayStatus::TOO_HEAVY:
                    noteOverlayProblem("too complex for an overlay (no gradients, filled paths at most 100 steps, "
                                       "pictures at most 1 megapixel, at most 3000 steps).");
                    break;
                case OverlayStatus::TOO_SLOW:
                    noteOverlayProblem("painting took longer than 50 ms.");
                    break;
                case OverlayStatus::NO_MEMORY:
                    noteOverlayProblem("not enough memory to paint it.");
                    break;
                case OverlayStatus::OK:
                case OverlayStatus::EMPTY:
                    break;
            }
            return;
        }
        overlayTexture = textureFromSurface(paintedOverlay.pixels.get());
        overlayX = paintedOverlay.x;
        overlayY = paintedOverlay.y;
        overlayAreaWidth = width;
        overlayAreaHeight = height;
        overlayScale = scale;
        overlayColors = colorsOf(lookNow());
        const size_t before = overlayClaim ? overlayClaim->bytes : 0;
        overlayClaim.reset();
        overlayClaim = std::make_unique<Claim>(total, bytes);
        if (bytes < before) {
            wakeWithoutRoom();
        }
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
        release();
    }

    void unseen() {
        if ((texture || overlayTexture) && !forget) {
            forget = g_timeout_add(
                    static_cast<guint>(keepUnseen.count()),
                    +[](gpointer d) -> gboolean {
                        auto* self = static_cast<Area*>(d);
                        self->forget.consume();
                        self->dropTexture();
                        self->dropOverlayTexture();
                        return G_SOURCE_REMOVE;
                    },
                    this);
        }
    }

    void showError(GtkSnapshot* snapshot, int width) const {
        const bool dark = adw_style_manager_get_dark(adw_style_manager_get_default());
        const bool high = highContrastForTests || adw_style_manager_get_high_contrast(adw_style_manager_get_default());
        const std::string title = FS(_F("“{1}” cannot be drawn.") % label);
        const bool oneLine = gtk_widget_get_height(widget) < SHORTEST_ERROR;
        float y = 4;
        const auto text = [&](const std::string& words, const char* color) {
            const xoj::util::GObjectSPtr<PangoLayout> layout(gtk_widget_create_pango_layout(widget, words.c_str()),
                                                             xoj::util::adopt);
            pango_layout_set_width(layout.get(), std::max(width - 8, 1) * PANGO_SCALE);
            pango_layout_set_wrap(layout.get(), PANGO_WRAP_WORD_CHAR);
            if (oneLine) {
                pango_layout_set_ellipsize(layout.get(), PANGO_ELLIPSIZE_END);
            }
            const GdkRGBA rgba = *namedColor(color, dark, high);
            const graphene_point_t at = GRAPHENE_POINT_INIT(4, y);
            gtk_snapshot_save(snapshot);
            gtk_snapshot_translate(snapshot, &at);
            gtk_snapshot_append_layout(snapshot, layout.get(), &rgba);
            gtk_snapshot_restore(snapshot);
            int height = 0;
            pango_layout_get_pixel_size(layout.get(), nullptr, &height);
            y += static_cast<float>(height) + 6;
        };
        // A low area has room for one line: the whole of it is in the tooltip
        if (oneLine) {
            text(title + " " + state->error, "text");
            return;
        }
        text(title, "text");
        text(state->error, "dimmed");
    }

    void describe() {
        const std::string description =
                showsError() ? FS(_F("“{1}” cannot be drawn.") % label) + " " + state->error : state->words;
        gtk_widget_set_tooltip_text(widget, showsError() ? description.c_str() : nullptr);
        gtk_accessible_update_property(GTK_ACCESSIBLE(widget), GTK_ACCESSIBLE_PROPERTY_LABEL, label.c_str(),
                                       GTK_ACCESSIBLE_PROPERTY_DESCRIPTION, description.c_str(), -1);
    }

    GtkWidget* const widget;
    const std::shared_ptr<AreaState> state;
    std::string label;
    AreaSize size;
    std::string cursor;

    xoj::util::GObjectSPtr<GdkTexture> texture;
    double textureScale = 0;
    std::shared_ptr<const Drawing> painted;  ///< What the texture shows
    int paintedWidth = 0;
    int paintedHeight = 0;
    std::unique_ptr<Claim> claim;
    std::shared_ptr<PaintJob> painting;  ///< Set while a thread paints, also after it was given up

    std::shared_ptr<const Drawing> overlay;
    xoj::util::GObjectSPtr<GdkTexture> overlayTexture;
    int overlayX = 0;
    int overlayY = 0;
    int overlayAreaWidth = 0;
    int overlayAreaHeight = 0;
    double overlayScale = 0;
    std::string overlayColors;
    std::unique_ptr<Claim> overlayClaim;
    std::unique_ptr<AreaInput> input;

    xoj::util::GSourceURef retry;
    xoj::util::GSourceURef giveUp;
    xoj::util::GSourceURef forget;
    std::vector<std::pair<xoj::util::GObjectSPtr<GObject>, gulong>> signals;
    xoj::util::GObjectSPtr<GdkFrameClock> frameClock;
    gulong layoutSignal = 0;
    xoj::util::GObjectSPtr<GdkSurface> surface;
    gulong scaleSignal = 0;
    gulong stateSignal = 0;
    guint tick = 0;
    gint64 ranInFrame = -1;
    bool pending = true;
    Sight lastSight = Sight::NONE;
    bool waitingForPlace = false;
    bool waitingForFree = false;  ///< The painter will say when it may be asked again
    std::string paintedColors;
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

void updateDrawingArea(GtkWidget* area, const std::string& label, const AreaSize& size, const std::string& cursor) {
    areaOf(area)->update(label, size, cursor);
}

void pokeDrawingArea(GtkWidget* area) { areaOf(area)->poke(); }

namespace test {
GdkTexture* areaTexture(GtkWidget* area) { return areaOf(area)->shownTexture(); }
GdkTexture* areaOverlayTexture(GtkWidget* area) { return areaOf(area)->shownOverlayTexture(); }
void areaOverlayOrigin(GtkWidget* area, int& x, int& y) { areaOf(area)->overlayOrigin(x, y); }
void areaPinchBegin(GtkWidget* area, double cx, double cy) { areaOf(area)->inputHandler().simulatePinchBegin(cx, cy); }
void areaPinchChange(GtkWidget* area, double scale, double cx, double cy) {
    areaOf(area)->inputHandler().simulatePinchChange(scale, cx, cy);
}
void areaPinchEnd(GtkWidget* area) { areaOf(area)->inputHandler().simulatePinchEnd(); }
bool areaWheel(GtkWidget* area, double dy, bool ctrl, double x, double y) {
    return areaOf(area)->inputHandler().simulateWheel(dy, ctrl, x, y);
}
std::string areaError(GtkWidget* area) { return areaOf(area)->shownError(); }
bool areaIsPainting(GtkWidget* area) { return areaOf(area)->isPainting(); }
size_t countAreas() { return areas().size(); }
void setAreaScale(double scale) { scaleForTests = scale; }
void setWindowState(int state) { stateForTests = state; }
void setKeepUnseen(std::chrono::milliseconds time) { keepUnseen = time; }
void setMaxTextureBytes(size_t bytes) { maxTextureBytes = bytes; }
size_t claimedBytes() {
    size_t all = 0;
    for (const Area* area: areas()) {
        all += area->claimed();
    }
    return all;
}
void setHighContrast(bool high) { highContrastForTests = high; }
}  // namespace test

}  // namespace xoj::blocks
