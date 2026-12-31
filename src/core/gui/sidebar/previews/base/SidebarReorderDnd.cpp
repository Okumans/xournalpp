#include "SidebarReorderDnd.h"

#include <algorithm>  // for clamp, max
#include <cmath>      // for abs, ceil, floor, M_PI

namespace {
constexpr double AUTOSCROLL_HOT_ZONE = 40.0;
constexpr double AUTOSCROLL_MIN_SPEED = 4.0;  ///< in pixels per frame
constexpr double AUTOSCROLL_MAX_SPEED = 18.0;
constexpr double EDGE_GAP = 3.0;  ///< from an item to a drop line with no other item behind it
constexpr int DRAG_ICON_HOTSPOT = 12;
constexpr double LINE_END_RADIUS = 2.5;
}  // namespace

SidebarReorderDnd::SidebarReorderDnd(GtkScrolledWindow* scroller, GtkWidget* list, GType payloadType, Client& client):
        scroller(GTK_WIDGET(scroller)),
        list(list),
        overlay(gtk_overlay_new()),
        canvas(gtk_drawing_area_new()),
        dragSource(gtk_drag_source_new()),
        dropTarget(gtk_drop_target_new(payloadType, GDK_ACTION_MOVE)),
        client(client) {
    gtk_widget_add_css_class(this->overlay, "sidebar-dnd-overlay");
    gtk_overlay_set_child(GTK_OVERLAY(this->overlay), list);

    gtk_widget_add_css_class(this->canvas, "dnd-overlay-canvas");
    gtk_widget_set_can_target(this->canvas, FALSE);
    gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(this->canvas), SidebarReorderDnd::draw, this, nullptr);
    gtk_widget_set_visible(this->canvas, FALSE);
    g_signal_connect(this->overlay, "get-child-position",
                     G_CALLBACK((+[](GtkOverlay*, GtkWidget*, GdkRectangle* place, gpointer d) -> gboolean {
                         auto* self = static_cast<SidebarReorderDnd*>(d);
                         *place = self->getLineArea();
                         return TRUE;
                     })),
                     this);
    gtk_overlay_add_overlay(GTK_OVERLAY(this->overlay), this->canvas);

    gtk_scrolled_window_set_child(scroller, this->overlay);

    gtk_drag_source_set_actions(this->dragSource, GDK_ACTION_MOVE);
    g_signal_connect(this->dragSource, "prepare",
                     G_CALLBACK((+[](GtkDragSource*, double x, double y, gpointer d) -> GdkContentProvider* {
                         auto* self = static_cast<SidebarReorderDnd*>(d);
                         self->pressedItem = self->findItem(x, y);
                         return self->pressedItem ? self->client.prepareDrag(self->pressedItem) : nullptr;
                     })),
                     this);
    g_signal_connect(this->dragSource, "drag-begin", G_CALLBACK(+[](GtkDragSource*, GdkDrag* drag, gpointer d) {
                         auto* self = static_cast<SidebarReorderDnd*>(d);
                         if (!self->pressedItem) {
                             return;
                         }
                         self->client.dragStarted(self->pressedItem);
                         self->dragValid = true;
                         if (drag) {
                             GtkWidget* icon = self->client.createDragIcon(self->pressedItem);
                             gtk_widget_add_css_class(icon, "sidebar-drag-icon");
                             gtk_drag_icon_set_child(GTK_DRAG_ICON(gtk_drag_icon_get_for_drag(drag)), icon);
                             gdk_drag_set_hotspot(drag, DRAG_ICON_HOTSPOT, DRAG_ICON_HOTSPOT);
                         }
                         self->pressedItem = nullptr;
                     }),
                     this);
    g_signal_connect(this->dragSource, "drag-end", G_CALLBACK(+[](GtkDragSource*, GdkDrag*, gboolean, gpointer d) {
                         auto* self = static_cast<SidebarReorderDnd*>(d);
                         self->cancelDrag();
                         self->stopAutoScroll();
                         self->client.dragEnded();
                     }),
                     this);
    g_object_ref(this->dragSource);
    gtk_widget_add_controller(list, GTK_EVENT_CONTROLLER(this->dragSource));

    g_signal_connect(this->dropTarget, "motion",
                     G_CALLBACK((+[](GtkDropTarget*, double x, double y, gpointer d) -> GdkDragAction {
                         auto* self = static_cast<SidebarReorderDnd*>(d);
                         self->updateLine(x, y);
                         self->updateAutoScroll(x, y);
                         return self->line ? GDK_ACTION_MOVE : GdkDragAction(0);
                     })),
                     this);
    g_signal_connect(this->dropTarget, "leave", G_CALLBACK(+[](GtkDropTarget*, gpointer d) {
                         auto* self = static_cast<SidebarReorderDnd*>(d);
                         self->setLine(std::nullopt);
                         self->stopAutoScroll();
                     }),
                     this);
    g_signal_connect(this->dropTarget, "drop",
                     G_CALLBACK(+[](GtkDropTarget*, const GValue* value, double x, double y, gpointer d) -> gboolean {
                         auto* self = static_cast<SidebarReorderDnd*>(d);
                         self->setLine(std::nullopt);
                         self->stopAutoScroll();
                         return self->dragValid && self->client.drop(value, x, y);
                     }),
                     this);
    g_object_ref(this->dropTarget);
    gtk_widget_add_controller(this->overlay, GTK_EVENT_CONTROLLER(this->dropTarget));
}

SidebarReorderDnd::~SidebarReorderDnd() {
    stopAutoScroll();
    // A drag or drop that is under way keeps its controller alive
    g_signal_handlers_disconnect_by_data(this->dragSource, this);
    g_signal_handlers_disconnect_by_data(this->dropTarget, this);
    g_signal_handlers_disconnect_by_data(this->overlay, this);
    g_object_unref(this->dragSource);
    g_object_unref(this->dropTarget);
    gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(this->canvas), nullptr, nullptr, nullptr);
}

void SidebarReorderDnd::cancelDrag() {
    this->dragValid = false;
    setLine(std::nullopt);
}

std::optional<graphene_rect_t> SidebarReorderDnd::getBounds(GtkWidget* item) const {
    graphene_rect_t bounds;
    if (!gtk_widget_compute_bounds(item, this->overlay, &bounds)) {
        return std::nullopt;
    }
    return bounds;
}

double SidebarReorderDnd::getWidth() const { return gtk_widget_get_width(this->overlay); }

auto SidebarReorderDnd::findGridPosition(const std::vector<graphene_rect_t>& rects, double x, double y)
        -> std::pair<size_t, Line> {
    const size_t count = rects.size();
    if (count == 0) {
        return {0, {}};
    }
    auto left = [&](size_t i) -> double { return rects[i].origin.x; };
    auto top = [&](size_t i) -> double { return rects[i].origin.y; };
    auto right = [&](size_t i) -> double { return left(i) + rects[i].size.width; };
    auto below = [&](size_t i) -> double { return top(i) + rects[i].size.height; };
    auto sameRow = [&](size_t a, size_t b) { return std::abs(top(a) - top(b)) < 8.0; };
    auto outside = [](double v, double from, double to) { return std::max({from - v, v - to, 0.0}); };

    // The row first: next to a card that is alone in its row, the cards above may be closer
    size_t best = 0;
    auto distance = [&](size_t i) { return std::pair(outside(y, top(i), below(i)), outside(x, left(i), right(i))); };
    bool columns = false;
    bool pastEnd = true;
    for (size_t i = 0; i < count; ++i) {
        if (distance(i) < distance(best)) {
            best = i;
        }
        columns = columns || (i > 0 && sameRow(i - 1, i));
        pastEnd = pastEnd && y > below(i);
    }
    if (pastEnd) {
        best = count - 1;
    }

    const bool after =
            pastEnd || (columns ? x >= (left(best) + right(best)) * 0.5 : y >= (top(best) + below(best)) * 0.5);
    const size_t insertBefore = after ? best + 1 : best;
    // The item on the other side of the gap, if it is next to this one
    const bool hasNeighbour = after ? best + 1 < count : best > 0;
    const size_t neighbour = !hasNeighbour ? best : after ? best + 1 : best - 1;

    if (columns) {
        const double edge = after ? right(best) : left(best);
        const double lineX = hasNeighbour && sameRow(best, neighbour) ?
                                     (edge + (after ? left(neighbour) : right(neighbour))) * 0.5 :
                                     edge + (after ? EDGE_GAP : -EDGE_GAP);
        return {insertBefore, Line{lineX, top(best), lineX, below(best)}};
    }
    const double edge = after ? below(best) : top(best);
    const double lineY = hasNeighbour ? (edge + (after ? top(neighbour) : below(neighbour))) * 0.5 :
                                        edge + (after ? EDGE_GAP : -EDGE_GAP);
    return {insertBefore, Line{left(best), lineY, right(best), lineY}};
}

GtkWidget* SidebarReorderDnd::findItem(double x, double y) const {
    GtkWidget* widget = gtk_widget_pick(this->list, x, y, GTK_PICK_DEFAULT);
    while (widget && widget != this->list && gtk_widget_get_parent(widget) != this->list) {
        widget = gtk_widget_get_parent(widget);
    }
    return widget == this->list ? nullptr : widget;
}

void SidebarReorderDnd::setLine(std::optional<Line> newLine) {
    this->line = newLine;
    gtk_widget_set_visible(this->canvas, newLine.has_value());
    if (newLine) {
        gtk_widget_queue_allocate(this->overlay);
        gtk_widget_queue_draw(this->canvas);
    }
}

GdkRectangle SidebarReorderDnd::getLineArea() const {
    if (!this->line) {
        return {};
    }
    const auto [x1, y1, x2, y2] = *this->line;
    const double margin = std::ceil(LINE_END_RADIUS) + 1;
    const auto left = static_cast<int>(std::floor(std::min(x1, x2) - margin));
    const auto top = static_cast<int>(std::floor(std::min(y1, y2) - margin));
    return {left, top, static_cast<int>(std::ceil(std::max(x1, x2) + margin)) - left,
            static_cast<int>(std::ceil(std::max(y1, y2) + margin)) - top};
}

void SidebarReorderDnd::updateLine(double x, double y) {
    this->pointerX = x;
    this->pointerY = y;
    setLine(this->dragValid ? this->client.getDropLine(gtk_drop_target_get_value(this->dropTarget), x, y) :
                              std::nullopt);
}

void SidebarReorderDnd::draw(GtkDrawingArea* area, cairo_t* cr, int, int, gpointer d) {
    auto* self = static_cast<SidebarReorderDnd*>(d);
    if (!self->line) {
        return;
    }
    const auto [x1, y1, x2, y2] = *self->line;
    const GdkRectangle place = self->getLineArea();
    cairo_translate(cr, -place.x, -place.y);

    GdkRGBA color{};
    gtk_widget_get_color(GTK_WIDGET(area), &color);
    cairo_set_source_rgba(cr, color.red, color.green, color.blue, color.alpha);
    cairo_set_line_width(cr, 2.0);
    cairo_move_to(cr, x1, y1);
    cairo_line_to(cr, x2, y2);
    cairo_stroke(cr);
    cairo_arc(cr, x1, y1, LINE_END_RADIUS, 0, 2.0 * M_PI);
    cairo_fill(cr);
    cairo_arc(cr, x2, y2, LINE_END_RADIUS, 0, 2.0 * M_PI);
    cairo_fill(cr);
}

void SidebarReorderDnd::updateAutoScroll(double x, double y) {
    graphene_point_t point{static_cast<float>(x), static_cast<float>(y)};
    graphene_point_t inScroller{};
    if (!gtk_widget_compute_point(this->overlay, this->scroller, &point, &inScroller)) {
        return;
    }
    const double height = gtk_widget_get_height(this->scroller);
    auto speedAt = [](double depth) {
        const double factor = std::clamp(depth / AUTOSCROLL_HOT_ZONE, 0.0, 1.0);
        return AUTOSCROLL_MIN_SPEED + (AUTOSCROLL_MAX_SPEED - AUTOSCROLL_MIN_SPEED) * factor;
    };
    if (inScroller.y < AUTOSCROLL_HOT_ZONE) {
        this->autoScrollSpeed = -speedAt(AUTOSCROLL_HOT_ZONE - inScroller.y);
    } else if (inScroller.y > height - AUTOSCROLL_HOT_ZONE) {
        this->autoScrollSpeed = speedAt(inScroller.y - (height - AUTOSCROLL_HOT_ZONE));
    } else {
        stopAutoScroll();
        return;
    }

    if (this->autoScrollTickId == 0) {
        this->autoScrollTickId = gtk_widget_add_tick_callback(
                this->scroller,
                +[](GtkWidget* scroller, GdkFrameClock*, gpointer d) -> gboolean {
                    auto* self = static_cast<SidebarReorderDnd*>(d);
                    GtkAdjustment* vadj = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(scroller));
                    const double lower = gtk_adjustment_get_lower(vadj);
                    const double upper =
                            std::max(lower, gtk_adjustment_get_upper(vadj) - gtk_adjustment_get_page_size(vadj));
                    const double before = gtk_adjustment_get_value(vadj);
                    gtk_adjustment_set_value(vadj, std::clamp(before + self->autoScrollSpeed, lower, upper));
                    if (const double moved = gtk_adjustment_get_value(vadj) - before; moved != 0) {
                        self->updateLine(self->pointerX, self->pointerY + moved);
                    }
                    return G_SOURCE_CONTINUE;
                },
                this, nullptr);
    }
}

void SidebarReorderDnd::stopAutoScroll() {
    this->autoScrollSpeed = 0.0;
    if (this->autoScrollTickId != 0) {
        gtk_widget_remove_tick_callback(this->scroller, this->autoScrollTickId);
        this->autoScrollTickId = 0;
    }
}
