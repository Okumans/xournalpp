#include "PageThumbnailGrid.h"

#include <algorithm>           // for min, max, count
#include <condition_variable>  // for condition_variable
#include <mutex>               // for mutex, unique_lock
#include <string>              // for string, to_string
#include <utility>             // for move

#include "util/PlaceholderString.h"  // for PlaceholderString
#include "util/Util.h"               // for execInUiThread
#include "util/i18n.h"               // for FS, _F
#include "util/safe_casts.h"         // for round_cast

namespace xoj::popup {

namespace {
/// Room around the thumbnails, for the frame of a selected page
constexpr int CARD_PADDING = 8;
constexpr int MIN_THUMBNAIL_SIZE = 12;
/// Thumbnails are rendered for HiDPI screens
constexpr int RENDER_SCALE = 2;
}  // namespace

struct PageThumbnailGrid::WorkerState {
    std::mutex mutex;
    std::condition_variable wakeUp;
    std::vector<size_t> queue;
    bool cancelled = false;

    bool isCancelled() {
        std::lock_guard lock(mutex);
        return cancelled;
    }
    /// Waits for a page to render. The page that came into view last goes first.
    std::optional<size_t> next() {
        std::unique_lock lock(mutex);
        wakeUp.wait(lock, [this] { return cancelled || !queue.empty(); });
        if (cancelled) {
            return std::nullopt;
        }
        const size_t page = queue.back();
        queue.pop_back();
        return page;
    }
};

PageThumbnailGrid::PageThumbnailGrid(GtkFlowBox* flowBox, const std::vector<Size>& pages, Size maxThumbnail,
                                     RendererFactory renderer, std::function<void()> selectionChanged):
        flowBox(flowBox),
        scroller(gtk_widget_get_ancestor(GTK_WIDGET(flowBox), GTK_TYPE_SCROLLED_WINDOW)),
        selection(pages.size(), gtk_flow_box_get_selection_mode(flowBox) == GTK_SELECTION_NONE),
        selectionChanged(std::move(selectionChanged)),
        rendererFactory(std::move(renderer)),
        state(std::make_shared<WorkerState>()) {
    this->flowBoxRef.reset(GTK_WIDGET(flowBox), xoj::util::ref);
    this->cards.reserve(pages.size());
    for (size_t i = 0; i < pages.size(); ++i) {
        const double width = std::max(1.0, pages[i].width);
        const double height = std::max(1.0, pages[i].height);
        const double scale = std::min(maxThumbnail.width / width, maxThumbnail.height / height);
        this->cards.push_back(Card{this, i, std::max(MIN_THUMBNAIL_SIZE, round_cast<int>(width * scale)),
                                   std::max(MIN_THUMBNAIL_SIZE, round_cast<int>(height * scale)), scale});
    }
    for (auto& card: this->cards) {
        createCard(card, maxThumbnail);
    }
    setSelection(this->selection);

    if (this->scroller) {
        this->vadjustment.reset(gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(this->scroller)),
                                xoj::util::ref);
        this->scrollSignal = g_signal_connect_swapped(this->vadjustment.get(), "value-changed",
                                                      G_CALLBACK(+[](PageThumbnailGrid* self) {
                                                          for (auto& card: self->cards) {
                                                              self->requestIfInView(card);
                                                          }
                                                      }),
                                                      this);
        // A resized window shows other cards too
        this->resizeSignal =
                g_signal_connect_swapped(this->vadjustment.get(), "changed",
                                         G_CALLBACK(+[](PageThumbnailGrid* self) { self->refresh(); }), this);
    }
    if (flowBoxSelects()) {
        this->selectionSignal = g_signal_connect_swapped(
                flowBox, "selected-children-changed",
                G_CALLBACK(+[](PageThumbnailGrid* self) { self->showFlowBoxSelection(); }), this);
    }
}

bool PageThumbnailGrid::flowBoxSelects() const {
    return gtk_flow_box_get_selection_mode(this->flowBox) != GTK_SELECTION_NONE;
}

void PageThumbnailGrid::showFlowBoxSelection() {
    std::vector<bool> selected(this->cards.size(), false);
    for (const auto& card: this->cards) {
        selected[card.page] = gtk_flow_box_child_is_selected(GTK_FLOW_BOX_CHILD(card.child));
    }
    setSelection(std::move(selected));
}

void PageThumbnailGrid::refresh() {
    for (auto& card: this->cards) {
        if (!card.requested) {
            gtk_widget_queue_draw(card.thumbnail);
        }
    }
}

void PageThumbnailGrid::setNote(size_t page, const std::string& note) {
    Card& card = this->cards[page];
    GtkWidget* label = gtk_label_new(note.c_str());
    gtk_widget_add_css_class(label, "caption");
    gtk_widget_add_css_class(label, "dim-label");
    gtk_box_append(GTK_BOX(card.box), label);
    const std::string description = FS(_F("Page {1}") % (page + 1)) + ", " + note;
    gtk_accessible_update_property(GTK_ACCESSIBLE(card.child), GTK_ACCESSIBLE_PROPERTY_LABEL, description.c_str(), -1);
}

PageThumbnailGrid::~PageThumbnailGrid() {
    stop();
    if (this->scrollSignal) {
        g_signal_handler_disconnect(this->vadjustment.get(), this->scrollSignal);
        g_signal_handler_disconnect(this->vadjustment.get(), this->resizeSignal);
    }
    // Before the cards go: removing the selected one changes the selection
    if (this->selectionSignal) {
        g_signal_handler_disconnect(this->flowBox, this->selectionSignal);
    }
    // The cards refer to this
    for (auto& card: this->cards) {
        gtk_flow_box_remove(this->flowBox, card.child);
    }
}

void PageThumbnailGrid::createCard(Card& card, Size maxThumbnail) {
    card.thumbnail = gtk_drawing_area_new();
    gtk_widget_set_size_request(card.thumbnail, card.width, card.height);
    gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(card.thumbnail), draw, &card, nullptr);

    GtkWidget* frame = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_add_css_class(frame, "page-thumb-frame");
    gtk_widget_set_overflow(frame, GTK_OVERFLOW_HIDDEN);
    gtk_box_append(GTK_BOX(frame), card.thumbnail);

    GtkWidget* overlay = gtk_overlay_new();
    gtk_widget_add_css_class(overlay, "page-thumb-wrap");
    gtk_widget_set_valign(overlay, GTK_ALIGN_END);
    gtk_overlay_set_child(GTK_OVERLAY(overlay), frame);
    // The check mark says that pages can be toggled
    if (!flowBoxSelects()) {
        GtkWidget* badge = gtk_image_new_from_icon_name("object-select-symbolic");
        gtk_image_set_pixel_size(GTK_IMAGE(badge), 12);
        gtk_widget_add_css_class(badge, "page-select-badge");
        gtk_widget_set_halign(badge, GTK_ALIGN_END);
        gtk_widget_set_valign(badge, GTK_ALIGN_START);
        gtk_widget_set_margin_top(badge, 4);
        gtk_widget_set_margin_end(badge, 4);
        gtk_widget_set_can_target(badge, false);
        gtk_overlay_add_overlay(GTK_OVERLAY(overlay), badge);
    }

    // All cards have the same size, whatever the format of the page
    GtkWidget* center = gtk_center_box_new();
    gtk_widget_set_size_request(center, round_cast<int>(maxThumbnail.width) + CARD_PADDING,
                                round_cast<int>(maxThumbnail.height) + CARD_PADDING);
    gtk_center_box_set_center_widget(GTK_CENTER_BOX(center), overlay);

    GtkWidget* number = gtk_label_new(std::to_string(card.page + 1).c_str());
    for (const char* cssClass: {"page-number-label", "caption", "numeric"}) {
        gtk_widget_add_css_class(number, cssClass);
    }
    gtk_widget_set_halign(number, GTK_ALIGN_CENTER);

    card.box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    gtk_widget_add_css_class(card.box, "pdf-page-card");
    gtk_box_append(GTK_BOX(card.box), center);
    gtk_box_append(GTK_BOX(card.box), number);

    card.child = gtk_flow_box_child_new();
    gtk_widget_add_css_class(card.child, "pdf-page-item");
    gtk_flow_box_child_set_child(GTK_FLOW_BOX_CHILD(card.child), card.box);
    const std::string label = FS(_F("Page {1}") % (card.page + 1));
    gtk_accessible_update_property(GTK_ACCESSIBLE(card.child), GTK_ACCESSIBLE_PROPERTY_LABEL, label.c_str(), -1);

    gtk_flow_box_append(this->flowBox, card.child);
    if (flowBoxSelects()) {
        return;  // The flow box handles the clicks and the keys, and activates a card
    }

    GtkGesture* click = gtk_gesture_click_new();
    g_signal_connect(click, "released", G_CALLBACK(+[](GtkGestureClick* gesture, int, double, double, gpointer d) {
                         auto* card = static_cast<Card*>(d);
                         const auto modifiers =
                                 gtk_event_controller_get_current_event_state(GTK_EVENT_CONTROLLER(gesture));
                         card->grid->toggle(card->page, modifiers & GDK_SHIFT_MASK);
                     }),
                     &card);
    gtk_widget_add_controller(card.child, GTK_EVENT_CONTROLLER(click));

    GtkEventController* keys = gtk_event_controller_key_new();
    g_signal_connect(keys, "key-pressed",
                     G_CALLBACK(+[](GtkEventControllerKey*, guint key, guint, GdkModifierType modifiers,
                                    gpointer d) -> gboolean {
                         auto* card = static_cast<Card*>(d);
                         switch (key) {
                             case GDK_KEY_space:
                             case GDK_KEY_KP_Space:
                             case GDK_KEY_Return:
                             case GDK_KEY_KP_Enter:
                                 card->grid->toggle(card->page, modifiers & GDK_SHIFT_MASK);
                                 return true;
                             default:
                                 return false;
                         }
                     }),
                     &card);
    gtk_widget_add_controller(card.child, keys);
}

const std::vector<bool>& PageThumbnailGrid::getSelection() const { return this->selection; }

size_t PageThumbnailGrid::getSelectedCount() const {
    return static_cast<size_t>(std::count(this->selection.begin(), this->selection.end(), true));
}

void PageThumbnailGrid::setSelection(std::vector<bool> newSelection) {
    newSelection.resize(this->cards.size());
    this->selection = std::move(newSelection);
    for (auto& card: this->cards) {
        const bool selected = this->selection[card.page];
        if (selected) {
            gtk_widget_add_css_class(card.box, "is-selected");
        } else {
            gtk_widget_remove_css_class(card.box, "is-selected");
        }
        gtk_accessible_update_state(GTK_ACCESSIBLE(card.child), GTK_ACCESSIBLE_STATE_SELECTED, selected, -1);
    }
}

void PageThumbnailGrid::userSelects(std::vector<bool> newSelection) {
    setSelection(std::move(newSelection));
    this->selectionChanged();
}

void PageThumbnailGrid::toggle(size_t page, bool extendFromLast) {
    if (page >= this->cards.size()) {
        return;
    }
    auto next = this->selection;
    if (extendFromLast && this->lastToggled) {
        const auto [first, last] = std::minmax(*this->lastToggled, page);
        for (size_t i = first; i <= last; ++i) {
            next[i] = this->selection[*this->lastToggled];
        }
    } else {
        next[page] = !next[page];
        this->lastToggled = page;
    }
    userSelects(std::move(next));
}

void PageThumbnailGrid::selectAll() { userSelects(std::vector<bool>(this->cards.size(), true)); }

void PageThumbnailGrid::selectNone() { userSelects(std::vector<bool>(this->cards.size(), false)); }

void PageThumbnailGrid::invertSelection() {
    auto next = this->selection;
    next.flip();
    userSelects(std::move(next));
}

void PageThumbnailGrid::scrollTo(size_t page) {
    if (!this->scroller || page >= this->cards.size()) {
        return;
    }
    this->pendingScroll = page;
    if (tryScroll()) {
        cancelScroll();
    } else if (this->scrollTickId == 0) {
        this->scrollTickId = gtk_widget_add_tick_callback(
                GTK_WIDGET(this->flowBox),
                +[](GtkWidget*, GdkFrameClock*, gpointer d) -> gboolean {
                    auto* self = static_cast<PageThumbnailGrid*>(d);
                    if (!self->tryScroll()) {
                        return G_SOURCE_CONTINUE;
                    }
                    self->scrollTickId = 0;
                    self->pendingScroll.reset();
                    return G_SOURCE_REMOVE;
                },
                this, nullptr);
    }
}

bool PageThumbnailGrid::tryScroll() {
    GtkWidget* child = this->cards[*this->pendingScroll].child;
    GtkAdjustment* vadj = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(this->scroller));
    graphene_rect_t bounds;
    if (gtk_adjustment_get_page_size(vadj) <= 0 || gtk_widget_get_height(child) <= 0 ||
        !gtk_widget_compute_bounds(child, this->scroller, &bounds)) {
        return false;
    }
    const double top = gtk_adjustment_get_value(vadj) + bounds.origin.y;
    gtk_adjustment_clamp_page(vadj, top, top + bounds.size.height);
    return true;
}

void PageThumbnailGrid::cancelScroll() {
    if (this->scrollTickId != 0) {
        gtk_widget_remove_tick_callback(GTK_WIDGET(this->flowBox), this->scrollTickId);
        this->scrollTickId = 0;
    }
    this->pendingScroll.reset();
}

void PageThumbnailGrid::draw(GtkDrawingArea*, cairo_t* cr, int width, int height, gpointer d) {
    auto* card = static_cast<Card*>(d);
    if (card->surface) {
        cairo_set_source_surface(cr, card->surface.get(), 0, 0);
    } else {
        cairo_set_source_rgb(cr, 1, 1, 1);
        // Not enough on its own: GTK also draws what is scrolled out of view, and draws nothing again upon scrolling
        card->grid->requestIfInView(*card);
    }
    cairo_rectangle(cr, 0, 0, width, height);
    cairo_fill(cr);
}

bool PageThumbnailGrid::isInView(const Card& card) const {
    graphene_rect_t bounds;
    return !this->scroller || (gtk_widget_compute_bounds(card.child, this->scroller, &bounds) &&
                               bounds.origin.y + bounds.size.height > 0 &&
                               bounds.origin.y < static_cast<float>(gtk_widget_get_height(this->scroller)));
}

void PageThumbnailGrid::requestIfInView(Card& card) {
    if (card.requested || !this->rendererFactory || !gtk_widget_get_child_visible(card.child) || !isInView(card)) {
        return;
    }
    card.requested = true;
    if (!this->worker.joinable()) {
        startWorker();
    }
    {
        std::lock_guard lock(this->state->mutex);
        this->state->queue.push_back(card.page);
    }
    this->state->wakeUp.notify_one();
}

void PageThumbnailGrid::startWorker() {
    struct Target {
        int width;
        int height;
        double scale;
    };
    std::vector<Target> targets;
    targets.reserve(this->cards.size());
    for (const auto& card: this->cards) {
        targets.push_back({card.width, card.height, card.scale});
    }

    // The worker must not touch the grid: it only hands the surfaces over to the UI thread
    this->worker = std::thread([this, state = this->state, factory = this->rendererFactory,
                                targets = std::move(targets)] {
        const Renderer render = factory();
        if (!render) {
            return;
        }
        while (const auto page = state->next()) {
            const auto [width, height, scale] = targets[*page];
            xoj::util::CairoSurfaceSPtr surface(
                    cairo_image_surface_create(CAIRO_FORMAT_ARGB32, width * RENDER_SCALE, height * RENDER_SCALE),
                    xoj::util::adopt);
            cairo_surface_set_device_scale(surface.get(), RENDER_SCALE, RENDER_SCALE);
            xoj::util::CairoSPtr cr(cairo_create(surface.get()), xoj::util::adopt);
            cairo_set_source_rgb(cr.get(), 1, 1, 1);
            cairo_paint(cr.get());
            cairo_scale(cr.get(), scale, scale);
            render(*page, cr.get());

            Util::execInUiThread([this, state, page = *page, surface = std::move(surface)]() {
                if (state->isCancelled()) {
                    return;  // The grid may be gone
                }
                auto& card = this->cards[page];
                card.surface = surface;
                gtk_widget_queue_draw(card.thumbnail);
            });
        }
    });
}

void PageThumbnailGrid::stop() {
    cancelScroll();
    {
        std::lock_guard lock(this->state->mutex);
        this->state->cancelled = true;
    }
    this->state->wakeUp.notify_all();
    if (this->worker.joinable()) {
        this->worker.join();
    }
    this->rendererFactory = nullptr;
}

}  // namespace xoj::popup
