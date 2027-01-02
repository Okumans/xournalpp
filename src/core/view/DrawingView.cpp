#include "DrawingView.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <iterator>
#include <limits>
#include <numbers>
#include <string>
#include <vector>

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

/**
 * A path of more steps is thinned before it is painted, unless the target keeps lines as lines. Shorter ones are
 * painted as they are.
 */
constexpr size_t THIN_ABOVE = 2000;
/// Letters of more device pixels are tried on their own before they are painted
constexpr double LARGE_LETTERS = 1000;
/// The line of a path with more steps, filled or not, is stroked in pieces of so many
constexpr size_t PIECE = 100;

/**
 * Of each run of straight lines inside one column, half a device pixel wide, only the first, the last, the lowest and
 * the highest point: the picture is the same, up to the anti-aliasing. Whole pixels left gaps in a thin line of noise.
 * `scale`: columns for one unit of the device coordinates of `cr`
 */
std::vector<PathStep> thinned(cairo_t* cr, const std::vector<PathStep>& path, double scale) {
    std::vector<PathStep> result;
    result.reserve(path.size());
    const auto device = [&](const PathStep& step) {
        xoj::util::Point<double> p = step.to;
        cairo_user_to_device(cr, &p.x, &p.y);
        return p;
    };
    for (size_t i = 0; i < path.size();) {
        if (path[i].type != PathStep::Type::Line) {
            result.push_back(path[i++]);
            continue;
        }
        const auto first = device(path[i]);
        const double column = std::floor(first.x * scale);
        size_t low = i;
        size_t high = i;
        double lowest = first.y;
        double highest = first.y;
        size_t end = i + 1;
        for (; end < path.size() && path[end].type == PathStep::Type::Line; ++end) {
            const auto p = device(path[end]);
            if (std::floor(p.x * scale) != column) {
                break;
            }
            if (p.y < lowest) {
                lowest = p.y;
                low = end;
            }
            if (p.y > highest) {
                highest = p.y;
                high = end;
            }
        }
        const size_t kept[] = {i, std::min(low, high), std::max(low, high), end - 1};
        for (size_t k = 0; k < std::size(kept); ++k) {
            if (k == 0 || kept[k] != kept[k - 1]) {
                result.push_back(path[kept[k]]);
            }
        }
        i = end;
    }
    return result;
}

/**
 * Strokes the path in pieces which share a point, where the round caps make the joint. Cairo takes much longer than
 * the length for a line which crosses itself often. The pieces lie over each other: a line which is not opaque is
 * stroked opaque into a group.
 */
bool strokeInPieces(cairo_t* cr, const std::vector<PathStep>& path, const std::function<bool()>& goOn) {
    xoj::util::Point<double> start;
    xoj::util::Point<double> current;
    size_t inPiece = 0;
    bool split = false;  ///< since the start of this part of the path
    for (const auto& step: path) {
        if (inPiece >= PIECE && step.type != PathStep::Type::Move) {
            cairo_stroke(cr);
            if (goOn && !goOn()) {
                return false;
            }
            cairo_move_to(cr, current.x, current.y);
            inPiece = 0;
            split = true;
        }
        switch (step.type) {
            case PathStep::Type::Move:
                cairo_move_to(cr, step.to.x, step.to.y);
                start = current = step.to;
                split = false;
                break;
            case PathStep::Type::Line:
                cairo_line_to(cr, step.to.x, step.to.y);
                current = step.to;
                ++inPiece;
                break;
            case PathStep::Type::Curve:
                cairo_curve_to(cr, step.c1.x, step.c1.y, step.c2.x, step.c2.y, step.to.x, step.to.y);
                current = step.to;
                ++inPiece;
                break;
            case PathStep::Type::Close:
                if (split) {  // close_path would go back to the start of the piece
                    cairo_line_to(cr, start.x, start.y);
                } else {
                    cairo_close_path(cr);
                }
                current = start;
                break;
        }
    }
    cairo_stroke(cr);
    return true;
}

/// Sets the gradient as the source, in the coordinates of `cr` as they are now
void setGradient(cairo_t* cr, const DrawingGradient& g) {
    cairo_pattern_t* pattern =
            g.radial ? cairo_pattern_create_radial(g.from.x, g.from.y, 0, g.from.x, g.from.y, g.radius) :
                       cairo_pattern_create_linear(g.from.x, g.from.y, g.to.x, g.to.y);
    for (const auto& stop: g.stops) {
        const Color c = stop.color;
        cairo_pattern_add_color_stop_rgba(pattern, stop.at, c.red / 255.0, c.green / 255.0, c.blue / 255.0,
                                          c.alpha / 255.0);
    }
    cairo_set_source(cr, pattern);
    cairo_pattern_destroy(pattern);
}

/// Fills the current path of `cr`, if the item has a filling. The path stays
void fillPath(cairo_t* cr, const DrawingItem& item) {
    if (item.gradient) {
        setGradient(cr, *item.gradient);
        cairo_fill_preserve(cr);
    } else if (item.fill) {
        setColour(cr, *item.fill);
        cairo_fill_preserve(cr);
    }
}

/// Fill, then stroke, of the current path of `cr`
void paintPath(cairo_t* cr, const DrawingItem& item) {
    fillPath(cr, item);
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

/// The device pixels for one unit of the device coordinates, 0 if the target keeps lines as they are
double pixelScale(cairo_t* cr, int dpiScale) {
    cairo_surface_t* target = cairo_get_group_target(cr);
    switch (cairo_surface_get_type(target)) {
        case CAIRO_SURFACE_TYPE_PDF:
        case CAIRO_SURFACE_TYPE_PS:
        case CAIRO_SURFACE_TYPE_SVG:
            return 0;
        default:
            break;
    }
    double x = 1;
    double y = 1;
    cairo_surface_get_device_scale(target, &x, &y);
    return std::max({std::abs(x), std::abs(y), static_cast<double>(dpiScale)});
}

/// The device pixels for one unit of `cr`
double pixelsPerUnit(cairo_t* cr) {
    cairo_matrix_t m;
    cairo_get_matrix(cr, &m);
    double x = 1;
    double y = 1;
    cairo_surface_get_device_scale(cairo_get_group_target(cr), &x, &y);
    return std::sqrt(std::abs((m.xx * m.yy - m.xy * m.yx) * x * y));
}

/**
 * Whether Cairo can paint this line here. An error of a cairo_t stays, so that nothing would be painted after it,
 * and the context is that of other things too: large letters are tried on a context of their own first.
 */
bool canShowLine(cairo_t* cr, PangoLayoutLine* line, double fontSize) {
    if (fontSize * pixelsPerUnit(cr) <= LARGE_LETTERS) {
        return true;
    }
    cairo_matrix_t matrix;
    cairo_get_matrix(cr, &matrix);
    double x = 1;
    double y = 1;
    cairo_surface_get_device_scale(cairo_get_group_target(cr), &x, &y);
    const xoj::util::CairoSurfaceSPtr pixel(cairo_image_surface_create(CAIRO_FORMAT_A8, 1, 1), xoj::util::adopt);
    const xoj::util::CairoSPtr probe(cairo_create(pixel.get()), xoj::util::adopt);
    matrix.xx *= x;
    matrix.xy *= x;
    matrix.yx *= y;
    matrix.yy *= y;
    matrix.x0 = matrix.y0 = 0;
    cairo_set_matrix(probe.get(), &matrix);
    cairo_move_to(probe.get(), 0, 0);
    pango_cairo_show_layout_line(probe.get(), line);
    return cairo_status(probe.get()) == CAIRO_STATUS_SUCCESS;
}

/// Clips to where a line of this width along the path can be, so that a group is no larger than that
void clipToLine(cairo_t* cr, const std::vector<PathStep>& path, double width) {
    constexpr double NONE = std::numeric_limits<double>::infinity();
    double left = NONE, top = NONE, right = -NONE, bottom = -NONE;
    const auto include = [&](const xoj::util::Point<double>& p) {
        left = std::min(left, p.x);
        top = std::min(top, p.y);
        right = std::max(right, p.x);
        bottom = std::max(bottom, p.y);
    };
    for (const auto& step: path) {
        if (step.type == PathStep::Type::Curve) {  // it stays between its four points
            include(step.c1);
            include(step.c2);
        }
        if (step.type != PathStep::Type::Close) {
            include(step.to);
        }
    }
    if (left > right) {
        return;
    }
    // Half the width in user units; the margin for the antialiasing is added in device units
    left -= width / 2;
    top -= width / 2;
    right += width / 2;
    bottom += width / 2;
    double xs[] = {left, right, right, left};
    double ys[] = {top, top, bottom, bottom};
    for (int i = 0; i < 4; ++i) {
        cairo_user_to_device(cr, &xs[i], &ys[i]);
    }
    const double x = std::floor(*std::min_element(xs, xs + 4)) - 2;
    const double y = std::floor(*std::min_element(ys, ys + 4)) - 2;
    cairo_matrix_t matrix;
    cairo_get_matrix(cr, &matrix);
    cairo_identity_matrix(cr);
    cairo_rectangle(cr, x, y, std::ceil(*std::max_element(xs, xs + 4)) + 2 - x,
                    std::ceil(*std::max_element(ys, ys + 4)) + 2 - y);
    cairo_clip(cr);
    cairo_set_matrix(cr, &matrix);
}

bool paintPathItem(cairo_t* cr, const DrawingItem& item, double scale, const std::function<bool()>& goOn) {
    if (!item.fill && !item.stroke && !item.gradient) {
        return true;
    }
    std::vector<PathStep> fewer;
    const std::vector<PathStep>* path = &item.path;
    // Of a line thinner than a pixel, each step which is left out takes ink with it
    if (scale > 0 && item.path.size() > THIN_ABOVE && item.stroke && item.width * pixelsPerUnit(cr) >= 1) {
        fewer = thinned(cr, item.path, 2 * scale);
        path = &fewer;
    }
    // A long line is stroked in pieces, so that the painting can stop between them. One which lets through what is
    // below it then needs a group, which there is not where lines are kept as lines
    const bool opaque = item.stroke && item.stroke->alpha == 0xff;
    if (item.stroke && path->size() > PIECE && (opaque || scale > 0)) {
        if (item.fill || item.gradient) {
            appendPath(cr, *path);
            fillPath(cr, item);
            cairo_new_path(cr);
            if (goOn && !goOn()) {  // Cairo cannot be stopped inside of one filling
                return false;
            }
        }
        cairo_set_line_width(cr, item.width);
        if (opaque) {
            setColour(cr, *item.stroke);
            return strokeInPieces(cr, *path, goOn);
        }
        // Stroked opaque on its own first, so that the pieces do not add up
        xoj::util::CairoSaveGuard guard(cr);
        clipToLine(cr, *path, item.width);
        cairo_push_group(cr);
        Color solid = *item.stroke;
        solid.alpha = 0xff;
        setColour(cr, solid);
        const bool finished = strokeInPieces(cr, *path, goOn);
        cairo_pop_group_to_source(cr);
        cairo_paint_with_alpha(cr, item.stroke->alpha / 255.0);
        return finished;
    }
    appendPath(cr, *path);
    paintPath(cr, item);
    return true;
}

/// Clips and transforms `cr`, whose matrix is `base`, for the items of a group
void enter(cairo_t* cr, const DrawingPlace& place, const cairo_matrix_t& base) {
    cairo_matrix_t matrix;
    for (const auto& clip: place.clips) {
        cairo_matrix_multiply(&matrix, &clip.matrix, &base);
        cairo_set_matrix(cr, &matrix);
        cairo_rectangle(cr, clip.box.x, clip.box.y, clip.box.width, clip.box.height);
        cairo_clip(cr);
    }
    cairo_matrix_multiply(&matrix, &place.matrix, &base);
    cairo_set_matrix(cr, &matrix);
}

/// A box without (noteworthy) size has no ellipse or picture, and would break the matrix of `cr`
bool hasSize(const xoj::util::Rectangle<double>& box) { return box.width > 1e-6 && box.height > 1e-6; }

}  // namespace

bool xoj::view::drawDrawing(const Drawing& drawing, const Context& ctx, const std::function<bool()>& goOn) {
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
    const double scale = pixelScale(cr, ctx.dpiScale);
    cairo_matrix_t base;
    cairo_get_matrix(cr, &base);
    const DrawingPlace* place = nullptr;  ///< what `cr` is set to: the items of one group follow each other
    xoj::util::GObjectSPtr<PangoContext> textContext;
    bool finished = true;
    for (size_t i = 0; i < items.size() && finished; ++i) {
        if (goOn && !goOn()) {
            finished = false;
            break;
        }
        const DrawingItem& item = items[i];
        if (item.place && item.place->hidden) {
            continue;
        }
        if (item.place.get() != place) {
            if (place) {
                cairo_restore(cr);
            }
            place = item.place.get();
            if (place) {
                cairo_save(cr);
                enter(cr, *place, base);
            }
        }
        switch (item.type) {
            case DrawingItem::Type::Path:
                finished = paintPathItem(cr, item, scale, goOn);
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
                if (!textContext) {
                    textContext = Drawing::createTextContext();
                }
                for (const auto& piece: item.lines) {
                    const std::string_view trimmed = Drawing::trimLineEnd(piece.text);
                    if (trimmed.empty() || piece.width <= 0) {
                        continue;
                    }
                    const XojFont& font = piece.font ? *piece.font : item.font;
                    const Color color = piece.fill ? *piece.fill : *item.fill;
                    if (color.alpha == 0) {
                        continue;
                    }
                    const auto layout = Drawing::layoutLine(trimmed, font, piece.rtl, textContext.get());
                    PangoLayoutLine* line = pango_layout_get_line_readonly(layout.get(), 0);
                    if (!line) {
                        continue;
                    }
                    PangoRectangle logical{};
                    pango_layout_line_get_extents(line, nullptr, &logical);
                    const double naturalWidth = pango_units_to_double(logical.width);
                    if (naturalWidth <= 0) {
                        continue;
                    }
                    const double scaleX = piece.width / naturalWidth;
                    xoj::util::CairoSaveGuard moved(cr);
                    setColour(cr, color);
                    cairo_translate(cr, piece.x, piece.y);
                    if (std::abs(scaleX - 1.0) > 1e-5) {
                        cairo_scale(cr, scaleX, 1.0);
                    }
                    cairo_move_to(cr, 0, 0);
                    if (canShowLine(cr, line, font.getSize())) {
                        pango_cairo_show_layout_line(cr, line);
                    }
                    cairo_new_path(cr);
                }
                break;
            }
            case DrawingItem::Type::Image:
                if (hasSize(item.box)) {
                    paintImage(cr, item, drawing.imageOf(i), drawing.imageIdOf(i));
                }
                break;
        }
    }

    if (place) {
        cairo_restore(cr);
    }
    if (ctx.fadeOutNonAudio) {
        cairo_pop_group_to_source(cr);
        cairo_paint_with_alpha(cr, OPACITY_NO_AUDIO);
    }
    return finished;
}
