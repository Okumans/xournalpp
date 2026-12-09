#include "Image.h"

#include <algorithm>  // for min
#include <array>      // for array
#include <cmath>      // for sqrt
#include <memory>
#include <utility>  // for move, pair

#include <cairo.h>    // for cairo_surface_destroy
#include <gdk/gdk.h>  // for gdk_cairo_set_sourc...
#include <glib.h>     // for guchar

#include "model/Element.h"   // for Element, ELEMENT_IMAGE
#include "util/Assert.h"     // for xoj_assert
#include "util/Rectangle.h"  // for Rectangle
#include "util/i18n.h"
#include "util/matrix/RectangleMultiply.h"
#include "util/raii/GObjectSPtr.h"  // for GObjectSPtr
#include "util/safe_casts.h"
#include "util/serializing/ObjectInputStream.h"   // for ObjectInputStream
#include "util/serializing/ObjectOutputStream.h"  // for ObjectOutputStream

using xoj::util::Rectangle;

static xoj::util::CairoSurfaceSPtr bufferFromPixbuf(GdkPixbuf* img);

Image::Image(): RectangularElement(ELEMENT_IMAGE) {}

Image::~Image() {
    if (this->format) {
        gdk_pixbuf_format_free(this->format);
        this->format = nullptr;
    }
}

auto Image::clone() const -> ElementPtr {
    auto img = std::make_unique<Image>();
    static_cast<RectangularElement&>(*img) = *this;

    {
        std::lock_guard lock(this->frameMutex);
        img->data = this->data;
        img->image = this->image;
        img->animation = this->animation;
        G_GNUC_BEGIN_IGNORE_DEPRECATIONS
        if (img->animation) {
            img->animationIter.reset(gdk_pixbuf_animation_get_iter(img->animation.get(), nullptr), xoj::util::adopt);
            GdkPixbuf* pixbuf = gdk_pixbuf_animation_iter_get_pixbuf(img->animationIter.get());
            img->image = bufferFromPixbuf(pixbuf);
            const int delay = gdk_pixbuf_animation_iter_get_delay_time(img->animationIter.get());
            img->animationDeadlineUs = delay >= 0 ? g_get_monotonic_time() + delay * 1000LL : 0;
        }
        G_GNUC_END_IGNORE_DEPRECATIONS
    }

    return img;
}

void Image::setImage(std::string_view data) { setImage(std::string(data)); }

void Image::setImage(std::string&& data) {
    std::lock_guard lock(this->frameMutex);
    this->image.reset();
    this->animation.reset();
    this->animationIter.reset();
    this->animationDeadlineUs = 0;
    this->data = std::move(data);

    if (this->format) {
        gdk_pixbuf_format_free(this->format);
        this->format = nullptr;
    }

    // FIXME: awful hack to try to parse the format
    std::array<char*, 4096> buffer{};
    xoj::util::GObjectSPtr<GdkPixbufLoader> loader(gdk_pixbuf_loader_new(), xoj::util::adopt);
    size_t remaining = this->data.size();
    while (remaining > 0) {
        size_t readLen = std::min(remaining, buffer.size());
        if (!gdk_pixbuf_loader_write(loader.get(), reinterpret_cast<const guchar*>(this->data.c_str()), readLen,
                                     nullptr))
            break;
        remaining -= readLen;

        // Try to determine the format early, if possible
        this->format = gdk_pixbuf_loader_get_format(loader.get());
        if (this->format) {
            break;
        }
    }
    gdk_pixbuf_loader_close(loader.get(), nullptr);
    // if the format was not determined early, it can probably be determined now
    if (!this->format) {
        this->format = gdk_pixbuf_loader_get_format(loader.get());
    }
    if (!this->format) {
        return;
    }

    // the format is owned by the pixbuf, so create a copy
    this->format = gdk_pixbuf_format_copy(this->format);
}

static xoj::util::CairoSurfaceSPtr bufferFromPixbuf(GdkPixbuf* img) {
    xoj::util::CairoSurfaceSPtr res(
            cairo_image_surface_create(CAIRO_FORMAT_ARGB32, gdk_pixbuf_get_width(img), gdk_pixbuf_get_height(img)),
            xoj::util::adopt);
    xoj_assert(res);

    // Paint the pixbuf on to the surface
    // NOTE: we do this manually instead of using gdk_cairo_surface_create_from_pixbuf
    // since this does not work in CLI mode.
    cairo_t* cr = cairo_create(res.get());
    gdk_cairo_set_source_pixbuf(cr, img, 0, 0);
    cairo_paint(cr);
    cairo_destroy(cr);
    return res;
}

void Image::setImage(GdkPixbuf* img) {
    std::lock_guard lock(this->frameMutex);
    this->animation.reset();
    this->animationIter.reset();
    this->animationDeadlineUs = 0;
    this->naturalSize = xoj::util::Size<double>(gdk_pixbuf_get_width(img), gdk_pixbuf_get_height(img));
    this->image = bufferFromPixbuf(img);

    const cairo_write_func_t writeFunc = [](void* bufferPtr, const unsigned char* data,
                                            unsigned int length) -> cairo_status_t {
        reinterpret_cast<decltype(Image::data)*>(bufferPtr)->append(reinterpret_cast<const char*>(data), length);
        return CAIRO_STATUS_SUCCESS;
    };
    cairo_surface_write_to_png_stream(image.get(), writeFunc, &data);
}

auto Image::renderBuffer() const -> std::optional<std::string> {
    std::lock_guard lock(this->frameMutex);
    xoj_assert_message(data.length() > 0, "image has no data, cannot render it!");
    if (this->image) {
        // Already rendered
        return std::nullopt;
    }
    xoj::util::GObjectSPtr<GdkPixbufLoader> loader(gdk_pixbuf_loader_new(), xoj::util::adopt);
    g_signal_connect(loader.get(), "size-prepared",
                     G_CALLBACK(+[](GdkPixbufLoader* self, gint width, gint height, gpointer) {
                         static constexpr uint64_t MAX_SIZE =
                                 1 << 25;  ///< Max number of pixels: 32M = more than enough for A4 in 72pp
                         if (width <= 0 || height <= 0) {
                             g_warning("Image::renderBuffer(): non-positive width/height");
                             return;
                         }
                         if (static_cast<uint64_t>(width) * static_cast<uint64_t>(height) > MAX_SIZE) {
                             double ratio = static_cast<double>(width) / static_cast<double>(height);
                             gint maxHeight = floor_cast<gint>(std::sqrt(MAX_SIZE / ratio));
                             gint maxWidth = floor_cast<gint>(maxHeight * ratio);
                             g_warning("Trying to open an image too big %d x %d. Resizing it to %d x %d", width, height,
                                       maxWidth, maxHeight);
                             gdk_pixbuf_loader_set_size(self, maxWidth, maxHeight);
                         }
                     }),
                     nullptr);
    GError* err = nullptr;
    bool success = gdk_pixbuf_loader_write(loader.get(), reinterpret_cast<const guchar*>(this->data.c_str()),
                                           this->data.length(), &err);
    if (!success) {
        if (err != nullptr) {
            std::string msg = std::string(_("Failed to load image")) + "\n" + _("Error: ") + err->message;
            g_error_free(err);
            return msg;
        } else {
            return std::string(_("Failed to load image")) + "\n" + _("Unrecoverable error");
        }
    }
    success = gdk_pixbuf_loader_close(loader.get(), &err);
    if (!success) {
        if (err != nullptr) {
            std::string msg = std::string(_("Failed to close image stream")) + "\n" + _("Error: ") + err->message;
            g_error_free(err);
            return msg;
        } else {
            return std::string(_("Failed to close image stream")) + "\n" + _("Unrecoverable error");
        }
    }

    G_GNUC_BEGIN_IGNORE_DEPRECATIONS
    GdkPixbufAnimation* loadedAnimation = gdk_pixbuf_loader_get_animation(loader.get());
    if (loadedAnimation && !gdk_pixbuf_animation_is_static_image(loadedAnimation)) {
        this->animation.reset(loadedAnimation, xoj::util::ref);
        this->animationIter.reset(gdk_pixbuf_animation_get_iter(this->animation.get(), nullptr), xoj::util::adopt);
        GdkPixbuf* pixbuf = gdk_pixbuf_animation_iter_get_pixbuf(this->animationIter.get());
        this->naturalSize = xoj::util::Size<double>(gdk_pixbuf_animation_get_width(this->animation.get()),
                                                    gdk_pixbuf_animation_get_height(this->animation.get()));
        this->image = bufferFromPixbuf(pixbuf);
        const int delay = gdk_pixbuf_animation_iter_get_delay_time(this->animationIter.get());
        this->animationDeadlineUs = delay >= 0 ? g_get_monotonic_time() + delay * 1000LL : 0;
    } else {
        GdkPixbuf* tmp = gdk_pixbuf_loader_get_pixbuf(loader.get());  // Owned by the GdkPixbufLoader
        xoj_assert(tmp != nullptr);
        xoj::util::GObjectSPtr<GdkPixbuf> pixbuf(gdk_pixbuf_apply_embedded_orientation(tmp), xoj::util::adopt);

        this->naturalSize =
                xoj::util::Size<double>(gdk_pixbuf_get_width(pixbuf.get()), gdk_pixbuf_get_height(pixbuf.get()));
        this->image = bufferFromPixbuf(pixbuf.get());
    }
    G_GNUC_END_IGNORE_DEPRECATIONS
    return std::nullopt;
}

auto Image::getImage() const -> xoj::util::raii::CairoSurfaceSPtr {
    if (auto opt = renderBuffer(); opt.has_value()) {
        // An error occurred
        g_warning("%s", opt->c_str());
    }
    std::lock_guard lock(this->frameMutex);
    return this->image;
}

bool Image::isAnimated() const {
    std::lock_guard lock(this->frameMutex);
    return this->animationIter != nullptr;
}

int Image::getAnimationDelay() const {
    G_GNUC_BEGIN_IGNORE_DEPRECATIONS
    std::lock_guard lock(this->frameMutex);
    if (!this->animationIter) {
        return -1;
    }
    const int delay = gdk_pixbuf_animation_iter_get_delay_time(this->animationIter.get());
    if (delay < 0) {
        return delay;
    }
    if (this->animationDeadlineUs == 0) {
        this->animationDeadlineUs = g_get_monotonic_time() + delay * 1000LL;
    }
    const gint64 remainingUs = this->animationDeadlineUs - g_get_monotonic_time();
    return remainingUs <= 0 ? 0 : static_cast<int>((remainingUs + 999) / 1000);
    G_GNUC_END_IGNORE_DEPRECATIONS
}

auto Image::advanceAnimation() const -> std::pair<bool, int> {
    G_GNUC_BEGIN_IGNORE_DEPRECATIONS
    std::lock_guard lock(this->frameMutex);
    if (!this->animationIter) {
        return {false, -1};
    }

    const bool changed = gdk_pixbuf_animation_iter_advance(this->animationIter.get(), nullptr);
    const int delay = gdk_pixbuf_animation_iter_get_delay_time(this->animationIter.get());
    if (changed) {
        this->image = bufferFromPixbuf(gdk_pixbuf_animation_iter_get_pixbuf(this->animationIter.get()));
        this->animationDeadlineUs = delay >= 0 ? g_get_monotonic_time() + delay * 1000LL : 0;
    }
    if (delay < 0) {
        return {changed, delay};
    }
    if (this->animationDeadlineUs == 0) {
        this->animationDeadlineUs = g_get_monotonic_time() + delay * 1000LL;
    }
    const gint64 remainingUs = this->animationDeadlineUs - g_get_monotonic_time();
    return {changed, remainingUs <= 0 ? 0 : static_cast<int>((remainingUs + 999) / 1000)};
    G_GNUC_END_IGNORE_DEPRECATIONS
}

void Image::serialize(ObjectOutputStream& out) const {
    out.writeObject("Image");

    this->RectangularElement::serialize(out);

    out.writeImage(this->data);

    out.endObject();
}

void Image::readSerialized(ObjectInputStream& in) {
    in.readObject("Image");

    this->RectangularElement::readSerialized(in);

    {
        std::lock_guard lock(this->frameMutex);
        this->image.reset();
        this->animation.reset();
        this->animationIter.reset();
        this->animationDeadlineUs = 0;
        this->data = in.readImage();
    }

    in.endObject();
    this->calcSize();
}

void Image::calcSize() const {
    if (auto opt = renderBuffer(); opt.has_value()) {
        // An error occurred
        g_warning("%s", opt->c_str());
        return;
    }
    this->snappedBounds = transformationMatrix * xoj::util::Rectangle<double>({0, 0}, naturalSize);
    this->boundingBox = this->snappedBounds;
    this->sizeCalculated = true;
}

bool Image::hasData() const { return !this->data.empty(); }

const unsigned char* Image::getRawData() const { return reinterpret_cast<const unsigned char*>(this->data.data()); }

size_t Image::getRawDataLength() const { return this->data.size(); }

GdkPixbufFormat* Image::getImageFormat() const { return this->format; }
