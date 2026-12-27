#include "StyleEditProperties.h"

#include <cstdint>   // for uint8_t
#include <optional>  // for optional
#include <string>    // for string

#include "model/Element.h"            // for Element
#include "undo/PropertyUndoAction.h"  // for PropertyUndoAction

namespace xoj::stylebar {

namespace name = xoj::kinds::name;
using xoj::kinds::None;
using xoj::kinds::Offer;

namespace {
xoj::kinds::PropertyValue colorOrNone(const std::optional<Color>& c) {
    return c ? xoj::kinds::PropertyValue(*c) : xoj::kinds::PropertyValue(None{});
}
}  // namespace

StyleEditProperties::StyleEditProperties(const StyleEdit& edit, const StyleApplyContext& ctx):
        edit(edit),
        ctx(ctx),
        color(name::COLOR),
        textColor(name::TEXT_COLOR),
        fill(name::FILL),
        fillOpacity(name::FILL_OPACITY),
        lineWidth(name::LINE_WIDTH),
        lineStyle(name::LINE_STYLE),
        fontSize(name::FONT_SIZE) {
    // Before the size of the font is shifted: a whole font has a size
    const auto add = [](auto& list, std::string_view name, const auto& field) {
        if (field) {
            list.emplace_back(PropertyLookup(name), PropertyValue(*field));
        }
    };
    const auto addWord = [](auto& list, std::string_view name, const auto& field) {
        if (field) {
            list.emplace_back(PropertyLookup(name), PropertyValue(std::string(toString(*field))));
        }
    };
    addWord(before, name::CORNERS, edit.corners);
    addWord(before, name::PATH_MODE, edit.pathMode);
    addWord(before, name::START_HEAD, edit.startHead);
    addWord(before, name::END_HEAD, edit.endHead);
    if (edit.opacity) {
        before.emplace_back(PropertyLookup(name::OPACITY), clampShapeOpacity(*edit.opacity));
    }
    add(before, name::TEXT_FONT, edit.font);
    add(before, name::FONT_FAMILY, edit.fontFamily);
    add(before, name::FONT_SIZE, edit.fontSize);

    add(after, name::BOLD, edit.bold);
    add(after, name::ITALIC, edit.italic);
    add(after, name::UNDERLINE, edit.underline);
    add(after, name::STRIKETHROUGH, edit.strikethrough);
    add(after, name::SUPERSCRIPT, edit.superscript);
    add(after, name::SUBSCRIPT, edit.subscript);
    if (edit.textHighlight) {
        after.emplace_back(PropertyLookup(name::TEXT_HIGHLIGHT), colorOrNone(*edit.textHighlight));
    }
    if (edit.textAlignment) {
        after.emplace_back(PropertyLookup(name::TEXT_ALIGNMENT),
                           std::string(TextAlignment::alignmentToString(*edit.textAlignment)));
    }
    add(after, name::JUSTIFY, edit.textJustify);
}

void StyleEditProperties::applyColor(Element& e, PropertyUndoAction& undo) {
    const Property* words = textColor.in(e);
    if (edit.color) {
        const Property* p = color.in(e);
        if (p && words && xoj::kinds::offerOf(*p, e) == Offer::NO) {
            // The color of a text is that of its words, unless the edit has another one for them
            if (!edit.textColor) {
                undo.set(e, *words, *edit.color);
            }
        } else if (p) {
            Color c = *edit.color;
            c.alpha = e.getColor().alpha;  // The highlighter keeps its transparency
            undo.set(e, *p, c);
        }
    }
    if (edit.textColor && words) {
        undo.set(e, *words, *edit.textColor);
    }
}

void StyleEditProperties::applyFill(Element& e, std::string_view tool, PropertyUndoAction& undo) {
    const Property* opacity = fillOpacity.in(e);
    if (const Property* p = fill.in(e)) {
        if (edit.fill) {
            undo.set(e, *p, colorOrNone(*edit.fill));
        }
        if (edit.fillAlpha && opacity) {
            undo.set(e, *opacity, *edit.fillAlpha / 255.0);
        }
        return;
    }
    // Without a color of its own it is turned on or off
    if (!opacity || !(edit.strokeFill || edit.strokeFillAlpha)) {
        return;
    }
    const bool wasOn = !std::holds_alternative<None>(opacity->get(e));
    if (!edit.strokeFill.value_or(wasOn)) {
        undo.set(e, *opacity, None{});
    } else if (edit.strokeFillAlpha) {
        undo.set(e, *opacity, *edit.strokeFillAlpha / 255.0);
    } else if (!wasOn) {
        undo.set(e, *opacity, (tool == "highlighter" ? ctx.highlighterFillAlpha : ctx.penFillAlpha) / 255.0);
    }
}

void StyleEditProperties::applyWidth(Element& e, std::string_view tool, PropertyUndoAction& undo) {
    const Property* p = lineWidth.in(e);
    if (!p || xoj::kinds::offerOf(*p, e) != Offer::YES) {
        return;
    }
    if (ctx.widths) {
        undo.set(e, *p, ctx.widths->of(tool));
    } else if (edit.width) {
        undo.set(e, *p, *edit.width);
    }
}

void StyleEditProperties::apply(Element& e, PropertyUndoAction& undo) {
    const auto& kind = xoj::kinds::kindOf(e);
    const std::string_view tool = kind.styleTool(e);
    applyColor(e, undo);
    applyWidth(e, tool, undo);
    applyFill(e, tool, undo);
    if (edit.lineStyle) {
        if (const Property* p = lineStyle.in(kind, e); p && xoj::kinds::offerOf(*p, e) == Offer::YES) {
            undo.set(e, *p, *edit.lineStyle);
        }
    }
    const auto setAll = [&](auto& list) {
        for (auto& [lookup, value]: list) {
            if (const Property* p = lookup.in(kind, e)) {
                undo.set(e, *p, value);
            }
        }
    };
    setAll(before);
    if (edit.fontSizeDelta) {
        if (const Property* p = fontSize.in(kind, e)) {
            undo.add(e, *p, *edit.fontSizeDelta);
        }
    }
    setAll(after);
}

}  // namespace xoj::stylebar
