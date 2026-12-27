#include <algorithm>  // for find_if
#include <cmath>    // for abs, isfinite
#include <memory>   // for make_shared, make_unique
#include <string>   // for string
#include <utility>  // for move
#include <vector>   // for vector

#include "model/Stroke.h"      // for Stroke, StrokeTool
#include "util/StringUtils.h"  // for char_cast
#include "util/i18n.h"         // for _, N_

#include "BuiltInKinds.h"
#include "ElementKind.h"
#include "PropertyValues.h"

namespace xoj::kinds {

namespace {

const Stroke& stroke(const Element& e) { return static_cast<const Stroke&>(e); }
Stroke& stroke(Element& e) { return static_cast<Stroke&>(e); }

/// Of a new stroke: the medium pen
constexpr double DEFAULT_WIDTH = 1.41;

bool isWhiteout(const Element& e) { return stroke(e).getToolType() == StrokeTool::ERASER; }
bool isPenOrHighlighter(const Element& e) { return !isWhiteout(e); }
Offer notForWhiteout(const Element& e) { return isWhiteout(e) ? Offer::NO : Offer::YES; }

/// The pressures are scaled with the width: dividing them again would not give the same numbers
class WidthMemory final: public PropertyMemory {
public:
    explicit WidthMemory(const Stroke& s): width(s.getWidth()) {
        if (s.hasPressure()) {
            pressure.reserve(s.getPointCount());
            for (const Point& p: s.getPointVector()) {
                pressure.push_back(p.z);
            }
        }
    }
    void restore(Element& e) const override {
        if (!pressure.empty()) {
            stroke(e).setPressure(pressure);
        }
        stroke(e).setWidth(width);
    }
    bool equals(const PropertyMemory& other) const override {
        // The pressures only change with the width
        return width == static_cast<const WidthMemory&>(other).width;
    }

private:
    double width;
    std::vector<double> pressure;
};

/// A file may have any whole number here
class FillMemory final: public PropertyMemory {
public:
    explicit FillMemory(const Stroke& s): fill(s.getFill()) {}
    void restore(Element& e) const override { stroke(e).setFill(fill); }
    bool equals(const PropertyMemory& other) const override {
        return fill == static_cast<const FillMemory&>(other).fill;
    }

private:
    int fill;
};

bool setWidth(Element& e, const PropertyValue& value) {
    Stroke& s = stroke(e);
    const auto width = positiveIn(value);
    if (!width || s.getPointCount() < 2) {
        return false;
    }
    const double before = s.getWidth();
    if (std::abs(*width - before) > 1e-9) {
        s.setWidth(*width);
        s.scalePressure(*width / before);
    }
    return true;
}

bool setPoints(Element& e, const PropertyValue& value) {
    const auto* points = std::get_if<std::vector<Point>>(&value);
    if (!points || points->size() < 2) {
        return false;
    }
    const bool pressure = points->front().z != Point::NO_PRESSURE;
    for (const Point& p: *points) {
        // Either all points have a pressure or none
        if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z) ||
            (p.z != Point::NO_PRESSURE) != pressure) {
            return false;
        }
    }
    stroke(e).setPointVector(*points);
    return true;
}

constexpr Property PROPERTIES[] = {
        {.name = name::COLOR,
         .type = ValueType::COLOR,
         .get = [](const Element& e) -> PropertyValue { return e.getColor(); },
         .set =
                 [](Element& e, const PropertyValue& v) {
                     const Color* c = std::get_if<Color>(&v);
                     return c && (e.setColor(*c), true);
                 },
         .offer = [](const Element& e) { return isWhiteout(e) ? Offer::IGNORED : Offer::YES; },
         .undoText = N_("Change color")},
        {.name = name::LINE_WIDTH,
         .type = ValueType::NUMBER,
         .get = [](const Element& e) -> PropertyValue { return stroke(e).getWidth(); },
         .set = setWidth,
         .offer = notForWhiteout,
         .remember = [](const Element& e) -> PropertyMemoryPtr { return std::make_shared<WidthMemory>(stroke(e)); },
         .undoText = N_("Change stroke width")},
        {.name = name::LINE_STYLE,
         .type = ValueType::LINE_STYLE,
         .get = [](const Element& e) -> PropertyValue { return stroke(e).getLineStyle(); },
         .set =
                 [](Element& e, const PropertyValue& v) {
                     const auto* style = lineStyleIn(v);
                     return style && (stroke(e).setLineStyle(*style), true);
                 },
         .offer =
                 [](const Element& e) {
                     return isWhiteout(e)                          ? Offer::NO :
                            stroke(e).getToolType().hasLineStyle() ? Offer::YES :
                                                                     Offer::IGNORED;
                 },
         .undoText = N_("Change line style")},
        {.name = name::FILL_OPACITY,
         .type = ValueType::NUMBER,
         .get = [](const Element& e) -> PropertyValue {
             const int fill = stroke(e).getFill();
             return fill == -1 ? PropertyValue(None{}) : PropertyValue(opacityOf(fill));
         },
         .set =
                 [](Element& e, const PropertyValue& v) {
                     const auto alpha = std::holds_alternative<None>(v) ? std::optional(-1) : alphaIn(v);
                     return alpha && (stroke(e).setFill(*alpha), true);
                 },
         .applies = isPenOrHighlighter,
         .remember = [](const Element& e) -> PropertyMemoryPtr { return std::make_shared<FillMemory>(stroke(e)); },
         .undoText = N_("Change stroke fill")},
        {.name = name::TOOL,
         .type = ValueType::STRING,
         .get = [](const Element& e) -> PropertyValue {
             return std::string(char_cast(StrokeTool::NAMES.at(stroke(e).getToolType())));
         }},
        {.name = name::POINTS,
         .type = ValueType::POINTS,
         .get = [](const Element& e) -> PropertyValue { return stroke(e).getPointVector(); },
         .set = setPoints,
         .offer = [](const Element&) { return Offer::NO; },
         .undoText = N_("Edit stroke")},
};

class StrokeKind final: public ElementKind {
public:
    std::string_view id() const override { return "stroke"; }
    std::string undoText(UndoVerb verb) const override {
        switch (verb) {
            case UndoVerb::INSERT:
                return _("Draw stroke");
            case UndoVerb::PASTE:
                return _("Paste stroke");
            case UndoVerb::REMOVE:
                return _("Delete stroke");
        }
        return {};
    }
    std::span<const Property> properties() const override { return PROPERTIES; }
    ElementPtr make(Values& values, std::string& problem) const override {
        auto s = std::make_unique<Stroke>();
        s->setColor(Colors::black);
        s->setWidth(DEFAULT_WIDTH);
        if (const auto it = values.find(name::TOOL); it != values.end()) {
            const auto* word = std::get_if<std::string>(&it->second);
            const auto tool = std::ranges::find_if(
                    StrokeTool::NAMES, [&](const char8_t* name) { return word && *word == char_cast(name); });
            if (tool == StrokeTool::NAMES.end()) {
                problem = "\"tool\" of a new stroke must be \"pen\", \"highlighter\" or \"eraser\"";
                return nullptr;
            }
            s->setToolType(static_cast<StrokeTool::Value>(tool - StrokeTool::NAMES.begin()));
            values.erase(it);
        }
        const auto points = values.find(name::POINTS);
        if (points == values.end() || !setPoints(*s, points->second)) {
            problem = "a new stroke needs \"points\": two or more, all with a pressure or none";
            return nullptr;
        }
        values.erase(points);
        if (const auto it = values.find(name::LINE_WIDTH); it != values.end()) {
            // The pressures are given: a set() would scale them
            const auto width = positiveIn(it->second);
            if (!width) {
                problem = "this is no value for \"lineWidth\"";
                return nullptr;
            }
            s->setWidth(*width);
            values.erase(it);
        }
        return s;
    }
    std::string_view styleTool(const Element& e) const override {
        return char_cast(StrokeTool::NAMES.at(stroke(e).getToolType()));
    }
};

}  // namespace

const ElementKind& strokeKind() {
    static const StrokeKind kind;
    return kind;
}

}  // namespace xoj::kinds
