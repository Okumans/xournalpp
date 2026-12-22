#include "SizeDot.h"

#include <algorithm>  // for clamp, min
#include <array>      // for array

#include "util/GVariantTemplate.h"  // for getGVariantValue
#include "util/i18n.h"              // for _
#include "util/raii/GVariantSPtr.h"

namespace {
constexpr const char* SIZE_KEY = "xopp-size-dot";

/// The outer radius of each size dot on the 22 x 22 grid of the xopp-thickness-* icons (the circle radius plus half
/// of its stroke), so the painted dots match the icons the header used to show.
constexpr std::array<double, 5> RADII{2.4, 2.9, 4.25, 6.5, 10.0};
constexpr double GRID = 22.0;

ToolSize sizeOf(GtkWidget* dot) {
    // Stored as size + 1: a null pointer means "never set"
    const int v = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(dot), SIZE_KEY)) - 1;
    return static_cast<ToolSize>(
            std::clamp(v, static_cast<int>(TOOL_SIZE_VERY_FINE), static_cast<int>(TOOL_SIZE_NONE)));
}

void draw(GtkDrawingArea* area, cairo_t* cr, int width, int height, gpointer) {
    GtkWidget* w = GTK_WIDGET(area);
    const ToolSize size = sizeOf(w);
    if (size == TOOL_SIZE_NONE) {
        return;  // No size (a select tool with nothing sized selected): the button shows only its arrow
    }
    GdkRGBA fg{0, 0, 0, 1};
    gtk_widget_get_color(w, &fg);
    cairo_set_source_rgba(cr, fg.red, fg.green, fg.blue, fg.alpha);
    const double scale = std::min(width, height) / GRID;
    cairo_arc(cr, width / 2.0, height / 2.0, RADII[size] * scale, 0, 2 * G_PI);
    cairo_fill(cr);
}

void followState(GtkWidget* dot, GAction* action) {
    xoj::util::GVariantSPtr state(g_action_get_state(action), xoj::util::adopt);
    xoj::toolbar::setSizeDot(dot, state ? getGVariantValue<ToolSize>(state.get()) : TOOL_SIZE_NONE);
}
}  // namespace

namespace xoj::toolbar {

const char* toolSizeName(ToolSize size) {
    switch (size) {
        case TOOL_SIZE_VERY_FINE:
            return _("Very Fine");
        case TOOL_SIZE_FINE:
            return _("Fine");
        case TOOL_SIZE_MEDIUM:
            return _("Medium");
        case TOOL_SIZE_THICK:
            return _("Thick");
        case TOOL_SIZE_VERY_THICK:
            return _("Very Thick");
        default:
            return _("Stroke width");
    }
}

GtkWidget* newSizeDot(ToolSize size, int pixels) {
    GtkWidget* area = gtk_drawing_area_new();
    gtk_drawing_area_set_content_width(GTK_DRAWING_AREA(area), pixels);
    gtk_drawing_area_set_content_height(GTK_DRAWING_AREA(area), pixels);
    gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(area), draw, nullptr, nullptr);
    gtk_widget_set_halign(area, GTK_ALIGN_CENTER);
    gtk_widget_set_valign(area, GTK_ALIGN_CENTER);
    gtk_widget_set_can_target(area, false);
    setSizeDot(area, size);
    return area;
}

void setSizeDot(GtkWidget* dot, ToolSize size) {
    if (g_object_get_data(G_OBJECT(dot), SIZE_KEY) && sizeOf(dot) == size) {
        return;
    }
    g_object_set_data(G_OBJECT(dot), SIZE_KEY, GINT_TO_POINTER(static_cast<int>(size) + 1));
    gtk_widget_queue_draw(dot);
}

ToolSize getSizeDot(GtkWidget* dot) { return sizeOf(dot); }

GtkWidget* newSizeDotFollowing(GAction* sizeAction, int pixels) {
    GtkWidget* dot = newSizeDot(TOOL_SIZE_NONE, pixels);
    followState(dot, sizeAction);
    g_signal_connect_object(sizeAction, "notify::state", G_CALLBACK(+[](GObject* action, GParamSpec*, gpointer d) {
                                followState(GTK_WIDGET(d), G_ACTION(action));
                            }),
                            dot, GConnectFlags(0));
    return dot;
}

}  // namespace xoj::toolbar
