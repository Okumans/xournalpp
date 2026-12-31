#include "LazyFlowBox.h"

#include <algorithm>  // for max, min, rotate, any_of
#include <utility>    // for exchange, pair

#include "util/safe_casts.h"  // for as_signed

using xoj::widgets::LazyFlowBox;

namespace {
struct XojLazyFlowBox {
    GtkWidget parent_instance;
    LazyFlowBox* owner;  ///< nullptr when it is gone: GTK can keep the widget for longer
};
struct XojLazyFlowBoxClass {
    GtkWidgetClass parent_class;
};
GType xoj_lazy_flow_box_get_type();
G_DEFINE_TYPE(XojLazyFlowBox, xoj_lazy_flow_box, GTK_TYPE_WIDGET)

struct XojLazyFlowItem {
    GtkWidget parent_instance;
};
struct XojLazyFlowItemClass {
    GtkWidgetClass parent_class;
};
GType xoj_lazy_flow_item_get_type();
G_DEFINE_TYPE(XojLazyFlowItem, xoj_lazy_flow_item, GTK_TYPE_WIDGET)

LazyFlowBox* ownerOf(GtkWidget* widget) { return reinterpret_cast<XojLazyFlowBox*>(widget)->owner; }

/// In parts of the height of the visible part: widgets are made in this distance of it ...
constexpr double MADE_WITHIN = 0.5;
/// ... and go at this one, so that a small scroll to and fro does not make them again
constexpr double KEPT_WITHIN = 1.0;
}  // namespace

/// The functions of the widget class
struct LazyFlowBox::Class {
    static void measure(GtkWidget* widget, GtkOrientation orientation, int forSize, int* minimum, int* natural, int*,
                        int*) {
        auto* self = ownerOf(widget);
        if (!self) {
            return;
        }
        if (orientation == GTK_ORIENTATION_HORIZONTAL) {
            self->updateSizes();
            *minimum = FlowLayout::minimumWidth(self->sizes);
            *natural = FlowLayout::naturalWidth(self->sizes, self->spec);
        } else {
            // Without a width: GTK asks for the lowest height then
            self->updateSizes();
            *minimum = *natural =
                    self->heightForWidth(forSize > 0 ? forSize : FlowLayout::naturalWidth(self->sizes, self->spec));
        }
    }
    static void allocate(GtkWidget* widget, int width, int, int) {
        if (auto* self = ownerOf(widget)) {
            self->allocate(width);
        }
    }
    static void map(GtkWidget* widget) {
        GTK_WIDGET_CLASS(xoj_lazy_flow_box_parent_class)->map(widget);
        if (auto* self = ownerOf(widget)) {
            // While it was hidden, the room for it may have changed. GTK allocates it only if that is so
            self->laidOut = false;
            gtk_widget_queue_allocate(widget);
        }
    }
    static gboolean focus(GtkWidget* widget, GtkDirectionType direction) {
        auto* self = ownerOf(widget);
        return self && self->focus(direction);
    }
    static gboolean moveCursor(GtkWidget* widget, GVariant* args, gpointer) {
        int step = 0;
        int count = 0;
        g_variant_get(args, "(ii)", &step, &count);
        auto* self = ownerOf(widget);
        return self && self->moveFocus(static_cast<GtkMovementStep>(step), count);
    }
    static void dispose(GObject* object) {
        while (GtkWidget* c = gtk_widget_get_first_child(GTK_WIDGET(object))) {
            gtk_widget_unparent(c);
        }
        G_OBJECT_CLASS(xoj_lazy_flow_box_parent_class)->dispose(object);
    }
};

namespace {
void xoj_lazy_flow_box_class_init(XojLazyFlowBoxClass* klass) {
    G_OBJECT_CLASS(klass)->dispose = LazyFlowBox::Class::dispose;
    auto* widgetClass = GTK_WIDGET_CLASS(klass);
    widgetClass->measure = LazyFlowBox::Class::measure;
    widgetClass->size_allocate = LazyFlowBox::Class::allocate;
    widgetClass->map = LazyFlowBox::Class::map;
    widgetClass->focus = LazyFlowBox::Class::focus;
    widgetClass->get_request_mode = +[](GtkWidget*) { return GTK_SIZE_REQUEST_HEIGHT_FOR_WIDTH; };
    gtk_widget_class_set_css_name(widgetClass, "flowbox");
    gtk_widget_class_set_accessible_role(widgetClass, GTK_ACCESSIBLE_ROLE_GRID);

    // Those of GtkFlowBox. What Shift and Ctrl do to a selection there is up to the owner of the list
    struct Move {
        guint key;
        GtkMovementStep step;
        int count;
    };
    for (const Move& move: {Move{GDK_KEY_Home, GTK_MOVEMENT_BUFFER_ENDS, -1},
                            {GDK_KEY_KP_Home, GTK_MOVEMENT_BUFFER_ENDS, -1},
                            {GDK_KEY_End, GTK_MOVEMENT_BUFFER_ENDS, 1},
                            {GDK_KEY_KP_End, GTK_MOVEMENT_BUFFER_ENDS, 1},
                            {GDK_KEY_Up, GTK_MOVEMENT_DISPLAY_LINES, -1},
                            {GDK_KEY_KP_Up, GTK_MOVEMENT_DISPLAY_LINES, -1},
                            {GDK_KEY_Down, GTK_MOVEMENT_DISPLAY_LINES, 1},
                            {GDK_KEY_KP_Down, GTK_MOVEMENT_DISPLAY_LINES, 1},
                            {GDK_KEY_Page_Up, GTK_MOVEMENT_PAGES, -1},
                            {GDK_KEY_KP_Page_Up, GTK_MOVEMENT_PAGES, -1},
                            {GDK_KEY_Page_Down, GTK_MOVEMENT_PAGES, 1},
                            {GDK_KEY_KP_Page_Down, GTK_MOVEMENT_PAGES, 1},
                            {GDK_KEY_Left, GTK_MOVEMENT_VISUAL_POSITIONS, -1},
                            {GDK_KEY_KP_Left, GTK_MOVEMENT_VISUAL_POSITIONS, -1},
                            {GDK_KEY_Right, GTK_MOVEMENT_VISUAL_POSITIONS, 1},
                            {GDK_KEY_KP_Right, GTK_MOVEMENT_VISUAL_POSITIONS, 1}}) {
        for (const int modifiers: {0, int(GDK_SHIFT_MASK), int(GDK_CONTROL_MASK), GDK_SHIFT_MASK | GDK_CONTROL_MASK}) {
            gtk_widget_class_add_binding(widgetClass, move.key, static_cast<GdkModifierType>(modifiers),
                                         LazyFlowBox::Class::moveCursor, "(ii)", static_cast<int>(move.step),
                                         move.count);
        }
    }
}
void xoj_lazy_flow_box_init(XojLazyFlowBox*) {}

void xoj_lazy_flow_item_class_init(XojLazyFlowItemClass* klass) {
    G_OBJECT_CLASS(klass)->dispose = +[](GObject* object) {
        while (GtkWidget* c = gtk_widget_get_first_child(GTK_WIDGET(object))) {
            gtk_widget_unparent(c);
        }
        G_OBJECT_CLASS(xoj_lazy_flow_item_parent_class)->dispose(object);
    };
    gtk_widget_class_set_layout_manager_type(GTK_WIDGET_CLASS(klass), GTK_TYPE_BIN_LAYOUT);
    gtk_widget_class_set_css_name(GTK_WIDGET_CLASS(klass), "flowboxchild");
    gtk_widget_class_set_accessible_role(GTK_WIDGET_CLASS(klass), GTK_ACCESSIBLE_ROLE_GRID_CELL);
}
void xoj_lazy_flow_item_init(XojLazyFlowItem* self) { gtk_widget_set_focusable(GTK_WIDGET(self), true); }
}  // namespace

LazyFlowBox::LazyFlowBox(Client& client, const FlowLayout::Spec& spec):
        client(client),
        spec(spec),
        widget(GTK_WIDGET(g_object_new(xoj_lazy_flow_box_get_type(), nullptr)), xoj::util::adopt) {
    reinterpret_cast<XojLazyFlowBox*>(this->widget.get())->owner = this;
}

LazyFlowBox::~LazyFlowBox() {
    reset(0);
    for (GtkWidget* probe: this->probes) {
        gtk_widget_unparent(probe);
    }
    if (this->vadjustment) {
        g_signal_handlers_disconnect_by_data(this->vadjustment.get(), this);
    }
    reinterpret_cast<XojLazyFlowBox*>(this->widget.get())->owner = nullptr;
}

void LazyFlowBox::followScroller(GtkScrolledWindow* scroller) {
    this->scrolled = gtk_scrolled_window_get_child(scroller);
    if (GTK_IS_VIEWPORT(this->scrolled)) {
        this->scrolled = gtk_viewport_get_child(GTK_VIEWPORT(this->scrolled));
    }
    this->vadjustment.reset(gtk_scrolled_window_get_vadjustment(scroller), xoj::util::ref);
    // The items stay where they are in the list. Only if some come into sight there is something to do.
    const auto onScrolled = +[](GtkAdjustment*, gpointer d) {
        auto* self = static_cast<LazyFlowBox*>(d);
        if (!self->isInSight()) {
            gtk_widget_queue_allocate(self->widget.get());
        }
    };
    g_signal_connect(this->vadjustment.get(), "value-changed", G_CALLBACK(onScrolled), this);
    g_signal_connect(this->vadjustment.get(), "changed", G_CALLBACK(onScrolled), this);
}

GtkWidget* LazyFlowBox::newItem(GtkWidget* content) {
    auto* item = GTK_WIDGET(g_object_new(xoj_lazy_flow_item_get_type(), nullptr));
    gtk_widget_set_parent(content, item);
    return item;
}

void LazyFlowBox::addProbe(GtkWidget* probe) {
    gtk_widget_set_child_visible(probe, false);
    gtk_widget_set_focusable(probe, false);
    gtk_accessible_update_state(GTK_ACCESSIBLE(probe), GTK_ACCESSIBLE_STATE_HIDDEN, true, -1);
    gtk_widget_set_parent(probe, this->widget.get());
    this->probes.push_back(probe);
}

// The items

void LazyFlowBox::drop(size_t index) {
    if (GtkWidget* item = std::exchange(this->items[index], nullptr)) {
        gtk_widget_unparent(item);
        this->client.dropItem(index);
    }
}

void LazyFlowBox::reset(size_t count) {
    for (size_t i = 0; i < this->items.size(); ++i) {
        drop(i);
    }
    this->items.assign(count, nullptr);
    resize();
}

void LazyFlowBox::insert(size_t index) {
    this->items.insert(this->items.begin() + as_signed(index), nullptr);
    resize();
}

void LazyFlowBox::remove(size_t index) {
    drop(index);
    this->items.erase(this->items.begin() + as_signed(index));
    resize();
}

void LazyFlowBox::move(size_t from, size_t to) {
    const auto at = [this](size_t i) { return this->items.begin() + as_signed(i); };
    if (from < to) {
        std::rotate(at(from), at(from) + 1, at(to) + 1);
    } else {
        std::rotate(at(to), at(from), at(from) + 1);
    }
    if (GtkWidget* item = this->items[to]) {
        // The order of the widgets is the one which a screen reader goes by
        const auto next = std::find_if(at(to) + 1, this->items.end(), [](GtkWidget* w) { return w != nullptr; });
        gtk_widget_insert_before(item, this->widget.get(), next == this->items.end() ? nullptr : *next);
    }
    resize();
}

void LazyFlowBox::resize() {
    this->sizes.clear();
    this->layoutWidth.reset();
    this->measuredWidth.reset();
    this->laidOut = false;
    gtk_widget_queue_resize(this->widget.get());
}

std::optional<size_t> LazyFlowBox::indexOf(GtkWidget* item) const {
    const auto it = item ? std::find(this->items.begin(), this->items.end(), item) : this->items.end();
    return it == this->items.end() ? std::nullopt : std::make_optional(static_cast<size_t>(it - this->items.begin()));
}

GtkWidget* LazyFlowBox::ensureItem(size_t index) {
    if (!this->items[index]) {
        GtkWidget* item = this->client.makeItem(index);
        const auto next = std::find_if(this->items.begin() + as_signed(index), this->items.end(),
                                       [](GtkWidget* w) { return w != nullptr; });
        gtk_widget_insert_before(item, this->widget.get(), next == this->items.end() ? nullptr : *next);
        this->items[index] = item;
        // At once: GTK scrolls to the place of a widget which gets the focus
        allocateItem(index);
    }
    return this->items[index];
}

void LazyFlowBox::announcePositions() {
    const auto count = static_cast<int>(this->items.size());
    for (int i = 0; i < count; ++i) {
        if (GtkWidget* item = this->items[static_cast<size_t>(i)]) {
            gtk_accessible_update_relation(GTK_ACCESSIBLE(item), GTK_ACCESSIBLE_RELATION_POS_IN_SET, i + 1,
                                           GTK_ACCESSIBLE_RELATION_SET_SIZE, count, -1);
        }
    }
}

// The layout

void LazyFlowBox::updateSizes() {
    if (!this->client.measureItemFrame() && this->sizes.size() == this->items.size()) {
        return;
    }
    this->sizes.resize(this->items.size());
    for (size_t i = 0; i < this->sizes.size(); ++i) {
        this->sizes[i] = this->client.getItemSize(i);
    }
    this->layoutWidth.reset();
    this->measuredWidth.reset();
}

void LazyFlowBox::updateLayout(int width) {
    if (this->layoutWidth != width) {
        this->layout = FlowLayout(this->sizes, this->spec, width);
        this->layoutWidth = width;
    }
}

int LazyFlowBox::heightForWidth(int forWidth) {
    if (this->measuredWidth != forWidth) {
        this->measuredHeight = this->layoutWidth == forWidth ?
                                       this->layout.getHeight() :
                                       FlowLayout(this->sizes, this->spec, forWidth).getHeight();
        this->measuredWidth = forWidth;
    }
    return this->measuredHeight;
}

GdkRectangle LazyFlowBox::placeOf(size_t index) const {
    GdkRectangle place = this->layout.getPlace(index);
    if (gtk_widget_get_direction(this->widget.get()) == GTK_TEXT_DIR_RTL) {
        place.x = this->layoutWidth.value_or(0) - place.x - place.width;
    }
    return place;
}

std::pair<double, double> LazyFlowBox::getSight(double margin) const {
    graphene_point_t origin{};
    const graphene_point_t zero{};
    if (!this->vadjustment || !gtk_widget_compute_point(this->widget.get(), this->scrolled, &zero, &origin)) {
        return {};
    }
    const double top = gtk_adjustment_get_value(this->vadjustment.get()) - static_cast<double>(origin.y);
    const double height = gtk_adjustment_get_page_size(this->vadjustment.get());
    return {top - margin * height, top + (1 + margin) * height};
}

/// Whether all items which can be seen have a widget
bool LazyFlowBox::isInSight() const {
    if (!this->layoutWidth) {
        return true;  // It is laid out again in any case
    }
    const auto [top, bottom] = getSight(MADE_WITHIN / 2);
    const auto [first, last] = this->layout.getItemsBetween(top, bottom);
    return std::none_of(this->items.begin() + as_signed(first), this->items.begin() + as_signed(last),
                        [](GtkWidget* w) { return w == nullptr; });
}

void LazyFlowBox::allocateItem(size_t index) {
    GtkWidget* item = this->items[index];
    GdkRectangle place = placeOf(index);
    // GTK wants to be asked first. A widget can be a little larger than announced, for a bold number
    int width = 0;
    int height = 0;
    gtk_widget_measure(item, GTK_ORIENTATION_HORIZONTAL, -1, &width, nullptr, nullptr, nullptr);
    place.width = std::max(place.width, width);
    gtk_widget_measure(item, GTK_ORIENTATION_VERTICAL, place.width, &height, nullptr, nullptr, nullptr);
    place.height = std::max(place.height, height);
    gtk_widget_size_allocate(item, &place, -1);
}

void LazyFlowBox::allocate(int newWidth) {
    const bool changed = std::exchange(this->width, newWidth) != newWidth || !this->laidOut;
    updateSizes();
    updateLayout(newWidth);

    const auto [keptTop, keptBottom] = getSight(KEPT_WITHIN);
    const auto [firstKept, lastKept] = this->layout.getItemsBetween(keptTop, keptBottom);
    const auto focused = getFocusedItem();
    for (size_t i = 0; i < this->items.size(); ++i) {
        if ((i < firstKept || i >= lastKept) && i != focused) {
            drop(i);
        }
    }
    const auto [top, bottom] = getSight(MADE_WITHIN);
    const auto [first, last] = this->layout.getItemsBetween(top, bottom);
    for (size_t i = first; i < last; ++i) {
        ensureItem(i);
    }
    for (size_t i = 0; i < this->items.size(); ++i) {
        if (this->items[i]) {
            allocateItem(i);
        }
    }
    for (GtkWidget* probe: this->probes) {
        GtkRequisition size;
        gtk_widget_get_preferred_size(probe, &size, nullptr);
        const GdkRectangle nowhere{0, 0, size.width, size.height};
        gtk_widget_size_allocate(probe, &nowhere, -1);
    }
    announcePositions();
    this->laidOut = true;
    if (changed) {
        this->client.listLaidOut();
    }
}

std::optional<GdkRectangle> LazyFlowBox::getPlace(size_t index) {
    if (this->width <= 0 || index >= this->items.size()) {
        return std::nullopt;
    }
    updateSizes();
    updateLayout(this->width);

    const int below = gtk_widget_get_margin_top(this->widget.get()) + gtk_widget_get_margin_bottom(this->widget.get());
    if (const double end = this->layout.getHeight() + below; end > gtk_adjustment_get_upper(this->vadjustment.get())) {
        gtk_adjustment_set_upper(this->vadjustment.get(), end);
    }
    return placeOf(index);
}

std::vector<GdkRectangle> LazyFlowBox::getPlaces() {
    std::vector<GdkRectangle> places;
    if (this->width > 0) {
        updateSizes();
        updateLayout(this->width);
        places.reserve(this->items.size());
        for (size_t i = 0; i < this->items.size(); ++i) {
            places.push_back(placeOf(i));
        }
    }
    return places;
}

// The keyboard

std::optional<size_t> LazyFlowBox::getFocusedItem() const {
    GtkWidget* item = gtk_widget_get_focus_child(this->widget.get());
    return item ? indexOf(item) : std::nullopt;
}

bool LazyFlowBox::focusItem(size_t index, GtkDirectionType direction) {
    if (!getPlace(index)) {
        return false;
    }
    GtkWidget* item = ensureItem(index);
    if (!gtk_widget_child_focus(item, direction)) {
        gtk_widget_grab_focus(item);
    }
    return true;
}

bool LazyFlowBox::focus(GtkDirectionType direction) {
    const bool forward = direction == GTK_DIR_TAB_FORWARD || direction == GTK_DIR_RIGHT || direction == GTK_DIR_DOWN;
    const bool vertical = direction == GTK_DIR_UP || direction == GTK_DIR_DOWN;
    if (this->items.empty()) {
        return false;
    }
    const auto focused = getFocusedItem();
    if (!focused) {
        const bool fromBehind = direction == GTK_DIR_UP || direction == GTK_DIR_TAB_BACKWARD;
        return focusItem(this->client.getItemToEnter().value_or(fromBehind ? this->items.size() - 1 : 0), direction);
    }
    if (gtk_widget_child_focus(this->items[*focused], direction)) {
        return true;
    }
    const size_t step = vertical ? std::max<size_t>(1, this->layout.getColumns()) : 1;
    if (forward ? *focused + step < this->items.size() : *focused >= step) {
        return focusItem(forward ? *focused + step : *focused - step, direction);
    }
    const bool isTab = direction == GTK_DIR_TAB_FORWARD || direction == GTK_DIR_TAB_BACKWARD;
    return !isTab && gtk_widget_keynav_failed(this->widget.get(), direction);
}

bool LazyFlowBox::moveFocus(GtkMovementStep step, int count) {
    const auto focused = getFocusedItem();
    if (!focused) {
        return false;
    }
    const size_t columns = std::max<size_t>(1, this->layout.getColumns());
    const size_t last = this->items.size() - 1;
    size_t target = *focused;
    if (step == GTK_MOVEMENT_BUFFER_ENDS) {
        target = count < 0 ? 0 : last;
    } else if (step == GTK_MOVEMENT_PAGES) {
        const auto place = getPlace(*focused);
        if (!place) {
            return false;
        }
        const double page = gtk_adjustment_get_page_size(this->vadjustment.get());
        const auto [first, end] = count < 0 ? this->layout.getItemsBetween(place->y - page, place->y + 1) :
                                              this->layout.getItemsBetween(place->y, place->y + page);
        // The furthest row which is wholly in sight together with this one, but at least the next
        const size_t rows = std::max<size_t>(3, (end - first + columns - 1) / columns) - 2;
        target = count < 0 ? target - std::min(rows, target / columns) * columns :
                             target + std::min(rows, (last - target) / columns) * columns;
    } else {
        if (step == GTK_MOVEMENT_VISUAL_POSITIONS && gtk_widget_get_direction(this->widget.get()) == GTK_TEXT_DIR_RTL) {
            count = -count;
        }
        const size_t distance = step == GTK_MOVEMENT_DISPLAY_LINES ? columns : 1;
        if (count > 0 && target + distance <= last) {
            target += distance;
        } else if (count < 0 && target >= distance) {
            target -= distance;
        }
    }
    if (target == *focused) {
        return gtk_widget_keynav_failed(this->widget.get(), count < 0 ? GTK_DIR_UP : GTK_DIR_DOWN);
    }
    return focusItem(target, count < 0 ? GTK_DIR_TAB_BACKWARD : GTK_DIR_TAB_FORWARD);
}
