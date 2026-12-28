/*
 * Xournal++
 *
 * Shapes: rectangles, ellipses, diamonds, lines and arrows
 *
 * @license GNU GPLv2 or later
 */

#include <cinttypes>  // for PRIx64
#include <cstdint>    // for uint64_t
#include <cstdio>     // for snprintf
#include <memory>     // for make_unique
#include <string>     // for string
#include <tuple>      // for tuple
#include <vector>     // for vector

#include <glib.h>  // for g_ascii_dtostr, g_ascii_formatd

#include "control/xml/XmlNode.h"            // for XmlNode
#include "control/xml/XmlPointNode.h"       // for XmlPointNode
#include "control/xml/XmlTextNode.h"        // for XmlTextNode
#include "control/xojfile/ElementFormat.h"  // for ElementFormat
#include "control/xojfile/XmlAttrs.h"       // for xml_attrs
#include "control/xojfile/XmlTags.h"        // for xml_tags
#include "model/Shape.h"                    // for Shape
#include "model/ShapeBinding.h"             // for ShapeBinding
#include "model/ShapeFlatten.h"             // for flattenToElements
#include "model/StrokeStyle.h"              // for StrokeStyle
#include "model/Text.h"                     // for Text

#include "BuiltInFormats.h"

namespace xoj::xojfile {

namespace {
class ShapeFormat final: public ElementFormat {
public:
    std::string_view clipboardName() const override { return "Shape"; }
    ElementPtr create() const override { return std::make_unique<Shape>(); }
    void save(XmlNode& layer, const Element& e, SaveContext& context) const override {
        const auto& s = static_cast<const Shape&>(e);
        if (context.file().shapes) {
            saveShape(layer, s, context);
        } else {
            saveAsStrokes(layer, s, context);
        }
    }

private:
    /// For files which know no shapes
    static void saveAsStrokes(XmlNode& layer, const Shape& s, SaveContext& context) {
        for (const auto& part: xoj::shape::flattenToElements(s)) {
            const size_t first = layer.getChildren().size();
            context.savePart(layer, *part);
            // The label of the shape has data of its own (the strokes have none)
            if (layer.getChildren().size() > first) {
                context.writeExtras(*layer.getChildren()[first], part->getExtras());
            }
        }
    }

    static void saveShape(XmlNode& layer, const Shape& s, SaveContext& context) {
        namespace attrs = xoj::xml_attrs;
        namespace tags = xoj::xml_tags;
        const auto& style = s.getStyle();

        auto* node = new XmlNode(tags::NAMES[tags::Type::SHAPE]);
        layer.addChild(node);
        if (!s.isClosed()) {
            auto* pointNode = new XmlPointNode(tags::NAMES[tags::Type::POINTS]);
            std::vector<Point> pts;
            pts.reserve(s.getPoints().size());
            for (const auto& p: s.getPoints()) {
                pts.emplace_back(p.x, p.y);
            }
            pointNode->setPoints(std::move(pts));
            node->addChild(pointNode);
        }
        // The label always comes after the points. Its position is not stored: it follows from the geometry
        if (const Text* label = s.getLabel(); label && !label->getText().empty()) {
            auto* labelNode = new XmlTextNode(tags::NAMES[tags::Type::LABEL], label->getText());
            node->addChild(labelNode);
            const XojFont& f = label->getFont();
            labelNode->setAttrib(attrs::FONT_STR, f.getName().c_str());
            labelNode->setAttrib(attrs::SIZE_STR, f.getSize());
            labelNode->setAttrib(attrs::COLOR_STR, colorString(label->getColor()).c_str());
            if (auto styles = stylesOf(*label, context); !styles.empty()) {
                labelNode->setAttrib(attrs::STYLES_STR, styles);
            }
            // Centred is the default of a label
            if (auto al = label->getAlign(); al != TextAlignment::CENTER) {
                labelNode->setAttrib(attrs::ALIGN_STR, TextAlignment::NAMES[al]);
            }
            context.writeExtras(*labelNode, label->getExtras());
        }

        char idStr[17];
        std::snprintf(idStr, sizeof(idStr), "%016" PRIx64, static_cast<uint64_t>(s.getId()));
        node->setAttrib(attrs::ID_STR, idStr);
        node->setAttrib(attrs::KIND_STR, std::string(toString(s.getKind())));
        node->setAttrib(attrs::COLOR_STR, colorString(s.getColor(), s.getColor().alpha));
        node->setAttrib(attrs::WIDTH_STR, style.width);
        if (style.lineStyle.hasDashes()) {
            node->setAttrib(attrs::STYLE_STR, StrokeStyle::formatStyle(style.lineStyle));
        }

        if (s.isClosed()) {
            if (style.fill) {
                node->setAttrib(attrs::FILL_STR, colorString(*style.fill, style.fill->alpha));
            }
            node->setAttrib(attrs::CORNERS_STR, std::string(toString(style.corners)));
            const auto& f = s.getFrame();
            node->setAttrib(attrs::X_COORD_STR, f.centre.x);
            node->setAttrib(attrs::Y_COORD_STR, f.centre.y);
            node->setAttrib(attrs::W_STR, f.width);
            node->setAttrib(attrs::H_STR, f.height);
            node->setAttrib(attrs::ANGLE_STR, f.angle);
        } else {
            node->setAttrib(attrs::PATH_STR, std::string(toString(style.pathMode)));
            node->setAttrib(attrs::HEADS_STR,
                            std::string(toString(style.startHead)) + " " + std::string(toString(style.endHead)));
            saveBindings(*node, s, context);
        }
        if (style.opacity < 1.0) {
            char opacityStr[G_ASCII_DTOSTR_BUF_SIZE];
            g_ascii_formatd(opacityStr, sizeof(opacityStr), "%.3g", style.opacity);
            node->setAttrib(attrs::OPACITY_STR, opacityStr);
        }
        context.writeAudio(*node, s);
    }

    /// Only a binding to a shape of this layer is written: one to a target that is gone (dormant) is not
    static void saveBindings(XmlNode& node, const Shape& s, const SaveContext& context) {
        namespace attrs = xoj::xml_attrs;
        for (const auto& [end, name, anchorName]:
             {std::tuple{ShapeEnd::Start, attrs::START_STR, attrs::START_ANCHOR_STR},
              std::tuple{ShapeEnd::End, attrs::END_STR, attrs::END_ANCHOR_STR}}) {
            const ShapeBinding& binding = s.getBinding(end);
            if (binding.target != 0 && context.isBindTarget(binding.target)) {
                char targetStr[17];
                std::snprintf(targetStr, sizeof(targetStr), "%016" PRIx64, static_cast<uint64_t>(binding.target));
                node.setAttrib(name, targetStr);
                if (binding.anchor) {
                    char uBuf[G_ASCII_DTOSTR_BUF_SIZE];
                    char vBuf[G_ASCII_DTOSTR_BUF_SIZE];
                    g_ascii_dtostr(uBuf, sizeof(uBuf), binding.anchor->x);
                    g_ascii_dtostr(vBuf, sizeof(vBuf), binding.anchor->y);
                    node.setAttrib(anchorName, std::string(uBuf) + "," + vBuf);
                }
            }
        }
    }
};
}  // namespace

const ElementFormat& shapeFormat() {
    static const ShapeFormat format;
    return format;
}

}  // namespace xoj::xojfile
