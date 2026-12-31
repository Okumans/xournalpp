#include <algorithm>  // for min, clamp
#include <cstddef>    // for size_t
#include <memory>     // for make_shared, unique_ptr
#include <optional>   // for optional
#include <string>     // for string
#include <utility>    // for move
#include <vector>     // for vector

#include "model/Shape.h"             // for Shape
#include "model/ShapeLabelLayout.h"  // for sameLabel, MAX_LABEL_FONT_SIZE
#include "model/Text.h"              // for Text
#include "util/i18n.h"               // for _, N_

#include "BuiltInKinds.h"
#include "ElementKind.h"
#include "PropertyValues.h"
#include "WholeText.h"

namespace xoj::kinds {

namespace {

const Shape& shape(const Element& e) { return static_cast<const Shape&>(e); }
Shape& shape(Element& e) { return static_cast<Shape&>(e); }

bool isLinear(const Element& e) { return !shape(e).isClosed(); }
bool hasCorners(const Element& e) {
    const ShapeKind k = shape(e).getKind();
    return k == ShapeKind::Rectangle || k == ShapeKind::Diamond;
}
bool hasLabel(const Element& e) { return shape(e).getLabel() != nullptr; }
/// The label of a linear shape is always centered
bool hasAlignedLabel(const Element& e) { return hasLabel(e) && shape(e).isClosed(); }

constexpr const char* STYLE = N_("Change shape style");

template <class Change>
bool changeStyle(Element& e, Change change) {
    ShapeStyle style = shape(e).getStyle();
    if (!change(style)) {
        return false;
    }
    if (!(style == shape(e).getStyle())) {
        shape(e).setStyle(style);
    }
    return true;
}

/// A choice of a few words. `Parse` is one of the ...FromString functions
template <auto member, auto parse>
constexpr Property choice(std::string_view name, bool (*applies)(const Element&)) {
    return {.name = name,
            .type = ValueType::STRING,
            .get = [](const Element& e) -> PropertyValue { return std::string(toString(shape(e).getStyle().*member)); },
            .set =
                    [](Element& e, const PropertyValue& v) {
                        const auto* word = std::get_if<std::string>(&v);
                        const auto value = word ? parse(*word) : std::nullopt;
                        return value && changeStyle(e, [&](ShapeStyle& s) {
                                   s.*member = *value;
                                   return true;
                               });
                    },
            .applies = applies,
            .undoText = STYLE};
}

/// The box grows for its label, and does not shrink again by itself
class LabelMemory final: public PropertyMemory {
public:
    explicit LabelMemory(const Shape& s):
            label(s.getLabel() ? s.getLabel()->cloneText() : nullptr), geometry(s.getGeometry()) {}
    void restore(Element& e) const override {
        shape(e).setLabel(label ? label->cloneText() : nullptr);
        if (shape(e).isClosed()) {
            // setLabel() may grow the box
            shape(e).setGeometry(geometry);
        }
    }
    bool equals(const PropertyMemory& other) const override {
        const auto& o = static_cast<const LabelMemory&>(other);
        return xoj::shape::sameLabel(label.get(), o.label.get()) && geometry.frame == o.geometry.frame;
    }

private:
    std::unique_ptr<const Text> label;
    ShapeGeometry geometry;
};

/// Changes a copy, which goes back through setLabel(): that lays it out and grows the box
template <class Change>
bool changeLabel(Element& e, Change change) {
    auto label = shape(e).getLabel()->cloneText();
    if (!change(*label)) {
        return false;
    }
    // Only for a label which changes: setLabel() takes the height of the box as wanted
    if (!xoj::shape::sameLabel(shape(e).getLabel(), label.get())) {
        shape(e).setLabel(std::move(label));
    }
    return true;
}

constexpr Property ofLabel(std::string_view name, ValueType type, PropertyValue (*get)(const Element&),
                           bool (*set)(Element&, const PropertyValue&), const char* undoText = STYLE) {
    return {.name = name,
            .type = type,
            .get = get,
            .set = set,
            .applies = hasLabel,
            .remember = [](const Element& e) -> PropertyMemoryPtr { return std::make_shared<LabelMemory>(shape(e)); },
            .undoText = undoText};
}

bool setPoints(Element& e, const PropertyValue& value) {
    const auto* points = std::get_if<std::vector<Point>>(&value);
    if (!points || points->size() < 2) {
        return false;
    }
    std::vector<xoj::util::Point<double>> pts;
    pts.reserve(points->size());
    for (const Point& p: *points) {
        if (!p.hasPlace()) {
            return false;
        }
        pts.emplace_back(p.x, p.y);
    }
    shape(e).setPoints(std::move(pts));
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
         .undoText = STYLE},
        {.name = name::LINE_WIDTH,
         .type = ValueType::NUMBER,
         .get = [](const Element& e) -> PropertyValue { return shape(e).getStyle().width; },
         .set =
                 [](Element& e, const PropertyValue& v) {
                     const auto width = positiveIn(v);
                     return width && changeStyle(e, [&](ShapeStyle& s) {
                                s.width = *width;
                                return true;
                            });
                 },
         .undoText = STYLE},
        {.name = name::LINE_STYLE,
         .type = ValueType::LINE_STYLE,
         .get = [](const Element& e) -> PropertyValue { return shape(e).getStyle().lineStyle; },
         .set =
                 [](Element& e, const PropertyValue& v) {
                     const auto* style = lineStyleIn(v);
                     return style && changeStyle(e, [&](ShapeStyle& s) {
                                s.lineStyle = *style;
                                return true;
                            });
                 },
         .undoText = STYLE},
        {.name = name::FILL,
         .type = ValueType::COLOR,
         .get = [](const Element& e) { return orNone(shape(e).getStyle().fill); },
         .set =
                 [](Element& e, const PropertyValue& v) {
                     const auto fill = colorOrNoneIn(v);
                     return fill && changeStyle(e, [&](ShapeStyle& s) {
                                s.fill = *fill;
                                return true;
                            });
                 },
         // A line keeps a fill, which is not drawn
         .offer = [](const Element& e) { return isLinear(e) ? Offer::NO : Offer::YES; },
         .undoText = STYLE},
        {.name = name::FILL_OPACITY,
         .type = ValueType::NUMBER,
         .get = [](const Element& e) -> PropertyValue {
             const auto& fill = shape(e).getStyle().fill;
             return fill ? PropertyValue(opacityOf(fill->alpha)) : PropertyValue(None{});
         },
         .set =
                 [](Element& e, const PropertyValue& v) {
                     // Without a fill there is no color for one
                     const auto alpha = alphaIn(v);
                     return alpha && changeStyle(e, [&](ShapeStyle& s) {
                                if (s.fill) {
                                    s.fill->alpha = static_cast<uint8_t>(*alpha);
                                }
                                return s.fill.has_value();
                            });
                 },
         .offer = [](const Element&) { return Offer::NO; },
         .undoText = STYLE},
        {.name = name::OPACITY,
         .type = ValueType::NUMBER,
         .get = [](const Element& e) -> PropertyValue { return shape(e).getStyle().opacity; },
         .set =
                 [](Element& e, const PropertyValue& v) {
                     const auto opacity = numberIn(v);
                     return opacity && *opacity >= 0 && *opacity <= 1 && changeStyle(e, [&](ShapeStyle& s) {
                                s.opacity = *opacity;
                                return true;
                            });
                 },
         .undoText = STYLE},
        choice<&ShapeStyle::corners, shapeCornersFromString>(name::CORNERS, hasCorners),
        choice<&ShapeStyle::pathMode, pathModeFromString>(name::PATH_MODE, isLinear),
        choice<&ShapeStyle::startHead, arrowHeadFromString>(name::START_HEAD, isLinear),
        choice<&ShapeStyle::endHead, arrowHeadFromString>(name::END_HEAD, isLinear),
        {.name = name::SHAPE,
         .type = ValueType::STRING,
         .get = [](const Element& e) -> PropertyValue { return std::string(toString(shape(e).getKind())); }},
        {.name = name::POINTS,
         .type = ValueType::POINTS,
         .get = [](const Element& e) -> PropertyValue {
             std::vector<Point> points;
             for (const auto& p: shape(e).getPoints()) {
                 points.emplace_back(p.x, p.y);
             }
             return points;
         },
         .set = setPoints,
         .applies = isLinear,
         .offer = [](const Element&) { return Offer::NO; },
         .undoText = N_("Edit shape")},
        [] {
            Property p = ofLabel(
                    name::TEXT, ValueType::STRING,
                    [](const Element& e) -> PropertyValue { return shape(e).getLabel()->getText(); },
                    [](Element& e, const PropertyValue& v) {
                        return changeLabel(e, [&](Text& label) { return whole::setText(label, v); });
                    },
                    N_("Edit shape label"));
            p.offer = [](const Element&) { return Offer::NO; };
            return p;
        }(),
        // Both show in the style bar what the words without a look of their own have, even if there are others
        [] {
            Property p = ofLabel(
                    name::FONT_SIZE, ValueType::NUMBER,
                    [](const Element& e) { return whole::size(*shape(e).getLabel()); },
                    [](Element& e, const PropertyValue& v) {
                        const auto size = positiveIn(v);
                        return size && changeLabel(e, [&](Text& label) {
                                   return whole::setSize(label, std::min(*size, xoj::shape::MAX_LABEL_FONT_SIZE));
                               });
                    });
            p.shown = [](const Element& e) -> PropertyValue { return shape(e).getLabel()->getFontSize(); };
            return p;
        }(),
        [] {
            Property p = ofLabel(
                    name::TEXT_COLOR, ValueType::COLOR,
                    [](const Element& e) { return whole::color(*shape(e).getLabel()); },
                    [](Element& e, const PropertyValue& v) {
                        return changeLabel(e, [&](Text& label) { return whole::setColor(label, v); });
                    });
            p.shown = [](const Element& e) -> PropertyValue {
                Color c = shape(e).getLabel()->getColor();
                c.alpha = 0xff;
                return c;
            };
            return p;
        }(),
        [] {
            Property p = ofLabel(
                    name::TEXT_ALIGNMENT, ValueType::STRING,
                    [](const Element& e) { return wordFor(shape(e).getLabel()->getAlign()); },
                    [](Element& e, const PropertyValue& v) {
                        return changeLabel(e, [&](Text& label) { return whole::setAlignment(label, v); });
                    });
            p.applies = hasAlignedLabel;
            return p;
        }(),
};

class ShapeElementKind final: public ElementKind {
public:
    std::string_view id() const override { return "shape"; }
    std::string undoText(UndoVerb verb) const override {
        switch (verb) {
            case UndoVerb::INSERT:
                return _("Draw shape");
            case UndoVerb::PASTE:
                return _("Paste shape");
            case UndoVerb::REMOVE:
                return _("Delete shape");
        }
        return {};
    }
    std::span<const Property> properties() const override { return PROPERTIES; }
    std::optional<xoj::shape::BindTargetGeometry> bindTarget(const Element& e) const override {
        const Shape& s = shape(e);
        if (!s.isClosed() || s.getStyle().opacity <= 0.0 || s.getId() == 0) {
            return std::nullopt;
        }
        const auto outline = s.getOutline();
        if (outline->empty() || outline->front().pts.size() < 3) {
            return std::nullopt;
        }
        const auto& f = s.getFrame();
        return xoj::shape::BindTargetGeometry{s.getId(),     outline->front(), f.centre, s.getStyle().width,
                                              f.width * 0.5, f.height * 0.5,   f.angle};
    }
    std::string searchText(const Element& e) const override {
        return hasLabel(e) ? shape(e).getLabel()->getText() : "";
    }
    std::vector<XojPdfRectangle> findText(const Element& e, const std::string& search) const override {
        // The label is in the coordinates of the shape: its transformation is in the result, rotation included
        return hasLabel(e) ? shape(e).getLabel()->findText(search) : std::vector<XojPdfRectangle>();
    }
    Replaced replaceText(Element& e, const std::string& search, const std::string& replacement) const override {
        Replaced result;
        if (hasLabel(e)) {
            // Without words there is no label, and the shape stays
            changeLabel(e, [&](Text& label) { return (result.count = label.replaceWords(search, replacement)) > 0; });
        }
        return result;
    }
    ElementPtr make(Values& values, std::string& problem) const override {
        const auto word = values.find(name::SHAPE);
        const auto* text = word == values.end() ? nullptr : std::get_if<std::string>(&word->second);
        const auto kind = text ? shapeKindFromString(*text) : std::nullopt;
        if (!kind) {
            problem = "a new shape needs \"shape\": \"rectangle\", \"diamond\", \"ellipse\", \"line\" or \"arrow\"";
            return nullptr;
        }
        values.erase(word);
        ShapeStyle style;
        if (isClosedKind(*kind)) {
            double box[4] = {};
            const std::string_view names[4] = {"x", "y", "width", "height"};
            for (size_t i = 0; i < 4; ++i) {
                const auto it = values.find(names[i]);
                const auto number = it == values.end() ? std::nullopt : numberIn(it->second);
                if (!number || (i > 1 && *number <= 0)) {
                    problem = "a new " + std::string(toString(*kind)) +
                              " needs numbers for \"x\", \"y\", \"width\" and \"height\"";
                    return nullptr;
                }
                box[i] = *number;
                values.erase(it);
            }
            const auto [x, y, width, height] = box;
            return Shape::makeClosed(*kind, {{x + width / 2, y + height / 2}, width, height, 0}, Colors::black, style);
        }
        if (*kind == ShapeKind::Arrow) {
            style.endHead = ArrowHead::Arrow;
        }
        auto linear = Shape::makeLinear(*kind, {{0, 0}, {1, 1}}, Colors::black, style);
        const auto points = values.find(name::POINTS);
        if (points == values.end() || !setPoints(*linear, points->second)) {
            problem = "a new " + std::string(toString(*kind)) + " needs \"points\", two or more";
            return nullptr;
        }
        values.erase(points);
        return linear;
    }
    std::string_view styleTool(const Element&) const override { return "shape"; }
};

}  // namespace

const ElementKind& shapeKind() {
    static const ShapeElementKind kind;
    return kind;
}

}  // namespace xoj::kinds
