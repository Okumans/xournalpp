#include "TexImage.h"

#include <algorithm>  // for min
#include <cstring>    // for memcpy
#include <memory>
#include <utility>  // for move

#include "model/Element.h"                        // for Element, ELEMENT_TE...
#include "util/Rectangle.h"                       // for Rectangle
#include "util/matrix/RectangleMultiply.h"        // for operator*
#include "util/serializing/ObjectInputStream.h"   // for ObjectInputStream
#include "util/serializing/ObjectOutputStream.h"  // for ObjectOutputStream

TexImage::TexImage(): RectangularElement(ELEMENT_TEXIMAGE) { this->setColor(Colors::black); }

TexImage::TexImage(const TexImage& other):
        RectangularElement(other), pdf(other.pdf), binaryData(other.binaryData), read(other.read), text(other.text) {
    // Its own pixels: cairo writes into a surface which is drawn from. Not copied with cairo, as another thread may be
    // drawing from that one right now
    cairo_surface_t* const from = other.image.get();
    if (!from) {
        return;
    }
    const int height = cairo_image_surface_get_height(from);
    image.reset(cairo_image_surface_create(cairo_image_surface_get_format(from), cairo_image_surface_get_width(from),
                                           height),
                xoj::util::adopt);
    const unsigned char* source = cairo_image_surface_get_data(from);
    if (source && cairo_surface_status(image.get()) == CAIRO_STATUS_SUCCESS) {
        const int stride = std::min(cairo_image_surface_get_stride(from), cairo_image_surface_get_stride(image.get()));
        for (int y = 0; y < height; ++y) {
            std::memcpy(cairo_image_surface_get_data(image.get()) + y * cairo_image_surface_get_stride(image.get()),
                        source + y * cairo_image_surface_get_stride(from), static_cast<size_t>(stride));
        }
        cairo_surface_mark_dirty(image.get());
    }
}

TexImage::~TexImage() { freeImageAndPdf(); }

void TexImage::freeImageAndPdf() {
    this->image.reset();
    this->pdf.reset();
}

auto TexImage::cloneTexImage() const -> std::unique_ptr<TexImage> {
    return std::unique_ptr<TexImage>(new TexImage(*this));
}

auto TexImage::clone() const -> ElementPtr { return cloneTexImage(); }

auto TexImage::getNativeSize() const -> xoj::util::Size<double> {
    if (pdf) {
        return pdf->getSize();
    }
    if (image) {
        return xoj::util::Size<double>(cairo_image_surface_get_width(image.get()),
                                       cairo_image_surface_get_height(image.get()));
    }
    g_warning("TexImage with no PDF nor Image...");
    return {0, 0};
}

auto TexImage::cairoReadFunction(TexImage* image, unsigned char* data, unsigned int length) -> cairo_status_t {
    const auto& bytes = *image->binaryData;
    for (unsigned int i = 0; i < length; i++, image->read++) {
        if (image->read >= bytes.length()) {
            return CAIRO_STATUS_READ_ERROR;
        }
        data[i] = static_cast<unsigned char>(bytes[image->read]);
    }

    return CAIRO_STATUS_SUCCESS;
}

/**
 * Gets the binary data, a .PNG image or a .PDF
 */
auto TexImage::getBinaryData() const -> std::string const& { return *this->binaryData; }

void TexImage::setText(std::string text) { this->text = std::move(text); }

auto TexImage::getText() const -> std::string { return this->text; }

auto TexImage::loadData(std::string&& bytes, GError** err) -> bool {
    this->freeImageAndPdf();
    auto sharedBytes = std::make_shared<const std::string>(std::move(bytes));
    this->binaryData = sharedBytes;
    this->read = 0;
    this->sizeCalculated = false;
    if (sharedBytes->length() < 4) {
        return false;
    }

    const std::string type = sharedBytes->substr(1, 3);
    if (type == "PDF") {
        auto* holder = new std::shared_ptr<const std::string>(std::move(sharedBytes));
        auto* gBytes = g_bytes_new_with_free_func(
                (*holder)->data(), (*holder)->size(),
                +[](gpointer p) { delete static_cast<std::shared_ptr<const std::string>*>(p); }, holder);
        this->pdf = FormulaPdf::load(gBytes, err);
        g_bytes_unref(gBytes);

        if (!this->pdf) {
            return false;
        }
    } else if (type == "PNG") {
        this->image.reset(cairo_image_surface_create_from_png_stream(
                                  reinterpret_cast<cairo_read_func_t>(&cairoReadFunction), this),
                          xoj::util::adopt);
        if (!this->image || cairo_surface_status(this->image.get()) != CAIRO_STATUS_SUCCESS) {
            this->image.reset();
            return false;
        }
    } else {
        g_warning("Unknown Latex image type: \"%s\"", type.c_str());
        return false;
    }

    return true;
}

auto TexImage::getImage() const -> cairo_surface_t* { return this->image.get(); }

auto TexImage::getPdf() const -> const std::shared_ptr<const FormulaPdf>& { return this->pdf; }

void TexImage::serialize(ObjectOutputStream& out) const {
    out.writeObject("TexImage");

    this->RectangularElement::serialize(out);

    out.writeString(this->text);

    out.writeString(*this->binaryData);

    if (this->getId() != 0) {
        out.writeObject("TexImageId");
        out.writeSizeT(static_cast<size_t>(this->getId()));
        out.endObject();
    }

    out.endObject();
}

void TexImage::readSerialized(ObjectInputStream& in) {
    in.readObject("TexImage");

    this->RectangularElement::readSerialized(in);

    this->text = in.readString();

    std::string data = in.readString();
    this->loadData(std::move(data), nullptr);

    if (in.nextObjectIs("TexImageId")) {
        in.readObject("TexImageId");
        this->setId(static_cast<ShapeId>(in.readSizeT()));
        in.endObject();
    }

    in.endObject();
    this->calcSize();
}

void TexImage::calcSize() const {
    this->naturalSize = getNativeSize();
    this->snappedBounds = transformationMatrix * xoj::util::Rectangle<double>({0, 0}, naturalSize);
    this->boundingBox = this->snappedBounds;
    this->sizeCalculated = true;
}
