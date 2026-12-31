#include "Drawing.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <map>
#include <mutex>
#include <set>
#include <string_view>
#include <utility>

#include <glib.h>
#include <pango/pangocairo.h>

#include "model/ImageCodec.h"
#include "model/Text.h"

namespace {

constexpr double MIN_ZOOM_FOR_REPAINT = 0.05;
/// Pango counts 1/1024 of a point as int. Words whose bytes times font size are more are measured smaller first
constexpr double LARGEST_MEASURED_AS_IS = 2.5e5;
constexpr auto TEXT_TOO_LARGE = "the text is too large to be laid out";

/// False for "nan" and "inf"
bool isWithin(double v) { return std::abs(v) <= Drawing::MAX_COORDINATE; }
bool isWithin(const xoj::util::Point<double>& p) { return isWithin(p.x) && isWithin(p.y); }
bool isWithin(const Range& r) { return isWithin(r.minX) && isWithin(r.minY) && isWithin(r.maxX) && isWithin(r.maxY); }

bool isValidUtf8(std::string_view s) { return g_utf8_validate(s.data(), static_cast<gssize>(s.size()), nullptr); }

bool isVisible(const std::optional<Color>& c) { return c && c->alpha != 0; }

std::string checkBox(const xoj::util::Rectangle<double>& box) {
    if (!isWithin(xoj::util::Point<double>{box.x, box.y}) || !(box.width >= 0 && box.height >= 0) ||
        !isWithin(xoj::util::Point<double>{box.x + box.width, box.y + box.height})) {
        return "the box needs numbers within +-100000, its width and height not negative";
    }
    return {};
}

/// The message about what is wrong with the words and the font of a text item
std::string checkWords(const DrawingItem& item) {
    if (!isValidUtf8(item.text) || !isValidUtf8(item.font.getName())) {
        return "the text and the font have to be valid UTF-8";
    }
    if (item.font.getName().empty() || item.font.getName().size() > Drawing::MAX_FAMILY_BYTES) {
        return "the font needs a name of at most 200 bytes";
    }
    const double size = item.font.getSize();
    if (!(size >= Drawing::MIN_FONT_SIZE && size <= Drawing::MAX_FONT_SIZE)) {
        return "the font size has to be from 0.1 to 1000 points";
    }
    return {};
}

std::string checkGradient(const DrawingGradient& g) {
    if (!isWithin(g.from) || (!g.radial && !isWithin(g.to)) ||
        (g.radial && !(g.radius > 0 && g.radius <= Drawing::MAX_COORDINATE))) {
        return "a gradient needs points within +-100000, and a radius above 0";
    }
    if (g.stops.size() < Drawing::MIN_STOPS || g.stops.size() > Drawing::MAX_STOPS) {
        return "a gradient has 2 to 16 stops";
    }
    double last = 0;
    for (const auto& stop: g.stops) {
        if (!(stop.at >= last && stop.at <= 1)) {
            return "the stops of a gradient are at places from 0 to 1, in their order";
        }
        last = stop.at;
    }
    return {};
}

/// The factor by which the matrix makes areas larger, as a length
double scaleOf(const cairo_matrix_t& m) { return std::sqrt(std::abs(m.xx * m.yy - m.xy * m.yx)); }

bool isUsable(const cairo_matrix_t& m) {
    for (const double v: {m.xx, m.yx, m.xy, m.yy, m.x0, m.y0}) {
        if (!std::isfinite(v)) {
            return false;
        }
    }
    const double scale = scaleOf(m);
    return scale >= Drawing::MIN_SCALE && scale <= Drawing::MAX_SCALE;
}

/// The box around `range` once the matrix has moved it
Range transformed(const Range& range, const cairo_matrix_t& matrix) {
    Range result;
    for (const double x: {range.minX, range.maxX}) {
        for (const double y: {range.minY, range.maxY}) {
            double px = x;
            double py = y;
            cairo_matrix_transform_point(&matrix, &px, &py);
            result.addPoint(px, py);
        }
    }
    return result;
}

/// What of the range, which is in the coordinates of an item with this place, is painted on the drawing
std::string placed(Range& range, const DrawingPlace& place) {
    if (!isUsable(place.matrix)) {
        return "the groups around it scale it out of all use";
    }
    for (const auto& clip: place.clips) {
        if (!isUsable(clip.matrix) || !checkBox(clip.box).empty()) {
            return "the box of \"clip\" needs numbers within +-100000, its width and height not negative";
        }
    }
    if (!range.isValid()) {
        return {};
    }
    range = transformed(range, place.matrix);
    if (!isWithin(range) || !isWithin(xoj::util::Point<double>{place.matrix.x0, place.matrix.y0})) {
        return "the group puts it outside of +-100000";
    }
    for (const auto& clip: place.clips) {
        const auto& box = clip.box;
        const Range shown = transformed(Range(box.x, box.y, box.x + box.width, box.y + box.height), clip.matrix);
        range = range.intersect(shown);
    }
    return {};
}

std::string checkStroke(const DrawingItem& item) {
    if (item.stroke && !(item.width > 0 && item.width <= Drawing::MAX_WIDTH)) {
        return "the line width has to be above 0 and at most 1000";
    }
    return {};
}

using UnpackedPtr = std::shared_ptr<const Drawing::Unpacked>;

/**
 * The unpacked images which drawings still hold: a tool which shows the same picture at every motion of the pen unpacks
 * it once. A key cannot be reused while its entry lives, since the entry holds the bytes.
 */
struct ImageCache {
    std::mutex mutex;
    std::map<const std::string*, std::weak_ptr<const Drawing::Unpacked>> entries;

    UnpackedPtr find(const std::string* bytes) {
        std::lock_guard lock(mutex);
        const auto found = entries.find(bytes);
        return found == entries.end() ? nullptr : found->second.lock();
    }
    void add(const UnpackedPtr& image) {
        std::lock_guard lock(mutex);
        std::erase_if(entries, [](const auto& entry) { return entry.second.expired(); });
        entries[image->bytes.get()] = image;
    }
};

ImageCache& imageCache() {
    // Never destroyed: a picture may still be unpacked beside the main thread while the program ends
    static auto* const cache = new ImageCache;
    return *cache;
}

constexpr auto TOO_MANY_PIXELS = "the pictures of a drawing have more than 16 megapixels together";

/// `room`: how many pixels the drawing may still take. One which is unpacked already is given whatever its size
std::string unpack(const std::shared_ptr<const std::string>& bytes, size_t room, UnpackedPtr& result) {
    if (!bytes || bytes->empty()) {
        return "there are no bytes of a picture";
    }
    if ((result = imageCache().find(bytes.get()))) {
        return {};  // the caller counts its pixels
    }
    if (bytes->size() > Drawing::MAX_IMAGE_BYTES) {
        return "the picture file is larger than 16 MiB";
    }
    const auto probe = xoj::media::probeEncodedImage(*bytes);
    if (probe.format != xoj::media::ImageFormat::Png && probe.format != xoj::media::ImageFormat::Jpeg) {
        return "only PNG and JPEG pictures can be used";
    }
    const auto pixels = xoj::media::pixelCountOfHeader(*bytes);
    if (!pixels) {
        return "the picture cannot be read";
    }
    if (*pixels > room) {
        return TOO_MANY_PIXELS;
    }
    auto decoded = xoj::media::decodeEncodedImage(bytes, probe, Drawing::MAX_IMAGE_PIXELS);
    // A side above what cairo can hold gives a surface which only says so
    if (decoded.error || !decoded.firstFrame ||
        cairo_surface_status(decoded.firstFrame.get()) != CAIRO_STATUS_SUCCESS) {
        return "the picture cannot be read";
    }
    cairo_surface_flush(decoded.firstFrame.get());
    static std::atomic<uint64_t> lastId{0};
    result = std::make_shared<const Drawing::Unpacked>(Drawing::Unpacked{bytes, decoded.firstFrame, *pixels, ++lastId});
    imageCache().add(result);
    return {};
}

/// A layout which looks the same at every zoom and on every surface: without hinted metrics
xoj::util::GObjectSPtr<PangoLayout> layoutWords(const Text& text) {
    auto layout = text.createFilledPangoLayout();
    auto* options = cairo_font_options_create();
    cairo_font_options_set_hint_metrics(options, CAIRO_HINT_METRICS_OFF);
    cairo_font_options_set_hint_style(options, CAIRO_HINT_STYLE_NONE);
    pango_cairo_context_set_font_options(pango_layout_get_context(layout.get()), options);
    cairo_font_options_destroy(options);
    pango_layout_context_changed(layout.get());
    return layout;
}

/// What the words of `layout` cover, with the top left corner of the text at (0, 0)
Range extentsOf(PangoLayout* layout, double fontSize) {
    PangoRectangle ink;
    PangoRectangle logical;
    pango_layout_get_extents(layout, &ink, &logical);
    Range range;
    for (const auto& r: {ink, logical}) {
        range.addPoint(pango_units_to_double(r.x), pango_units_to_double(r.y));
        range.addPoint(pango_units_to_double(r.x + r.width), pango_units_to_double(r.y + r.height));
    }
    // Glyph outlines can reach a little beyond the ink box of the font's tables
    range.addPadding(0.05 * fontSize);
    return range;
}

std::shared_ptr<::Text> textOf(const DrawingItem& item) {
    auto text = std::make_shared<::Text>();
    text->setText(item.text);
    text->setFont(item.font);
    if (item.fill) {
        text->setColor(*item.fill);
    }
    if (item.box.width > 0) {
        text->setWrap(item.box.width);
    }
    if (item.anchorX > 0) {
        text->setAlignment(item.anchorX < 1 ? TextAlignment::CENTER : TextAlignment::RIGHT);
    }
    return text;
}

/**
 * The layout of the words of a Text item, or nothing and a `problem` if they cover more than a drawing may: the one
 * check for the item and for textSize(). Nothing is hinted, so the size of the words grows with that of the font, and
 * a layout which is too large for the numbers of Pango can be measured smaller.
 */
xoj::util::GObjectSPtr<PangoLayout> checkedLayout(const DrawingItem& item, std::string& problem) {
    const double size = item.font.getSize();
    const double asked = static_cast<double>(item.text.size()) * size;
    if (asked > LARGEST_MEASURED_AS_IS) {
        const double k = LARGEST_MEASURED_AS_IS / asked;
        DrawingItem smaller = item;
        smaller.font = XojFont(item.font.getName(), size * k);
        smaller.box.width *= k;
        const Range r = extentsOf(layoutWords(*textOf(smaller)).get(), size * k);
        if (!isWithin(Range(r.minX / k, r.minY / k, r.maxX / k, r.maxY / k))) {
            problem = TEXT_TOO_LARGE;
            return {};
        }
    }
    auto layout = layoutWords(*textOf(item));
    if (!isWithin(extentsOf(layout.get(), size))) {
        problem = TEXT_TOO_LARGE;
        return {};
    }
    return layout;
}

/// The message about what is wrong with a path, and its range without the line width
std::string checkPath(const std::vector<PathStep>& path, Range& range) {
    if (!path.empty() && path.front().type != PathStep::Type::Move) {
        return "a path has to start with a move";
    }
    for (const auto& step: path) {
        if (step.type == PathStep::Type::Close) {
            continue;
        }
        const bool curve = step.type == PathStep::Type::Curve;
        if (!isWithin(step.to) || (curve && (!isWithin(step.c1) || !isWithin(step.c2)))) {
            return "the points of a path need numbers within +-100000";
        }
        range.addPoint(step.to);
        if (curve) {
            // A curve stays inside the points which control it
            range.addPoint(step.c1);
            range.addPoint(step.c2);
        }
    }
    return {};
}

/**
 * Moves the top left corner of the text, so that the point its anchor names is where box.x, box.y was. To the right of
 * 0 the words are measured, not the width where they break: the lines of a short text do not reach it.
 */
void anchor(DrawingItem& item, PangoLayout* layout) {
    if (item.anchorX == 0 && item.anchorY == 0) {
        return;
    }
    PangoRectangle logical;
    pango_layout_get_extents(layout, nullptr, &logical);
    if (item.anchorX > 0) {
        item.box.x -= pango_units_to_double(logical.x) + item.anchorX * pango_units_to_double(logical.width);
    }
    item.box.y -= item.anchorY * pango_units_to_double(logical.height);
    item.anchorX = item.anchorY = 0;
}

}  // namespace

auto Drawing::textSize(const std::string& text, const XojFont& font, double width, std::string& problem)
        -> std::optional<xoj::util::Point<double>> {
    DrawingItem item;
    item.type = DrawingItem::Type::Text;
    item.text = text;
    item.font = font;
    item.box = {0, 0, width, 0};
    if (text.size() > MAX_TEXT_BYTES) {
        problem = "the texts of a drawing have at most 10000 bytes together";
    } else if (!(width >= 0 && width <= MAX_COORDINATE)) {
        problem = "the width has to be above 0 and at most 100000";
    } else {
        problem = checkWords(item);
    }
    if (!problem.empty()) {
        return std::nullopt;
    }
    const auto layout = checkedLayout(item, problem);
    if (!layout) {
        return std::nullopt;
    }
    PangoRectangle logical;
    pango_layout_get_extents(layout.get(), nullptr, &logical);
    return xoj::util::Point<double>{pango_units_to_double(logical.width), pango_units_to_double(logical.height)};
}

auto Drawing::make(std::vector<DrawingItem> items, Problem& problem, const Limits& limits)
        -> std::shared_ptr<const Drawing> {
    problem = {};
    const auto fail = [&](size_t index, std::string_view what) -> std::shared_ptr<const Drawing> {
        problem = {index, std::string(what)};
        return nullptr;
    };
    if (items.size() > limits.items) {
        problem.what = "a drawing has at most " + std::to_string(limits.items) + " items";
        return nullptr;
    }

    std::vector<Prepared> prepared(items.size());
    Range painted;
    size_t steps = 0;
    size_t textBytes = 0;
    size_t pixels = 0;
    size_t gradients = 0;
    std::set<const Unpacked*> pictures;  ///< the same bytes count once

    for (size_t i = 0; i < items.size(); ++i) {
        const DrawingItem& item = items[i];
        Range range;  // of this item
        std::string problem;
        switch (item.type) {
            case DrawingItem::Type::Path:
                if (item.gradient) {
                    if (item.fill) {
                        return fail(i, "a path is filled with a color or with a gradient");
                    }
                    if (++gradients > limits.gradients) {
                        return fail(i, "a drawing has at most " + std::to_string(limits.gradients) +
                                               " items with a gradient");
                    }
                    problem = checkGradient(*item.gradient);
                    if (!problem.empty()) {
                        break;
                    }
                }
                steps += item.path.size();
                if (steps > limits.steps) {
                    return fail(i, "the paths of a drawing have at most " + std::to_string(limits.steps) +
                                           " steps together");
                }
                problem = checkPath(item.path, range);
                if (problem.empty()) {
                    problem = checkStroke(item);
                }
                break;
            case DrawingItem::Type::Ellipse:
                problem = checkBox(item.box);
                if (problem.empty()) {
                    problem = checkStroke(item);
                }
                if (problem.empty() && item.box.width > 0 && item.box.height > 0) {
                    range.addPoint(item.box.x, item.box.y);
                    range.addPoint(item.box.x + item.box.width, item.box.y + item.box.height);
                }
                break;
            case DrawingItem::Type::Text: {
                textBytes += item.text.size();
                if (textBytes > MAX_TEXT_BYTES) {
                    return fail(i, "the texts of a drawing have at most 10000 bytes together");
                }
                problem = checkBox(item.box);
                if (!problem.empty()) {
                    break;
                }
                if (item.stroke) {
                    return fail(i, "a text has no stroke, its letters are painted with the fill colour");
                }
                if (!item.fill) {
                    return fail(i, "a text needs a fill colour");
                }
                if (std::string what = checkWords(item); !what.empty()) {
                    return fail(i, what);
                }
                const double size = item.font.getSize();
                if (item.place && !item.place->hidden &&
                    size * scaleOf(item.place->matrix) > MAX_FONT_SIZE * (1 + 1e-9)) {
                    return fail(i, "the font size, with the scale of the groups around it, has to be at most 1000 "
                                   "points");
                }
                auto text = textOf(item);
                if (!item.text.empty()) {
                    std::string tooLarge;
                    const auto layout = checkedLayout(item, tooLarge);
                    if (!layout) {
                        return fail(i, tooLarge);
                    }
                    anchor(items[i], layout.get());
                    range = extentsOf(layout.get(), size);
                    range.translate(item.box.x, item.box.y);
                    if (!isWithin(range)) {
                        return fail(i, TEXT_TOO_LARGE);
                    }
                    if (!isVisible(item.fill)) {
                        range = Range();
                    }
                }
                prepared[i].text = std::move(text);
                break;
            }
            case DrawingItem::Type::Image:
                problem = checkBox(item.box);
                if (!problem.empty()) {
                    break;
                }
                if (item.stroke || item.fill) {
                    return fail(i, "a picture has no stroke and no fill");
                }
                problem = unpack(item.image, MAX_IMAGE_PIXELS - pixels, prepared[i].image);
                if (problem.empty() && pictures.insert(prepared[i].image.get()).second) {
                    pixels += prepared[i].image->pixels;
                    if (pixels > MAX_IMAGE_PIXELS) {
                        return fail(i, TOO_MANY_PIXELS);
                    }
                }
                if (problem.empty() && item.box.width > 0 && item.box.height > 0) {
                    range.addPoint(item.box.x, item.box.y);
                    range.addPoint(item.box.x + item.box.width, item.box.y + item.box.height);
                }
                break;
        }
        if (!problem.empty()) {
            return fail(i, problem);
        }
        if (item.gradient) {
            if (item.stroke && isVisible(item.stroke)) {
                range.addPadding(item.width / 2);
            } else if (std::none_of(item.gradient->stops.begin(), item.gradient->stops.end(),
                                    [](const auto& stop) { return stop.color.alpha != 0; })) {
                range = Range();
            }
        } else if (item.type == DrawingItem::Type::Path || item.type == DrawingItem::Type::Ellipse) {
            if (isVisible(item.stroke)) {
                range.addPadding(item.width / 2);
            } else if (!isVisible(item.fill)) {
                range = Range();
            }
        }
        if (item.place && item.place->hidden) {
            range = Range();
        } else if (item.place) {
            if (std::string what = placed(range, *item.place); !what.empty()) {
                return fail(i, what);
            }
        }
        if (range.isValid()) {
            painted = painted.unite(range);
        }
    }
    return std::shared_ptr<const Drawing>(new Drawing(std::move(items), std::move(prepared), painted));
}

Drawing::Drawing(std::vector<DrawingItem> items, std::vector<Prepared> prepared, Range range):
        itemList(std::move(items)), prepared(std::move(prepared)), paintedRange(range) {}

auto Drawing::repaintBounds(double zoom) const -> Range {
    Range range = paintedRange;
    if (range.isValid()) {
        range.addPadding(2.0 / std::max(zoom, MIN_ZOOM_FOR_REPAINT));
    }
    return range;
}

auto Drawing::imageOf(size_t index) const -> cairo_surface_t* {
    return prepared[index].image ? prepared[index].image->surface.get() : nullptr;
}

auto Drawing::imageIdOf(size_t index) const -> uint64_t {
    return prepared[index].image ? prepared[index].image->id : 0;
}

auto Drawing::layoutOf(size_t index) const -> xoj::util::GObjectSPtr<PangoLayout> {
    const auto& text = prepared[index].text;
    return text ? layoutWords(*text) : xoj::util::GObjectSPtr<PangoLayout>();
}
