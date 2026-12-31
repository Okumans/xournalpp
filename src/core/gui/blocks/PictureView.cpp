/*
 * Xournal++
 *
 * A widget which shows a picture
 *
 * @license GNU GPLv2 or later
 */

#include "PictureView.h"

#include <algorithm>  // for min
#include <memory>     // for unique_ptr

#include <cairo.h>

#include "util/raii/GObjectSPtr.h"  // for GObjectSPtr

#include "PictureScale.h"  // for shownSize, pixelsFor, scaledCopy

namespace xoj::blocks {
namespace {

/// A picture is not squeezed below this, if it is that large
constexpr int LEAST_WIDTH = 24;

struct State {
    Picture picture;
    xoj::util::GObjectSPtr<GdkTexture> texture;  ///< Of `picture`, or nullptr until it is made
    xoj::util::Size<int> pixels{};               ///< Of the texture
    bool busy = false;                           ///< A copy is being made
    Align align = Align::FILL;
};

struct XojPictureView {
    GtkWidget parent_instance;
    State* state;
};
struct XojPictureViewClass {
    GtkWidgetClass parent_class;
};

GType xoj_picture_view_get_type();
G_DEFINE_TYPE(XojPictureView, xoj_picture_view, GTK_TYPE_WIDGET)

State& stateOf(GtkWidget* widget) { return *reinterpret_cast<XojPictureView*>(widget)->state; }

/// Without a copy: the texture holds the surface
xoj::util::GObjectSPtr<GdkTexture> textureOf(cairo_surface_t* surface) {
    const int width = cairo_image_surface_get_width(surface);
    const int height = cairo_image_surface_get_height(surface);
    const auto stride = static_cast<gsize>(cairo_image_surface_get_stride(surface));
    GBytes* bytes = g_bytes_new_with_free_func(
            cairo_image_surface_get_data(surface), stride * static_cast<gsize>(height),
            +[](gpointer s) { cairo_surface_destroy(static_cast<cairo_surface_t*>(s)); },
            cairo_surface_reference(surface));
    // GDK_MEMORY_DEFAULT is the format of cairo
    xoj::util::GObjectSPtr<GdkTexture> texture(gdk_memory_texture_new(width, height, GDK_MEMORY_DEFAULT, bytes, stride),
                                               xoj::util::adopt);
    g_bytes_unref(bytes);
    return texture;
}

/// What the thread works on. `view` is of the thread alone: it looks into the pixels of `source`
struct Job {
    xoj::util::raii::CairoSurfaceSPtr source;
    xoj::util::raii::CairoSurfaceSPtr view;
    xoj::util::Size<int> pixels;
};

void makeCopy(GtkWidget* widget, xoj::util::Size<int> pixels) {
    State& state = stateOf(widget);
    cairo_surface_t* source = state.picture.pixels();
    if (pixels == xoj::util::Size<int>{state.picture.width(), state.picture.height()}) {
        state.texture = textureOf(source);
        state.pixels = pixels;
        return;
    }
    state.busy = true;
    auto* job = new Job{
            xoj::util::raii::CairoSurfaceSPtr(source, xoj::util::ref),
            xoj::util::raii::CairoSurfaceSPtr(
                    cairo_image_surface_create_for_data(cairo_image_surface_get_data(source),
                                                        cairo_image_surface_get_format(source), state.picture.width(),
                                                        state.picture.height(), cairo_image_surface_get_stride(source)),
                    xoj::util::adopt),
            pixels};
    // The task holds the widget until the copy has arrived
    GTask* task = g_task_new(
            widget, nullptr,
            +[](GObject* object, GAsyncResult* result, gpointer) {
                GtkWidget* view = GTK_WIDGET(object);
                State& now = stateOf(view);
                const Job* done = static_cast<const Job*>(g_task_get_task_data(G_TASK(result)));
                auto* copy = static_cast<cairo_surface_t*>(g_task_propagate_pointer(G_TASK(result), nullptr));
                now.busy = false;
                // Else there is another picture by now
                if (copy && done->source.get() == now.picture.pixels()) {
                    now.texture = textureOf(copy);
                    now.pixels = done->pixels;
                }
                if (copy) {
                    cairo_surface_destroy(copy);
                }
                gtk_widget_queue_draw(view);
            },
            nullptr);
    g_task_set_task_data(task, job, +[](gpointer d) { delete static_cast<Job*>(d); });
    g_task_run_in_thread(
            task, +[](GTask* task, gpointer, gpointer data, GCancellable*) {
                const auto* job = static_cast<const Job*>(data);
                cairo_surface_t* copy = scaledCopy(job->view.get(), job->pixels).release();
                g_task_return_pointer(
                        task, copy, +[](gpointer s) { cairo_surface_destroy(static_cast<cairo_surface_t*>(s)); });
            });
    g_object_unref(task);
}

void xoj_picture_view_measure(GtkWidget* widget, GtkOrientation orientation, int forSize, int* least, int* natural,
                              int* leastBaseline, int* naturalBaseline) {
    const State& state = stateOf(widget);
    const int width = state.picture.width();
    const int height = state.picture.height();
    if (orientation == GTK_ORIENTATION_HORIZONTAL) {
        *natural = shownSize(width, height, -1).width;
        *least = std::min(*natural, LEAST_WIDTH);
    } else {
        *least = *natural = shownSize(width, height, forSize).height;
    }
    *leastBaseline = *naturalBaseline = -1;
}

void xoj_picture_view_snapshot(GtkWidget* widget, GtkSnapshot* snapshot) {
    State& state = stateOf(widget);
    const xoj::util::Size<int> picture{state.picture.width(), state.picture.height()};
    const auto shown = shownSize(picture.width, picture.height, gtk_widget_get_width(widget));
    if (shown.width <= 0 || !state.picture.pixels()) {
        return;  // Its room is there already, so nothing moves when it comes
    }
    const auto wanted = pixelsFor(picture, shown, gtk_widget_get_scale_factor(widget));
    if (!state.busy && (!state.texture || !(state.pixels == wanted))) {
        makeCopy(widget, wanted);
    }
    if (!state.texture) {
        return;
    }
    const int free = gtk_widget_get_width(widget) - shown.width;
    const bool rightToLeft = gtk_widget_get_direction(widget) == GTK_TEXT_DIR_RTL;
    int x = state.align == Align::CENTER ? free / 2 : state.align == Align::END ? free : 0;
    x = rightToLeft ? free - x : x;
    const graphene_rect_t at = GRAPHENE_RECT_INIT(static_cast<float>(x), 0, static_cast<float>(shown.width),
                                                  static_cast<float>(shown.height));
    gtk_snapshot_append_scaled_texture(snapshot, state.texture.get(), GSK_SCALING_FILTER_TRILINEAR, &at);
}

void xoj_picture_view_finalize(GObject* object) {
    delete reinterpret_cast<XojPictureView*>(object)->state;
    G_OBJECT_CLASS(xoj_picture_view_parent_class)->finalize(object);
}

void xoj_picture_view_class_init(XojPictureViewClass* klass) {
    G_OBJECT_CLASS(klass)->finalize = xoj_picture_view_finalize;
    GtkWidgetClass* widget = GTK_WIDGET_CLASS(klass);
    widget->measure = xoj_picture_view_measure;
    widget->snapshot = xoj_picture_view_snapshot;
    widget->get_request_mode = +[](GtkWidget*) { return GTK_SIZE_REQUEST_HEIGHT_FOR_WIDTH; };
    gtk_widget_class_set_accessible_role(widget, GTK_ACCESSIBLE_ROLE_IMG);
}

void xoj_picture_view_init(XojPictureView* self) { self->state = new State(); }

}  // namespace

GtkWidget* newPictureView() { return GTK_WIDGET(g_object_new(xoj_picture_view_get_type(), nullptr)); }

void showPicture(GtkWidget* view, const Picture& picture, const std::string& label) {
    State& state = stateOf(view);
    gtk_accessible_update_property(GTK_ACCESSIBLE(view), GTK_ACCESSIBLE_PROPERTY_LABEL, label.c_str(), -1);
    if (state.picture.source == picture.source) {
        return;
    }
    state.picture = picture;
    state.texture.reset();
    gtk_widget_queue_resize(view);
    gtk_widget_queue_draw(view);
}

void setPictureAlign(GtkWidget* view, Align align) {
    stateOf(view).align = align;
    gtk_widget_queue_draw(view);
}

}  // namespace xoj::blocks
