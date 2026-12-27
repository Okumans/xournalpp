/*
 * Xournal++
 *
 * Helpers for the tables of the kinds: values out of a PropertyValue, and words for choices
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cmath>     // for isfinite, lround
#include <optional>  // for optional
#include <string>    // for string
#include <variant>   // for get_if

#include "model/LineStyle.h"      // for LineStyle
#include "model/TextAlignment.h"  // for TextAlignment

#include "ElementKind.h"  // for PropertyValue

namespace xoj::kinds {

/// A finite number, or nothing
inline std::optional<double> numberIn(const PropertyValue& value) {
    const double* d = std::get_if<double>(&value);
    return d && std::isfinite(*d) ? std::optional(*d) : std::nullopt;
}
inline std::optional<double> positiveIn(const PropertyValue& value) {
    const auto d = numberIn(value);
    return d && *d > 0 ? d : std::nullopt;
}

/// An opacity from 0 to 1 as 0 to 255, or nothing if it is none
inline std::optional<int> alphaIn(const PropertyValue& value) {
    const auto d = numberIn(value);
    return d && *d >= 0 && *d <= 1 ? std::optional(static_cast<int>(std::lround(*d * 255))) : std::nullopt;
}
inline double opacityOf(int alpha) { return alpha / 255.0; }

template <class T>
PropertyValue orNone(const std::optional<T>& value) {
    return value ? PropertyValue(*value) : PropertyValue(None{});
}

/// A color or None (an empty color). Nothing for any other value
inline std::optional<std::optional<Color>> colorOrNoneIn(const PropertyValue& value) {
    using ColorOrNone = std::optional<Color>;
    if (std::holds_alternative<None>(value)) {
        return std::make_optional<ColorOrNone>(std::nullopt);
    }
    if (const Color* c = std::get_if<Color>(&value)) {
        return std::make_optional<ColorOrNone>(*c);
    }
    return std::nullopt;
}

/// A line style which can be drawn, or null
inline const LineStyle* lineStyleIn(const PropertyValue& value) {
    const auto* style = std::get_if<LineStyle>(&value);
    return style && (!style->hasDashes() || LineStyle::canDraw(style->getDashes())) ? style : nullptr;
}

inline PropertyValue wordFor(TextAlignment alignment) {
    return std::string(TextAlignment::alignmentToString(alignment));
}
inline std::optional<TextAlignment::Value> alignmentIn(const PropertyValue& value) {
    const std::string* word = std::get_if<std::string>(&value);
    return word ? TextAlignment::fromString(*word) : std::nullopt;
}

}  // namespace xoj::kinds
