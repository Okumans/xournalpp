/*
 * Xournal++
 *
 * Pictures
 *
 * @license GNU GPLv2 or later
 */

#include <memory>  // for make_unique
#include <vector>  // for vector

#include "control/xml/XmlImageNode.h"       // for XmlImageNode
#include "control/xojfile/ElementFormat.h"  // for ElementFormat
#include "control/xojfile/XmlAttrs.h"       // for xml_attrs
#include "control/xojfile/XmlTags.h"        // for xml_tags
#include "model/Image.h"                    // for Image
#include "util/PlaceholderString.h"         // for PlaceholderString
#include "util/i18n.h"                      // for _F, FS

#include "BuiltInFormats.h"
#include "TagTransformation.h"

namespace xoj::xojfile {

namespace {
class ImageFormat final: public ElementFormat {
public:
    std::string_view clipboardName() const override { return "Image"; }
    ElementPtr create() const override { return std::make_unique<Image>(); }
    void save(XmlNode& layer, const Element& e, SaveContext& context) const override {
        const auto& i = static_cast<const Image&>(e);
        auto* image = new XmlImageNode(xoj::xml_tags::NAMES[xoj::xml_tags::Type::IMAGE]);
        layer.addChild(image);
        writeReferencedId(*image, i.getId(), context);

        savePicture(*image, i, context);
        writeUprightBox(*image, i);
        const bool upright = isPositiveScaling(i);
        if (!upright) {
            image->setAttrib(xoj::xml_attrs::MATRIX_STR, matrixOf(i));
        }
        // Metadata to allow for lazy loading
        if (upright || i.hasNaturalSize()) {
            const auto& s = i.getNaturalSize();
            image->setAttrib(xoj::xml_attrs::NATURAL_SIZE_STR, std::vector<double>{s.width, s.height});
        }
    }

private:
    static void savePicture(XmlImageNode& image, const Image& i, SaveContext& context) {
        if (!context.file().encodedPictures) {
            if (auto surface = i.getStaticImage()) {
                image.setImage(surface.get());
            } else {
                // Xournal reads PNG only, and leaving the picture out unnoticed would lose it
                context.refuse(FS(_F("Nothing was exported: a picture on page {1} cannot be read, so it cannot be "
                                     "written to a .xoj file. Delete that picture, or save the document as .xopp "
                                     "instead.") %
                                  context.pageNumber()));
            }
            return;
        }
        if (i.hasData() && i.getProbeInfo().format != xoj::media::ImageFormat::Bmp) {
            image.setImageData(i.getSharedData());
        } else if (auto surface = i.getStaticImage()) {
            image.setImage(surface.get());
        } else {
            // Converting a BMP to PNG is only a convenience: what cannot be decoded is kept as it is
            image.setImageData(i.getSharedData());
        }
    }
};
}  // namespace

const ElementFormat& imageFormat() {
    static const ImageFormat format;
    return format;
}

}  // namespace xoj::xojfile
