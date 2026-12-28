/*
 * Xournal++
 *
 * Strokes of the pen, the highlighter and whiteout
 *
 * @license GNU GPLv2 or later
 */

#include <algorithm>  // for transform
#include <iterator>   // for back_inserter
#include <memory>     // for make_unique
#include <vector>     // for vector

#include <glib.h>  // for g_warning

#include "control/xml/XmlPointNode.h"       // for XmlPointNode
#include "control/xojfile/ElementFormat.h"  // for ElementFormat
#include "control/xojfile/XmlAttrs.h"       // for xml_attrs
#include "control/xojfile/XmlTags.h"        // for xml_tags
#include "model/Stroke.h"                   // for Stroke
#include "model/StrokeStyle.h"              // for StrokeStyle

#include "BuiltInFormats.h"

namespace xoj::xojfile {

namespace {
class StrokeFormat final: public ElementFormat {
public:
    std::string_view clipboardName() const override { return "Stroke"; }
    ElementPtr create() const override { return std::make_unique<Stroke>(); }
    void save(XmlNode& layer, const Element& e, SaveContext& context) const override {
        const auto& s = static_cast<const Stroke&>(e);
        auto* stroke = new XmlPointNode(xoj::xml_tags::NAMES[xoj::xml_tags::Type::STROKE]);
        layer.addChild(stroke);

        StrokeTool t = s.getToolType();
        if (t >= StrokeTool::NAMES.size()) {
            g_warning("Unknown StrokeTool::Value: %d", static_cast<unsigned int>(t));
            t = StrokeTool::PEN;
        }
        stroke->setAttrib(xoj::xml_attrs::TOOL_STR, StrokeTool::NAMES[t]);

        const unsigned char alpha = t == StrokeTool::HIGHLIGHTER ? 0x7f : 0xff;
        // Recording is only linked to the pen, but a file may give one to any stroke: an attachment is not dropped
        if (t == StrokeTool::PEN || s.getAudioAttachment()) {
            context.writeAudio(*stroke, s);
        }
        stroke->setAttrib(xoj::xml_attrs::COLOR_STR, colorString(s.getColor(), alpha).c_str());

        const auto& pts = s.getPointVector();
        stroke->setPoints(pts);
        if (s.hasPressure()) {
            std::vector<double> values;
            values.reserve(pts.size() + 1);
            values.emplace_back(s.getWidth());
            std::transform(pts.begin(), pts.end() - 1, std::back_inserter(values), [](const Point& p) { return p.z; });
            stroke->setAttrib(xoj::xml_attrs::WIDTH_STR, std::move(values));
        } else {
            stroke->setAttrib(xoj::xml_attrs::WIDTH_STR, s.getWidth());
        }

        if (context.file().strokeExtensions) {
            saveExtensions(*stroke, s);
        }
    }

private:
    static void saveExtensions(XmlPointNode& stroke, const Stroke& s) {
        if (s.getFill() != -1) {
            stroke.setAttrib(xoj::xml_attrs::FILL_STR, s.getFill());
        }
        StrokeCapStyle capStyle = s.getStrokeCapStyle();
        if (capStyle >= StrokeCapStyle::NAMES.size()) {
            g_warning("Unknown stroke cap type: %d", static_cast<int>(capStyle));
            capStyle = StrokeCapStyle::ROUND;
        }
        stroke.setAttrib(xoj::xml_attrs::CAPSTYLE_STR, StrokeCapStyle::NAMES[capStyle]);
        if (s.getLineStyle().hasDashes()) {
            stroke.setAttrib(xoj::xml_attrs::STYLE_STR, StrokeStyle::formatStyle(s.getLineStyle()));
        }
    }
};
}  // namespace

const ElementFormat& strokeFormat() {
    static const StrokeFormat format;
    return format;
}

}  // namespace xoj::xojfile
