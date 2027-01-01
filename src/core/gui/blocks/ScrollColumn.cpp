/*
 * Xournal++
 *
 * A column of many rows which scrolls
 *
 * @license GNU GPLv2 or later
 */

#include "ScrollColumn.h"

#include <algorithm>      // for clamp, max
#include <unordered_map>  // for unordered_map
#include <utility>        // for move

#include "Layout.h"  // for endRoomOf

namespace xoj::blocks {
namespace {

/// Of one step of the arrow keys
constexpr int KEY_STEP = 48;
/// The padding of the scrolled window, in which the focus ring lies: see ui/xournalpp.css
constexpr int FOCUS_ROOM = 4;

struct Item {
    GtkWidget* widget = nullptr;
    int gap = 0;
    int height = -1;  ///< -1: never measured
    int width = -1;   ///< At which the height was measured
};

struct Column {
    GtkWidget* self = nullptr;
    std::vector<Item> items;
    GtkAdjustment* h = nullptr;
    GtkAdjustment* v = nullptr;
    bool atEnd = true;
    /// The row which is first in sight, and how far the value is below its top
    GtkWidget* anchor = nullptr;
    int anchorOffset = 0;
    bool configuring = false;
    int width = 0;   ///< Of the rows
    guint font = 0;  ///< Of the text: the serial of its context, which changes with the font and its size
    std::function<void()> stale;

    int gapOf(size_t i) const { return i == 0 ? 0 : items[i].gap; }
    /// The top of the row; rows without a height count as none
    int topOf(size_t index) const {
        int y = 0;
        for (size_t i = 0; i < index; ++i) {
            y += gapOf(i) + std::max(0, items[i].height);
        }
        return y + gapOf(index);
    }
    int total() const { return items.empty() ? 0 : topOf(items.size() - 1) + std::max(0, items.back().height); }
    size_t indexOf(GtkWidget* widget) const {
        for (size_t i = 0; i < items.size(); ++i) {
            if (items[i].widget == widget) {
                return i;
            }
        }
        return items.size();
    }

    /// @return whether the height has changed
    bool measure(Item& item) const {
        int natural = 0;
        gtk_widget_measure(item.widget, GTK_ORIENTATION_HORIZONTAL, -1, nullptr, nullptr, nullptr, nullptr);
        gtk_widget_measure(item.widget, GTK_ORIENTATION_VERTICAL, width, nullptr, &natural, nullptr, nullptr);
        const bool changed = natural != item.height;
        item.height = natural;
        item.width = width;
        return changed;
    }

    /// The user (or the scrolled window for them) has moved
    void noteScrolled() {
        const double value = gtk_adjustment_get_value(v);
        atEnd = value >= gtk_adjustment_get_upper(v) - gtk_adjustment_get_page_size(v) - 1;
        noteAnchor(value);
        gtk_widget_queue_allocate(self);
    }

    void noteAnchor(double value) {
        int y = 0;
        for (size_t i = 0; i < items.size(); ++i) {
            y += gapOf(i);
            const int height = std::max(0, items[i].height);
            if (y + height > value || i + 1 == items.size()) {
                anchor = items[i].widget;
                anchorOffset = static_cast<int>(value) - y;
                return;
            }
            y += height;
        }
        anchor = nullptr;
    }

    /// Measures the rows from `from` on which lie in `room` pixels, downwards or upwards
    void measureRange(size_t from, int step, int room) {
        for (size_t i = from; i < items.size() && room > 0; i += static_cast<size_t>(step)) {
            measure(items[i]);
            room -= items[i].height + items[i].gap;
        }
    }

    void allocate(int width_, int height) {
        const int newWidth = std::max(0, width_ - std::max(0, endRoomOf(gtk_widget_get_parent(self)) - FOCUS_ROOM));
        const guint newFont = pango_context_get_serial(gtk_widget_get_pango_context(self));
        if (newFont != font) {
            // The heights which are known may be wrong
            for (Item& item: items) {
                item.width = -1;
            }
        }
        if ((newWidth != width || newFont != font) && stale) {
            stale();
        }
        width = newWidth;
        font = newFont;
        const int page = height;
        // Those which will be in sight are measured first, so that they are right in this frame
        size_t at = anchor ? indexOf(anchor) : items.size();
        if (atEnd || at == items.size()) {
            if (!items.empty()) {
                measureRange(items.size() - 1, -1, 2 * page);
            }
        } else {
            measureRange(at, 1, 2 * page);
            if (at > 0) {
                measureRange(at - 1, -1, page);
            }
        }
        for (Item& item: items) {
            if (item.height < 0) {
                measure(item);
            }
        }
        const int all = total();
        double value = atEnd || at == items.size() ? (atEnd ? all - page : gtk_adjustment_get_value(v)) :
                                                     topOf(at) + anchorOffset;
        value = std::clamp(value, 0.0, static_cast<double>(std::max(0, all - page)));
        configuring = true;
        gtk_adjustment_configure(v, value, 0, std::max(all, page), KEY_STEP, page * 0.9, page);
        gtk_adjustment_configure(h, 0, 0, width_, 0, 0, width_);
        configuring = false;
        // Who sees all is at the end
        atEnd = atEnd || all <= page;
        noteAnchor(value);

        const bool rtl = gtk_widget_get_direction(self) == GTK_TEXT_DIR_RTL;
        const int top = static_cast<int>(value);
        int y = -top;
        for (size_t i = 0; i < items.size(); ++i) {
            Item& item = items[i];
            y += gapOf(i);
            // The last one has a place always: a spinner in it does not start while it is hidden
            const bool near = (y + item.height >= -page && y <= 2 * page) || i + 1 == items.size();
            gtk_widget_set_child_visible(item.widget, near);
            if (near) {
                measure(item);  // What GTK has asked already costs nothing
                const GtkAllocation place{rtl ? width_ - width : 0, y, width, item.height};
                gtk_widget_size_allocate(item.widget, &place, -1);
            }
            y += item.height;
        }
    }
};

}  // namespace
}  // namespace xoj::blocks

namespace {
struct XojScrollColumn {
    GtkWidget parent;
    xoj::blocks::Column* data;
};
struct XojScrollColumnClass {
    GtkWidgetClass parent;
};

enum { PROP_HADJUSTMENT = 1, PROP_VADJUSTMENT, PROP_HSCROLL_POLICY, PROP_VSCROLL_POLICY };

G_DEFINE_TYPE_WITH_CODE(XojScrollColumn, xoj_scroll_column, GTK_TYPE_WIDGET,
                        G_IMPLEMENT_INTERFACE(GTK_TYPE_SCROLLABLE, nullptr))

xoj::blocks::Column& dataOf(GtkWidget* widget) { return *reinterpret_cast<XojScrollColumn*>(widget)->data; }

void setAdjustment(xoj::blocks::Column& column, GtkAdjustment*& slot, GtkAdjustment* given) {
    if (slot) {
        g_signal_handlers_disconnect_by_data(slot, &column);
        g_object_unref(slot);
    }
    slot = given ? given : gtk_adjustment_new(0, 0, 0, 0, 0, 0);
    g_object_ref_sink(slot);
    if (&slot == &column.v) {
        g_signal_connect(slot, "value-changed", G_CALLBACK(+[](GtkAdjustment*, gpointer data) {
                             auto* c = static_cast<xoj::blocks::Column*>(data);
                             if (!c->configuring) {
                                 c->noteScrolled();
                             }
                         }),
                         &column);
    }
    gtk_widget_queue_allocate(column.self);
}

void setProperty(GObject* object, guint property, const GValue* value, GParamSpec* spec) {
    auto& column = dataOf(GTK_WIDGET(object));
    switch (property) {
        case PROP_HADJUSTMENT:
            setAdjustment(column, column.h, static_cast<GtkAdjustment*>(g_value_get_object(value)));
            break;
        case PROP_VADJUSTMENT:
            setAdjustment(column, column.v, static_cast<GtkAdjustment*>(g_value_get_object(value)));
            break;
        case PROP_HSCROLL_POLICY:
        case PROP_VSCROLL_POLICY:
            break;
        default:
            G_OBJECT_WARN_INVALID_PROPERTY_ID(object, property, spec);
    }
}

void getProperty(GObject* object, guint property, GValue* value, GParamSpec* spec) {
    auto& column = dataOf(GTK_WIDGET(object));
    switch (property) {
        case PROP_HADJUSTMENT:
            g_value_set_object(value, column.h);
            break;
        case PROP_VADJUSTMENT:
            g_value_set_object(value, column.v);
            break;
        case PROP_HSCROLL_POLICY:
        case PROP_VSCROLL_POLICY:
            g_value_set_enum(value, GTK_SCROLL_MINIMUM);
            break;
        default:
            G_OBJECT_WARN_INVALID_PROPERTY_ID(object, property, spec);
    }
}

/// The height does not depend on the rows: the column takes the room it is given
void measure(GtkWidget*, GtkOrientation, int, int* least, int* natural, int* leastBaseline, int* naturalBaseline) {
    *least = *natural = 0;
    *leastBaseline = *naturalBaseline = -1;
}

void sizeAllocate(GtkWidget* widget, int width, int height, int) {
    auto& column = dataOf(widget);
    if (column.v && column.h) {
        column.allocate(width, height);
    }
}

void dispose(GObject* object) {
    GtkWidget* widget = GTK_WIDGET(object);
    while (GtkWidget* child = gtk_widget_get_first_child(widget)) {
        gtk_widget_unparent(child);
    }
    if (auto* column = reinterpret_cast<XojScrollColumn*>(widget)->data) {
        column->items.clear();
    }
    G_OBJECT_CLASS(xoj_scroll_column_parent_class)->dispose(object);
}

void finalize(GObject* object) {
    auto*& column = reinterpret_cast<XojScrollColumn*>(object)->data;
    for (GtkAdjustment* a: {column->h, column->v}) {
        if (a) {
            g_signal_handlers_disconnect_by_data(a, column);
            g_object_unref(a);
        }
    }
    delete column;
    column = nullptr;
    G_OBJECT_CLASS(xoj_scroll_column_parent_class)->finalize(object);
}

gboolean keyPressed(GtkEventControllerKey*, guint key, guint, GdkModifierType state, gpointer widget) {
    if (state & (GDK_CONTROL_MASK | GDK_ALT_MASK)) {
        return false;
    }
    GtkAdjustment* v = dataOf(GTK_WIDGET(widget)).v;
    double step = 0;
    switch (key) {
        case GDK_KEY_Up:
            step = -xoj::blocks::KEY_STEP;
            break;
        case GDK_KEY_Down:
            step = xoj::blocks::KEY_STEP;
            break;
        case GDK_KEY_Page_Up:
            step = -gtk_adjustment_get_page_increment(v);
            break;
        case GDK_KEY_Page_Down:
            step = gtk_adjustment_get_page_increment(v);
            break;
        case GDK_KEY_Home:
            step = -gtk_adjustment_get_upper(v);
            break;
        case GDK_KEY_End:
            step = gtk_adjustment_get_upper(v);
            break;
        default:
            return false;
    }
    gtk_adjustment_set_value(v, gtk_adjustment_get_value(v) + step);
    return true;
}

void xoj_scroll_column_init(XojScrollColumn* self) {
    self->data = new xoj::blocks::Column();
    self->data->self = GTK_WIDGET(self);
    GtkWidget* widget = GTK_WIDGET(self);
    gtk_widget_set_overflow(widget, GTK_OVERFLOW_HIDDEN);
    gtk_widget_set_focusable(widget, true);
    GtkEventController* keys = gtk_event_controller_key_new();
    g_signal_connect(keys, "key-pressed", G_CALLBACK(keyPressed), widget);
    gtk_widget_add_controller(widget, keys);
}

void xoj_scroll_column_class_init(XojScrollColumnClass* klass) {
    auto* object = G_OBJECT_CLASS(klass);
    object->set_property = setProperty;
    object->get_property = getProperty;
    object->dispose = dispose;
    object->finalize = finalize;
    g_object_class_override_property(object, PROP_HADJUSTMENT, "hadjustment");
    g_object_class_override_property(object, PROP_VADJUSTMENT, "vadjustment");
    g_object_class_override_property(object, PROP_HSCROLL_POLICY, "hscroll-policy");
    g_object_class_override_property(object, PROP_VSCROLL_POLICY, "vscroll-policy");
    auto* widget = GTK_WIDGET_CLASS(klass);
    widget->measure = measure;
    widget->size_allocate = sizeAllocate;
    gtk_widget_class_set_css_name(widget, "messages");
}
}  // namespace

namespace xoj::blocks {

GtkWidget* newScrollColumn() {
    return GTK_WIDGET(g_object_new(xoj_scroll_column_get_type(), "accessible-role", GTK_ACCESSIBLE_ROLE_LOG, nullptr));
}

void setRows(GtkWidget* widget, const std::vector<Row>& rows) {
    Column& column = dataOf(widget);
    std::unordered_map<GtkWidget*, Item> before;
    before.reserve(column.items.size());
    for (const Item& item: column.items) {
        before.emplace(item.widget, item);
    }
    std::vector<Item> items;
    items.reserve(rows.size());
    GtkWidget* previous = nullptr;
    for (const Row& row: rows) {
        Item item{row.widget, row.gap, -1, -1};
        if (const auto old = before.find(row.widget); old != before.end()) {
            item.height = old->second.height;
            item.width = old->second.width;
            before.erase(old);
        }
        // The order of the widgets is that in which a screen reader reads them
        if (gtk_widget_get_parent(row.widget) != widget) {
            gtk_widget_insert_after(row.widget, widget, previous);
        } else if (gtk_widget_get_prev_sibling(row.widget) != previous) {
            gtk_widget_insert_after(row.widget, widget, previous);
        }
        previous = row.widget;
        items.push_back(item);
    }
    for (const auto& [gone, item]: before) {
        if (column.anchor == gone) {
            column.anchor = nullptr;
        }
        gtk_widget_unparent(gone);
    }
    column.items = std::move(items);
    gtk_widget_queue_allocate(widget);
}

void goToEnd(GtkWidget* widget) {
    dataOf(widget).atEnd = true;
    gtk_widget_queue_allocate(widget);
}

void setStaleCallback(GtkWidget* widget, std::function<void()> callback) { dataOf(widget).stale = std::move(callback); }

void rowChanged(GtkWidget* widget, GtkWidget* row) {
    Column& column = dataOf(widget);
    if (const size_t i = column.indexOf(row); i < column.items.size()) {
        column.items[i].width = -1;
        gtk_widget_queue_allocate(widget);
    }
}

bool measureStale(GtkWidget* widget, gint64 deadline) {
    Column& column = dataOf(widget);
    if (column.width <= 0) {
        return false;
    }
    bool changed = false, left = false;
    // The newest first: they are the nearest to who reads the end
    for (size_t i = column.items.size(); i-- > 0;) {
        Item& item = column.items[i];
        if (item.width != column.width) {
            if (g_get_monotonic_time() >= deadline) {
                left = true;
                break;
            }
            changed = column.measure(item) || changed;
        }
    }
    if (changed) {
        gtk_widget_queue_allocate(widget);
    }
    return left;
}

int rowWidth(GtkWidget* widget) { return dataOf(widget).width; }

void prepareRow(GtkWidget* widget, GtkWidget* row) {
    Column& column = dataOf(widget);
    if (const size_t i = column.indexOf(row); column.width > 0 && i < column.items.size()) {
        column.measure(column.items[i]);
    }
}

GtkWidget* lastRowInSight(GtkWidget* widget) {
    Column& column = dataOf(widget);
    const double end = gtk_adjustment_get_value(column.v) + gtk_adjustment_get_page_size(column.v);
    GtkWidget* found = nullptr;
    int y = 0;
    for (size_t i = 0; i < column.items.size(); ++i) {
        y += column.gapOf(i);
        if (y >= end) {
            break;
        }
        y += std::max(0, column.items[i].height);
        if (y <= end + 1 || !found) {
            found = column.items[i].widget;
        }
    }
    return found;
}

}  // namespace xoj::blocks
