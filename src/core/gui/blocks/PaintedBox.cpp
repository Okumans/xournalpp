/*
 * Xournal++
 *
 * A widget which draws a color of its own behind its children
 *
 * @license GNU GPLv2 or later
 */

#include "PaintedBox.h"

#include "Colors.h"  // for inkOn

// A color of one's own is drawn by the block: a style provider for each would stay for as long as the app runs
#pragma GCC poison gtk_css_provider_new gtk_style_context_add_provider gtk_style_context_add_provider_for_display

namespace {

constexpr float CORNER = 9;

struct XojPaintedBox {
    GtkWidget parent_instance;
    bool painted;
    GdkRGBA color;
};
struct XojPaintedBoxClass {
    GtkWidgetClass parent_class;
};

GType xoj_painted_box_get_type();
G_DEFINE_TYPE(XojPaintedBox, xoj_painted_box, GTK_TYPE_WIDGET)

void xoj_painted_box_snapshot(GtkWidget* widget, GtkSnapshot* snapshot) {
    const auto* self = reinterpret_cast<XojPaintedBox*>(widget);
    if (self->painted) {
        GskRoundedRect outline;
        const graphene_rect_t all = GRAPHENE_RECT_INIT(0, 0, static_cast<float>(gtk_widget_get_width(widget)),
                                                       static_cast<float>(gtk_widget_get_height(widget)));
        gsk_rounded_rect_init_from_rect(&outline, &all, CORNER);
        gtk_snapshot_push_rounded_clip(snapshot, &outline);
        gtk_snapshot_append_color(snapshot, &self->color, &all);
        gtk_snapshot_pop(snapshot);
        GdkRGBA line{};
        gdk_rgba_parse(&line, xoj::blocks::inkOn(self->color));
        line.alpha = 0.2F;
        const float widths[] = {1, 1, 1, 1};
        const GdkRGBA colors[] = {line, line, line, line};
        gtk_snapshot_append_border(snapshot, &outline, widths, colors);
    }
    for (GtkWidget* c = gtk_widget_get_first_child(widget); c; c = gtk_widget_get_next_sibling(c)) {
        gtk_widget_snapshot_child(widget, c, snapshot);
    }
}

void xoj_painted_box_dispose(GObject* object) {
    while (GtkWidget* c = gtk_widget_get_first_child(GTK_WIDGET(object))) {
        gtk_widget_unparent(c);
    }
    G_OBJECT_CLASS(xoj_painted_box_parent_class)->dispose(object);
}

void xoj_painted_box_class_init(XojPaintedBoxClass* klass) {
    G_OBJECT_CLASS(klass)->dispose = xoj_painted_box_dispose;
    GTK_WIDGET_CLASS(klass)->snapshot = xoj_painted_box_snapshot;
}

void xoj_painted_box_init(XojPaintedBox*) {}

}  // namespace

namespace xoj::blocks {

GtkWidget* newPaintedBox() { return GTK_WIDGET(g_object_new(xoj_painted_box_get_type(), nullptr)); }

void setPaint(GtkWidget* box, const std::optional<GdkRGBA>& color) {
    auto* self = reinterpret_cast<XojPaintedBox*>(box);
    self->painted = color.has_value();
    self->color = color.value_or(GdkRGBA{});
    gtk_widget_queue_draw(box);
}

}  // namespace xoj::blocks
