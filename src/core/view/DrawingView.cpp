#include "DrawingView.h"

#include <numbers>
#include <string>

#include <cairo.h>
#include <glib.h>
#include <pango/pangocairo.h>

#include "model/Drawing.h"
#include "util/Color.h"  // for cairo_set_source_rgbi

namespace {

void setColour(cairo_t* cr, Color colour) { Util::cairo_set_source_rgbi(cr, colour, colour.alpha / 255.0); }

void appendPath(cairo_t* cr, const std::vector<PathStep>& path) {
    for (const auto& step: path) {
        switch (step.type) {
            case PathStep::Type::Move:
                cairo_move_to(cr, step.to.x, step.to.y);
                break;
            case PathStep::Type::Line:
                cairo_line_to(cr, step.to.x, step.to.y);
                break;
            case PathStep::Type::Curve:
                cairo_curve_to(cr, step.c1.x, step.c1.y, step.c2.x, step.c2.y, step.to.x, step.to.y);
                break;
            case PathStep::Type::Close:
                cairo_close_path(cr);
                break;
        }
    }
}

/// Fill, then stroke, of the current path of `cr`
void paintPath(cairo_t* cr, const DrawingItem& item) {
    if (item.fill) {
        setColour(cr, *item.fill);
        cairo_fill_preserve(cr);
    }
    if (item.stroke) {
        setColour(cr, *item.stroke);
        cairo_set_line_width(cr, item.width);
        cairo_stroke(cr);
    }
    cairo_new_path(cr);
}

/**
 * A surface of its own on the shared pixels: Cairo notes on a source surface how it was used, which two threads must
 * not do to one. A PDF surface may hold on to it, so it keeps the pixels alive.
 */
xoj::util::CairoSurfaceSPtr viewOfPixels(cairo_surface_t* image, uint64_t imageId) {
    xoj::util::CairoSurfaceSPtr surface(cairo_image_surface_create_for_data(cairo_image_surface_get_data(image),
                                                                            cairo_image_surface_get_format(image),
                                                                            cairo_image_surface_get_width(image),
                                                                            cairo_image_surface_get_height(image),
                                                                            cairo_image_surface_get_stride(image)),
                                        xoj::util::adopt);
    static const cairo_user_data_key_t PIXELS{};
    cairo_surface_set_user_data(surface.get(), &PIXELS, cairo_surface_reference(image),
                                [](void* held) { cairo_surface_destroy(static_cast<cairo_surface_t*>(held)); });
    // So that a PDF holds the picture once, however often it is painted
    auto* id = g_strdup_printf("xoj-drawing-%" G_GUINT64_FORMAT, static_cast<guint64>(imageId));
    cairo_surface_set_mime_data(surface.get(), CAIRO_MIME_TYPE_UNIQUE_ID, reinterpret_cast<const unsigned char*>(id),
                                std::char_traits<char>::length(id), g_free, id);
    return surface;
}

void paintImage(cairo_t* cr, const DrawingItem& item, cairo_surface_t* image, uint64_t imageId) {
    xoj::util::CairoSaveGuard guard(cr);
    const int width = cairo_image_surface_get_width(image);
    const int height = cairo_image_surface_get_height(image);
    cairo_translate(cr, item.box.x, item.box.y);
    cairo_scale(cr, item.box.width / width, item.box.height / height);
    cairo_rectangle(cr, 0, 0, width, height);
    cairo_clip(cr);
    const auto pixels = viewOfPixels(image, imageId);
    cairo_set_source_surface(cr, pixels.get(), 0, 0);
    // The edge pixels reach to the edge of the box, not half a source pixel short of it
    cairo_pattern_set_extend(cairo_get_source(cr), CAIRO_EXTEND_PAD);
    cairo_paint(cr);
}

/// A box without (noteworthy) size has no ellipse or picture, and would break the matrix of `cr`
bool hasSize(const xoj::util::Rectangle<double>& box) { return box.width > 1e-6 && box.height > 1e-6; }

}  // namespace

void xoj::view::drawDrawing(const Drawing& drawing, const Context& ctx) {
    cairo_t* cr = ctx.cr;
    xoj::util::CairoSaveGuard guard(cr);
    // Like every element, a drawing without audio is faded while elements with audio are highlighted
    if (ctx.fadeOutNonAudio) {
        cairo_push_group(cr);
    }
    cairo_set_operator(cr, CAIRO_OPERATOR_OVER);
    cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
    cairo_set_line_join(cr, CAIRO_LINE_JOIN_ROUND);
    cairo_set_fill_rule(cr, CAIRO_FILL_RULE_WINDING);
    cairo_set_dash(cr, nullptr, 0, 0);
    cairo_new_path(cr);

    const auto& items = drawing.items();
    for (size_t i = 0; i < items.size(); ++i) {
        const DrawingItem& item = items[i];
        switch (item.type) {
            case DrawingItem::Type::Path:
                if (item.fill || item.stroke) {
                    appendPath(cr, item.path);
                    paintPath(cr, item);
                }
                break;
            case DrawingItem::Type::Ellipse:
                if (hasSize(item.box) && (item.fill || item.stroke)) {
                    {
                        xoj::util::CairoSaveGuard scaled(cr);
                        cairo_translate(cr, item.box.x + item.box.width / 2, item.box.y + item.box.height / 2);
                        cairo_scale(cr, item.box.width / 2, item.box.height / 2);
                        cairo_arc(cr, 0, 0, 1, 0, 2 * std::numbers::pi);
                        cairo_close_path(cr);
                    }  // the path stays; the line width is not scaled
                    paintPath(cr, item);
                }
                break;
            case DrawingItem::Type::Text: {
                xoj::util::CairoSaveGuard moved(cr);
                const auto layout = drawing.layoutOf(i);
                setColour(cr, *item.fill);
                cairo_translate(cr, item.box.x, item.box.y);
                cairo_move_to(cr, 0, 0);
                pango_cairo_show_layout(cr, layout.get());
                cairo_new_path(cr);
                break;
            }
            case DrawingItem::Type::Image:
                if (hasSize(item.box)) {
                    paintImage(cr, item, drawing.imageOf(i), drawing.imageIdOf(i));
                }
                break;
        }
    }

    if (ctx.fadeOutNonAudio) {
        cairo_pop_group_to_source(cr);
        cairo_paint_with_alpha(cr, OPACITY_NO_AUDIO);
    }
}
