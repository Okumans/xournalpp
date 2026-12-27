/*
 * Xournal++
 *
 * The element which is a link
 *
 * @license GNU GPLv2 or later
 */

#include <memory>  // for make_unique
#include <vector>  // for vector

#include "control/xml/XmlTextNode.h"        // for XmlTextNode
#include "control/xojfile/ElementFormat.h"  // for ElementFormat
#include "control/xojfile/XmlAttrs.h"       // for xml_attrs
#include "control/xojfile/XmlTags.h"        // for xml_tags
#include "model/Link.h"                     // for Link

#include "TagTransformation.h"

#include "BuiltInFormats.h"

namespace xoj::xojfile {

namespace {
class LinkFormat final: public ElementFormat {
public:
    std::string_view clipboardName() const override { return "Link"; }
    ElementPtr create() const override { return std::make_unique<Link>(); }
    bool alwaysWritesAddress() const override { return true; }  // It has always had one, be it empty
    void save(XmlNode& layer, const Element& e, SaveContext&) const override {
        const auto& l = static_cast<const Link&>(e);
        auto* link = new XmlTextNode(xoj::xml_tags::NAMES[xoj::xml_tags::Type::LINK], l.getText());
        layer.addChild(link);

        const XojFont& f = l.getFont();
        link->setAttrib(xoj::xml_attrs::ALIGN_STR, TextAlignment::NAMES[l.getAlignment()]);
        link->setAttrib(xoj::xml_attrs::FONT_STR, f.getName().c_str());
        link->setAttrib(xoj::xml_attrs::SIZE_STR, f.getSize());
        link->setAttrib(xoj::xml_attrs::MATRIX_STR, matrixOf(l));
        link->setAttrib(xoj::xml_attrs::COLOR_STR, colorString(l.getColor()).c_str());
    }
};
}  // namespace

const ElementFormat& linkFormat() {
    static const LinkFormat format;
    return format;
}

}  // namespace xoj::xojfile
