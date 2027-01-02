#include "BackgroundImage.h"

#include <algorithm>  // for min, max
#include <cmath>      // for abs, lround, sqrt
#include <string>     // for string
#include <utility>    // for move, as_const

#include <glib-object.h>  // for g_object_unref

#include "util/Stacktrace.h"  // for Stacktrace
#include "util/StringUtils.h"

#include "PageTransform.h"  // for PageTransform, PageSize, nearlyEqual

/*
 * The contents of a background image
 *
 * Internal impl object, dont move this to an external header/source file due this is the best way to reduce code
 * bloat and increase encapsulation. This object is only used in this source scope and is a RAII Container for the
 * GdkPixbuf*
 * No xournal memory leak tests necessary, because we use smart ptrs to ensure memory correctness
 */

struct BackgroundImage::Content {
    Content(fs::path path, GError** error):
            path(std::move(path)), pixbuf(gdk_pixbuf_new_from_file(char_cast(this->path.u8string().c_str()), error)) {}

    Content(GInputStream* stream, fs::path path, GError** error):
            path(std::move(path)), pixbuf(gdk_pixbuf_new_from_stream(stream, nullptr, error)) {}

    Content(GdkPixbuf* ownedPixbuf, fs::path path, bool attach):
            path(std::move(path)), pixbuf(ownedPixbuf), attach(attach) {}

    ~Content() {
        if (this->pixbuf) {
            g_object_unref(this->pixbuf);
            this->pixbuf = nullptr;
        }
    };

    Content(const Content&) = delete;
    Content(Content&&) = default;
    auto operator=(const Content&) -> Content& = delete;
    auto operator=(Content&&) -> Content& = default;

    fs::path path;
    GdkPixbuf* pixbuf = nullptr;
    bool attach = false;
};

void BackgroundImage::free() { this->img.reset(); }

void BackgroundImage::loadFile(fs::path const& path, GError** error) {
    this->img = std::make_shared<Content>(path, error);
}

void BackgroundImage::loadFile(GInputStream* stream, fs::path const& path, GError** error) {
    this->img = std::make_shared<Content>(stream, path, error);
}

auto BackgroundImage::getFilepath() const -> fs::path { return this->img ? this->img->path : fs::path{}; }

void BackgroundImage::setFilepath(fs::path path) {
    if (this->img) {
        this->img->path = std::move(path);
    }
}

auto BackgroundImage::isAttached() const -> bool { return this->img ? this->img->attach : false; }

void BackgroundImage::setAttach(bool attach) {
    if (!this->img) {
        g_warning("BackgroundImage::setAttach: please load first an image before call setAttach!");
        Stacktrace::printStacktrace();
        return;
    }
    this->img->attach = attach;
}

auto BackgroundImage::getPixbuf() -> GdkPixbuf* { return this->img ? this->img->pixbuf : nullptr; }
auto BackgroundImage::getPixbuf() const -> const GdkPixbuf* { return this->img ? this->img->pixbuf : nullptr; }

auto BackgroundImage::isEmpty() const -> bool { return !this->img; }

auto BackgroundImage::withOwnName() const -> BackgroundImage {
    if (!this->img) {
        return *this;
    }
    auto* pixbuf = this->img->pixbuf ? GDK_PIXBUF(g_object_ref(this->img->pixbuf)) : nullptr;
    BackgroundImage out;
    out.img = std::make_shared<Content>(pixbuf, this->img->path, this->img->attach);
    return out;
}

auto BackgroundImage::rotated(int deltaDegreesCW) const -> BackgroundImage {
    if (!this->img || !this->img->pixbuf) {
        return *this;
    }
    int delta = deltaDegreesCW % 360;
    if (delta < 0) {
        delta += 360;
    }
    GdkPixbufRotation rot = GDK_PIXBUF_ROTATE_NONE;
    if (delta == 90) {
        rot = GDK_PIXBUF_ROTATE_CLOCKWISE;
    } else if (delta == 180) {
        rot = GDK_PIXBUF_ROTATE_UPSIDEDOWN;
    } else if (delta == 270) {
        rot = GDK_PIXBUF_ROTATE_COUNTERCLOCKWISE;
    } else {
        return *this;
    }

    GdkPixbuf* rotatedBuf = gdk_pixbuf_rotate_simple(this->img->pixbuf, rot);
    if (!rotatedBuf) {
        return *this;
    }
    BackgroundImage out;
    out.img = std::make_shared<Content>(rotatedBuf, this->img->path, true);
    return out;
}

auto BackgroundImage::transformed(const xoj::PageTransform& transform, xoj::PageSize page) const -> BackgroundImage {
    BackgroundImage image = rotated(transform.degreesCW);
    const auto* pixbuf = std::as_const(image).getPixbuf();
    // The image on the new page
    const auto place = transform.apply(xoj::util::Rectangle<double>(0, 0, page.width, page.height));
    const bool coversPage = std::abs(place.x) < 0.01 && std::abs(place.y) < 0.01 &&
                            xoj::nearlyEqual({place.width, place.height}, transform.size);
    if (!pixbuf || coversPage || place.width <= 0 || place.height <= 0) {
        return image;
    }

    // As many pixels per point as the image has, unless the result would get too large to handle
    constexpr double MAX_LENGTH = 16384;
    constexpr double MAX_AREA = 64e6;
    double sx = gdk_pixbuf_get_width(pixbuf) / place.width;
    double sy = gdk_pixbuf_get_height(pixbuf) / place.height;
    const double wanted = transform.size.width * sx * transform.size.height * sy;
    const double reduction = std::min({1.0, MAX_LENGTH / (transform.size.width * sx),
                                       MAX_LENGTH / (transform.size.height * sy), std::sqrt(MAX_AREA / wanted)});
    sx *= reduction;
    sy *= reduction;

    const int width = std::max(1, static_cast<int>(std::lround(transform.size.width * sx)));
    const int height = std::max(1, static_cast<int>(std::lround(transform.size.height * sy)));
    GdkPixbuf* canvas = gdk_pixbuf_new(GDK_COLORSPACE_RGB, gdk_pixbuf_get_has_alpha(pixbuf), 8, width, height);
    if (!canvas) {
        return image;
    }
    gdk_pixbuf_fill(canvas, 0xffffffff);

    const int left = static_cast<int>(std::lround(place.x * sx));
    const int top = static_cast<int>(std::lround(place.y * sy));
    const int x0 = std::max(left, 0);
    const int y0 = std::max(top, 0);
    const int x1 = std::min(left + static_cast<int>(std::lround(place.width * sx)), width);
    const int y1 = std::min(top + static_cast<int>(std::lround(place.height * sy)), height);
    if (x0 < x1 && y0 < y1) {
        if (reduction == 1.0) {
            gdk_pixbuf_copy_area(pixbuf, x0 - left, y0 - top, x1 - x0, y1 - y0, canvas, x0, y0);
        } else {
            gdk_pixbuf_scale(pixbuf, canvas, x0, y0, x1 - x0, y1 - y0, left, top, reduction, reduction,
                             GDK_INTERP_BILINEAR);
        }
    }

    BackgroundImage out;
    out.img = std::make_shared<Content>(canvas, this->img->path, true);
    return out;
}
