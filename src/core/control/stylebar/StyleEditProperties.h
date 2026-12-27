/*
 * Xournal++
 *
 * What a change of the style bar is in terms of the properties of an element (see model/kinds/ElementKind.h). The only
 * place which knows both.
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <string_view>  // for string_view
#include <utility>      // for pair
#include <vector>       // for vector

#include "model/kinds/ElementKind.h"  // for PropertyLookup, PropertyValue

#include "StyleBarModel.h"  // for StyleEdit, StyleApplyContext

class Element;
class PropertyUndoAction;

namespace xoj::stylebar {

/// Applies one change to one element after another
class StyleEditProperties {
public:
    StyleEditProperties(const StyleEdit& edit, const StyleApplyContext& ctx);

    /// Changes what the element has, and leaves out the rest. The caller has the lock
    void apply(Element& e, PropertyUndoAction& undo);

private:
    using Property = xoj::kinds::Property;
    using PropertyLookup = xoj::kinds::PropertyLookup;
    using PropertyValue = xoj::kinds::PropertyValue;

    void applyColor(Element& e, PropertyUndoAction& undo);
    void applyFill(Element& e, std::string_view tool, PropertyUndoAction& undo);
    void applyWidth(Element& e, std::string_view tool, PropertyUndoAction& undo);

    const StyleEdit& edit;
    const StyleApplyContext& ctx;
    PropertyLookup color, textColor, fill, fillOpacity, lineWidth, lineStyle, fontSize;
    /// The changes which are one value for each element
    std::vector<std::pair<PropertyLookup, PropertyValue>> before, after;
};

}  // namespace xoj::stylebar
