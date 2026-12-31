/*
 * Xournal++
 *
 * Text boxes
 *
 * @license GNU GPLv2 or later
 */

#include <memory>  // for make_unique

#include <glib.h>  // for g_warning

#include "control/xml/XmlTextNode.h"        // for XmlTextNode
#include "control/xojfile/ElementFormat.h"  // for ElementFormat
#include "control/xojfile/XmlAttrs.h"       // for xml_attrs
#include "control/xojfile/XmlTags.h"        // for xml_tags
#include "control/xojfile/XmlValues.h"      // for xml_values
#include "model/Text.h"                     // for Text

#include "BuiltInFormats.h"
#include "TagTransformation.h"

namespace xoj::xojfile {

namespace {
class TextFormat final: public ElementFormat {
public:
    std::string_view clipboardName() const override { return "Text"; }
    ElementPtr create() const override { return std::make_unique<Text>(); }
    void save(XmlNode& layer, const Element& e, SaveContext& context) const override {
        const auto& t = static_cast<const Text&>(e);
        if (t.getText().empty()) {
            g_warning("Trying to save an empty Text element. Discarding it!");
            return;
        }
        auto* text = new XmlTextNode(xoj::xml_tags::NAMES[xoj::xml_tags::Type::TEXT], t.getText());
        layer.addChild(text);
        writeReferencedId(*text, t.getId(), context);

        const XojFont& f = t.getFont();
        text->setAttrib(xoj::xml_attrs::FONT_STR, f.getName().c_str());
        // The scale is said in the size of the font, as file version 4 has it, for older versions. Not with a wrap
        // width or styles: those are measured in the unscaled size too, and lines of another size do not come out at
        // the same places. Such a text gets the matrix
        const bool homogeneous = isHomogeneousScaling(t);
        const bool sizeSaysIt = homogeneous && (nearEnough(t.getTransformation().xx, 1.) ||
                                                (t.getWrap() == Text::NO_WRAP && t.getStyleRuns().empty()));
        text->setAttrib(xoj::xml_attrs::SIZE_STR, sizeSaysIt ? t.getTransformation().xx * f.getSize() : f.getSize());
        // Versions which know no matrix ask for a place, or refuse the whole file. They show a turned, mirrored or
        // sheared text upright, at the corner of the box around it
        const auto box = t.getBoundingBox();
        const auto& origin = t.getTransformation().shift;
        text->setAttrib(xoj::xml_attrs::X_COORD_STR, homogeneous ? origin.x : box.x);
        text->setAttrib(xoj::xml_attrs::Y_COORD_STR, homogeneous ? origin.y : box.y);
        if (!sizeSaysIt) {
            text->setAttrib(xoj::xml_attrs::MATRIX_STR, matrixOf(t));
        }
        text->setAttrib(xoj::xml_attrs::COLOR_STR, colorString(t.getColor()).c_str());
        if (auto styles = stylesOf(t, context); !styles.empty()) {
            text->setAttrib(xoj::xml_attrs::STYLES_STR, styles);
        }
        if (auto w = t.getWrap(); w != Text::NO_WRAP) {
            text->setAttrib(xoj::xml_attrs::WRAP_STR, w);
        }
        if (auto al = t.getAlign(); al != TextAlignment::LEFT) {
            text->setAttrib(xoj::xml_attrs::ALIGN_STR, TextAlignment::NAMES[al]);
        }
        if (t.getJustify()) {
            text->setAttrib(xoj::xml_attrs::JUSTIFY_STR, xoj::xml_values::TRUE_STR);
        }
        context.writeAudio(*text, t);
    }
};
}  // namespace

const ElementFormat& textFormat() {
    static const TextFormat format;
    return format;
}

}  // namespace xoj::xojfile
