/*
 * Xournal++
 *
 * LaTeX formulas
 *
 * @license GNU GPLv2 or later
 */

#include <memory>  // for make_unique
#include <string>  // for string
#include <vector>  // for vector

#include "control/xml/XmlTexNode.h"         // for XmlTexNode
#include "control/xojfile/ElementFormat.h"  // for ElementFormat
#include "control/xojfile/XmlAttrs.h"       // for xml_attrs
#include "control/xojfile/XmlTags.h"        // for xml_tags
#include "model/TexImage.h"                 // for TexImage

#include "BuiltInFormats.h"
#include "TagTransformation.h"

namespace xoj::xojfile {

namespace {
class TexImageFormat final: public ElementFormat {
public:
    std::string_view clipboardName() const override { return "TexImage"; }
    ElementPtr create() const override { return std::make_unique<TexImage>(); }
    void save(XmlNode& layer, const Element& e, SaveContext& context) const override {
        const auto& i = static_cast<const TexImage&>(e);
        auto* image =
                new XmlTexNode(xoj::xml_tags::NAMES[xoj::xml_tags::Type::TEXIMAGE], std::string(i.getBinaryData()));
        layer.addChild(image);
        writeReferencedId(*image, i.getId(), context);

        image->setAttrib(xoj::xml_attrs::TEXT_STR, i.getText().c_str());
        Color texColor = i.getColor();
        texColor.alpha = 0xff;
        if (texColor != Colors::black) {
            image->setAttrib(xoj::xml_attrs::COLOR_STR, colorString(texColor).c_str());
        }
        if (isPositiveScaling(i)) {
            // Save as file version 4 for backward compatibility
            Range r(i.getBoundingBox());
            image->setAttrib(xoj::xml_attrs::LEFT_POS_STR, r.minX);
            image->setAttrib(xoj::xml_attrs::TOP_POS_STR, r.minY);
            image->setAttrib(xoj::xml_attrs::RIGHT_POS_STR, r.maxX);
            image->setAttrib(xoj::xml_attrs::BOTTOM_POS_STR, r.maxY);
            // Add metadata to allow for lazy loading
            const auto& s = i.getNaturalSize();
            image->setAttrib(xoj::xml_attrs::NATURAL_SIZE_STR, std::vector<double>{s.width, s.height});
        } else {
            image->setAttrib(xoj::xml_attrs::MATRIX_STR, matrixOf(i));
        }
    }
};
}  // namespace

const ElementFormat& formulaFormat() {
    static const TexImageFormat format;
    return format;
}

}  // namespace xoj::xojfile
