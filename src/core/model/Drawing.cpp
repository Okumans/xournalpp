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

/// False for "nan" and "inf"
bool isWithin(double v) { return std::abs(v) <= Drawing::MAX_COORDINATE; }
bool isWithin(const xoj::util::Point<double>& p) { return isWithin(p.x) && isWithin(p.y); }
bool isWithin(const Range& r) { return isWithin(r.minX) && isWithin(r.minY) && isWithin(r.maxX) && isWithin(r.maxY); }

const char* nameOf(DrawingItem::Type type) {
    switch (type) {
        case DrawingItem::Type::Path:
            return "path";
        case DrawingItem::Type::Ellipse:
            return "ellipse";
        case DrawingItem::Type::Text:
            return "text";
        case DrawingItem::Type::Image:
            return "image";
    }
    return "?";
}

bool isValidUtf8(std::string_view s) { return g_utf8_validate(s.data(), static_cast<gssize>(s.size()), nullptr); }

bool isVisible(const std::optional<Color>& c) { return c && c->alpha != 0; }

std::string checkBox(const xoj::util::Rectangle<double>& box) {
    if (!isWithin(xoj::util::Point<double>{box.x, box.y}) || !(box.width >= 0 && box.height >= 0) ||
        !isWithin(xoj::util::Point<double>{box.x + box.width, box.y + box.height})) {
        return "the box needs numbers within +-100000, its width and height not negative";
    }
    return {};
}

std::string checkStroke(const DrawingItem& item) {
    if (item.stroke && !(item.width > 0 && item.width <= Drawing::MAX_WIDTH)) {
        return "the line width has to be above 0 and at most 1000";
    }
    return {};
}

/// Stops the loader before it unpacks more than `maxPixels`
struct SizeCheck {
    size_t maxPixels;
    bool known = false;
    size_t pixels = 0;
};

void onSizePrepared(GdkPixbufLoader* loader, gint width, gint height, gpointer data) {
    auto* check = static_cast<SizeCheck*>(data);
    check->known = true;
    check->pixels = static_cast<size_t>(std::max(width, 0)) * static_cast<size_t>(std::max(height, 0));
    if (check->pixels > check->maxPixels) {
        gdk_pixbuf_loader_set_size(loader, 0, 0);  // no size: the loader stops here
    }
}

/// The number of pixels, read from the header only. Nothing: the header cannot be read
std::optional<size_t> pixelsOfFile(std::string_view bytes, size_t maxPixels) {
    SizeCheck check{maxPixels};
    xoj::util::GObjectSPtr<GdkPixbufLoader> loader(gdk_pixbuf_loader_new(), xoj::util::adopt);
    g_signal_connect(loader.get(), "size-prepared", G_CALLBACK(onSizePrepared), &check);
    constexpr size_t CHUNK = 4096;
    for (size_t at = 0; at < bytes.size() && !check.known; at += CHUNK) {
        if (!gdk_pixbuf_loader_write(loader.get(), reinterpret_cast<const guchar*>(bytes.data() + at),
                                     std::min(CHUNK, bytes.size() - at), nullptr)) {
            break;
        }
    }
    gdk_pixbuf_loader_close(loader.get(), nullptr);
    return check.known ? std::optional(check.pixels) : std::nullopt;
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
    static ImageCache cache;
    return cache;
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
    const auto pixels = pixelsOfFile(*bytes, room);
    if (!pixels) {
        return "the picture cannot be read";
    }
    if (*pixels == 0 || *pixels > room) {
        return TOO_MANY_PIXELS;
    }
    auto decoded = xoj::media::decodeEncodedImage(bytes, probe, Drawing::MAX_IMAGE_PIXELS);
    if (decoded.error || !decoded.firstFrame) {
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

}  // namespace

auto Drawing::make(std::vector<DrawingItem> items, std::string& error) -> std::shared_ptr<const Drawing> {
    error.clear();
    const auto fail = [&](size_t index, std::string_view what) -> std::shared_ptr<const Drawing> {
        error = "item " + std::to_string(index + 1) + " (" + nameOf(items[index].type) + "): ";
        error += what;
        return nullptr;
    };
    if (items.size() > MAX_ITEMS) {
        error = "a drawing has at most " + std::to_string(MAX_ITEMS) + " items";
        return nullptr;
    }

    std::vector<Prepared> prepared(items.size());
    Range painted;
    size_t steps = 0;
    size_t textBytes = 0;
    size_t pixels = 0;
    std::set<const Unpacked*> pictures;  ///< the same bytes count once

    for (size_t i = 0; i < items.size(); ++i) {
        const DrawingItem& item = items[i];
        Range range;  // of this item
        std::string problem;
        switch (item.type) {
            case DrawingItem::Type::Path:
                steps += item.path.size();
                if (steps > MAX_PATH_STEPS) {
                    return fail(i, "the paths of a drawing have at most " + std::to_string(MAX_PATH_STEPS) +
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
                if (!isValidUtf8(item.text) || !isValidUtf8(item.font.getName())) {
                    return fail(i, "the text and the font have to be valid UTF-8");
                }
                if (item.font.getName().empty() || item.font.getName().size() > MAX_FAMILY_BYTES) {
                    return fail(i, "the font needs a name of at most 200 bytes");
                }
                const double size = item.font.getSize();
                if (!(size >= MIN_FONT_SIZE && size <= MAX_FONT_SIZE)) {
                    return fail(i, "the font size has to be from 0.1 to 1000 points");
                }
                auto text = std::make_shared<::Text>();
                text->setText(item.text);
                text->setFont(item.font);
                text->setColor(*item.fill);
                if (item.box.width > 0) {
                    text->setWrap(item.box.width);
                }
                if (!item.text.empty()) {
                    range = extentsOf(layoutWords(*text).get(), size);
                    range.translate(item.box.x, item.box.y);
                    if (!isWithin(range)) {
                        return fail(i, "the text is too large to be laid out");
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
        if (item.type == DrawingItem::Type::Path || item.type == DrawingItem::Type::Ellipse) {
            if (isVisible(item.stroke)) {
                range.addPadding(item.width / 2);
            } else if (!isVisible(item.fill)) {
                range = Range();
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
