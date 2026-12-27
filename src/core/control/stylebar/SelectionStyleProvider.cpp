#include "SelectionStyleProvider.h"

#include <algorithm>   // for all_of, clamp
#include <cmath>       // for abs, lround
#include <cstdint>     // for uint64_t, uint8_t
#include <functional>  // for hash
#include <optional>    // for optional
#include <string>      // for string
#include <utility>     // for move
#include <variant>     // for get_if

#include "control/Control.h"                    // for Control
#include "control/ToolEnums.h"                  // for TOOL_PEN, TOOL_HIGHLIGHTER, TOOL_SHAPE, ToolSize
#include "control/ToolHandler.h"                // for ToolHandler
#include "control/UndoRedoController.h"         // for UndoRedoController
#include "control/tools/EditSelection.h"        // for EditSelection
#include "control/tools/TextEditor.h"           // for TextEditor
#include "control/toolstyle/StyleController.h"  // for StyleController
#include "gui/MainWindow.h"                     // for MainWindow
#include "gui/XournalView.h"                    // for XournalView
#include "model/Element.h"                      // for Element
#include "model/ShapeTypes.h"                   // for shapeCornersFromString, ...
#include "model/TextAlignment.h"                // for TextAlignment
#include "model/kinds/ElementKind.h"            // for PropertyLookup, kindOf

namespace xoj::stylebar {

namespace name = xoj::kinds::name;
using xoj::kinds::Change;
using xoj::kinds::Offer;
using xoj::kinds::Property;
using xoj::kinds::PropertyValue;

namespace {

EditSelection* currentSelection(Control* control) {
    MainWindow* win = control ? control->getWindow() : nullptr;
    XournalView* view = win ? win->getXournal() : nullptr;
    return view ? view->getSelection() : nullptr;
}

bool isLabelEditorOpen(Control* control) {
    const TextEditor* editor = control ? control->getTextEditor() : nullptr;
    return editor && editor->getLabelShape() != nullptr;
}

/// Order-independent: rebuilding the selection around the same elements gives the same key
size_t targetKeyOf(const EditSelection* selection) {
    size_t key = 0;
    if (selection) {
        for (const Element* e: selection->getElementsView()) {
            uint64_t h = std::hash<const Element*>{}(e);
            h ^= h >> 33;
            h *= 0xff51afd7ed558ccdULL;
            h ^= h >> 33;
            key += static_cast<size_t>(h);
        }
    }
    return key == 0 ? 1 : key;
}

std::array<double, Tool::toolSizes> thicknessTableOf(const ToolHandler* tools, ToolType type) {
    std::array<double, Tool::toolSizes> table{};
    if (!tools) {
        return table;
    }
    if (const Tool& tool = tools->getTool(type); tool.hasCapability(TOOL_CAP_SIZE)) {
        for (int i = 0; i < Tool::toolSizes; ++i) {
            table[static_cast<size_t>(i)] = tool.getThickness(static_cast<ToolSize>(i));
        }
    }
    return table;
}

SelectionWidthTables widthTablesOf(const ToolHandler* tools) {
    SelectionWidthTables tables;
    tables.pen = thicknessTableOf(tools, TOOL_PEN);
    tables.highlighter = thicknessTableOf(tools, TOOL_HIGHLIGHTER);
    tables.shape = thicknessTableOf(tools, TOOL_SHAPE);
    return tables;
}

/// What all elements say of one property. The elements which are left out (Offer::IGNORED) do not count
struct Common {
    /// The bar has a control for it: every other element offers it, and there is one
    bool offered = false;
    /// Nothing if they differ
    std::optional<PropertyValue> value;

    template <class T>
    Mixed<T> as() const {
        const T* v = value ? std::get_if<T>(&*value) : nullptr;
        return v ? Mixed<T>(*v) : std::nullopt;
    }
    /// Outer nullopt = they differ, inner nullopt = none
    template <class T>
    Mixed<std::optional<T>> asOptional() const {
        if (value && std::holds_alternative<xoj::kinds::None>(*value)) {
            return std::optional<T>();
        }
        const auto v = as<T>();
        return v ? Mixed<std::optional<T>>(*v) : std::nullopt;
    }
    /// One of a few words
    template <class Parse>
    auto word(Parse parse) const -> decltype(parse(std::string_view())) {
        const auto v = as<std::string>();
        return v ? parse(*v) : std::nullopt;
    }
};

using Elements = std::vector<const Element*>;

/// @param offer what an element says of the control (it has the property)
/// @param read the value to compare
template <class OfferOf, class Read>
Common common(const Elements& elements, std::string_view name, OfferOf offer, Read read) {
    Common result;
    bool differs = false;
    xoj::kinds::PropertyLookup lookup(name);
    for (const Element* e: elements) {
        const Property* p = lookup.in(*e);
        const Offer o = p ? offer(*p, *e) : Offer::NO;
        if (o == Offer::NO) {
            return {};
        }
        if (o == Offer::IGNORED) {
            continue;
        }
        result.offered = true;
        if (differs) {
            continue;
        }
        PropertyValue value = read(*p, *e);
        // The words of one text may differ already
        if (std::holds_alternative<xoj::kinds::Mixed>(value) || (result.value && !(*result.value == value))) {
            differs = true;
        } else if (!result.value) {
            result.value = std::move(value);
        }
    }
    if (differs) {
        result.value.reset();
    }
    return result;
}

PropertyValue valueOf(const Property& p, const Element& e) { return p.get(e); }

PropertyValue opaqueColorOf(const Property& p, const Element& e) {
    PropertyValue value = p.get(e);
    if (auto* c = std::get_if<Color>(&value)) {
        c->alpha = 0xff;
    }
    return value;
}

Common common(const Elements& elements, std::string_view name) {
    return common(elements, name, xoj::kinds::offerOf, valueOf);
}

/// Elements of different kinds: only what each of them has. Nobody is left out
void showMixture(StyleBarState& s, const Elements& elements) {
    const auto color = common(
            elements, name::COLOR,
            [](const Property& p, const Element&) { return p.change == Change::NO ? Offer::NO : Offer::YES; },
            opaqueColorOf);
    s.showStroke = color.offered;
    s.color = color.as<Color>();

    const auto offeredByAll = [](const Property& p, const Element& e) {
        return xoj::kinds::offerOf(p, e) == Offer::YES ? Offer::YES : Offer::NO;
    };
    std::optional<double> first;
    const auto width = common(elements, name::LINE_WIDTH, offeredByAll, [&](const Property& p, const Element& e) {
        // Each kind computes its width in another way: a rounding error is no difference
        PropertyValue value = p.get(e);
        const double w = std::get<double>(value);
        if (!first) {
            first = w;
        }
        return std::abs(*first - w) > 1e-6 ? value : PropertyValue(*first);
    });
    s.showWidth = width.offered;
    s.width = width.as<double>();

    const auto lineStyle = common(elements, name::LINE_STYLE, offeredByAll, valueOf);
    s.showLineStyle = lineStyle.offered;
    s.lineStyle = lineStyle.as<LineStyle>();
}

void showFill(StyleBarState& s, const Elements& elements) {
    if (const auto fill = common(elements, name::FILL); fill.offered) {
        s.fillMode = FillMode::ShapeColor;
        s.fill = fill.asOptional<Color>();
        return;
    }
    // Without a color of its own: on or off, and the opacity of the first one which is on
    const auto filled =
            common(elements, name::FILL_OPACITY, xoj::kinds::offerOf, [&](const Property& p, const Element& e) {
                const PropertyValue value = p.get(e);
                const double* opacity = std::get_if<double>(&value);
                return PropertyValue(opacity != nullptr);
            });
    if (!filled.offered) {
        return;
    }
    s.fillMode = FillMode::StrokeToggle;
    s.strokeFilled = filled.as<bool>();
    xoj::kinds::PropertyLookup lookup(name::FILL_OPACITY);
    for (const Element* e: elements) {
        const Property* p = lookup.in(*e);
        const PropertyValue value = p ? p->get(*e) : PropertyValue();
        if (const double* opacity = std::get_if<double>(&value)) {
            s.strokeFillAlpha = static_cast<uint8_t>(std::clamp<long>(std::lround(*opacity * 255), 0, 255));
            break;
        }
    }
}

/// The sizes of the tool whose settings the elements take, if it is the same one
std::optional<std::array<double, Tool::toolSizes>> commonWidthTable(const Elements& elements,
                                                                    const SelectionWidthTables& tables) {
    std::optional<std::string_view> tool;
    xoj::kinds::PropertyLookup lookup(name::LINE_WIDTH);
    for (const Element* e: elements) {
        const auto& kind = xoj::kinds::kindOf(*e);
        const Property* p = lookup.in(kind, *e);
        if (!p || xoj::kinds::offerOf(*p, *e) != Offer::YES) {
            continue;
        }
        if (const auto t = kind.styleTool(*e); !tool) {
            tool = t;
        } else if (*tool != t) {
            return std::nullopt;
        }
    }
    return tool ? tables.find(*tool) : std::nullopt;
}

void showOneKind(StyleBarState& s, const Elements& elements, const SelectionWidthTables& tables, bool labelEditorOpen) {
    // Also of whiteout alone
    const auto notRefused = [](const Property& p, const Element& e) {
        return xoj::kinds::offerOf(p, e) == Offer::NO ? Offer::NO : Offer::YES;
    };
    const auto color = common(elements, name::COLOR, notRefused, opaqueColorOf);
    s.showStroke = color.offered;
    s.color = color.as<Color>();
    showFill(s, elements);

    const auto width = common(elements, name::LINE_WIDTH);
    s.showWidth = width.offered;
    s.width = width.as<double>();
    // Nothing with a line, whose color it would be
    s.colorOnlyLabel = s.showStroke && !xoj::kinds::kindOf(*elements.front()).find(name::LINE_WIDTH);
    if (s.showWidth) {
        s.widthTable = commonWidthTable(elements, tables);
        if (s.widthTable && s.width) {
            s.toolSize = matchToolSize(*s.width, *s.widthTable);
        }
    }
    const auto lineStyle = common(elements, name::LINE_STYLE);
    s.showLineStyle = lineStyle.offered;
    s.lineStyle = lineStyle.as<LineStyle>();

    const auto corners = common(elements, name::CORNERS);
    s.allCornered = corners.offered;
    s.corners = corners.word(shapeCornersFromString);
    const auto path = common(elements, name::PATH_MODE);
    s.allLinear = path.offered;
    s.pathMode = path.word(pathModeFromString);
    const auto startHead = common(elements, name::START_HEAD);
    const auto endHead = common(elements, name::END_HEAD);
    s.showHeads = startHead.offered && endHead.offered;
    s.startHead = startHead.word(arrowHeadFromString);
    s.endHead = endHead.word(arrowHeadFromString);
    s.allClosed = s.fillMode == FillMode::ShapeColor;
    const auto opacity = common(elements, name::OPACITY);
    s.showOpacity = opacity.offered;
    s.opacity = opacity.as<double>();

    const auto family = common(elements, name::FONT_FAMILY);
    s.showFontFamily = family.offered;
    s.fontFamily = family.as<std::string>();
    const auto size = common(elements, name::FONT_SIZE);
    // Words, but no font to choose: the label of a shape
    s.hasLabel = size.offered && !family.offered;
    if (s.hasLabel && labelEditorOpen) {
        // The editor has the label now
        s.hasLabel = false;
        return;
    }
    s.showFont = size.offered;
    s.fontSize = size.as<double>();
    const auto show = [&](std::string_view name, Mixed<bool>& value) {
        const auto c = common(elements, name);
        value = c.as<bool>();
        return c.offered;
    };
    s.showTextStyle = show(name::BOLD, s.textBold);
    show(name::ITALIC, s.textItalic);
    show(name::UNDERLINE, s.textUnderline);
    show(name::STRIKETHROUGH, s.textStrikethrough);
    show(name::SUPERSCRIPT, s.textSuperscript);
    show(name::SUBSCRIPT, s.textSubscript);
    const auto textColor = common(elements, name::TEXT_COLOR);
    s.showTextColor = textColor.offered;
    s.textColor = textColor.as<Color>();
    const auto highlight = common(elements, name::TEXT_HIGHLIGHT);
    s.showTextHighlight = highlight.offered;
    s.textHighlight = highlight.asOptional<Color>();
    const auto alignment = common(elements, name::TEXT_ALIGNMENT);
    s.showTextAlign = alignment.offered;
    s.textAlignment = alignment.word(TextAlignment::fromString);
    s.showTextJustify = show(name::JUSTIFY, s.textJustify);
}

}  // namespace

auto SelectionWidthTables::find(std::string_view tool) const -> std::optional<std::array<double, Tool::toolSizes>> {
    return tool == "pen"         ? std::optional(this->pen) :
           tool == "highlighter" ? std::optional(this->highlighter) :
           tool == "shape"       ? std::optional(this->shape) :
                                   std::nullopt;
}

StyleBarState makeSelectionState(const std::vector<const Element*>& elements, const SelectionWidthTables& tables,
                                 bool labelEditorOpen, size_t targetKey) {
    StyleBarState s;
    if (elements.empty()) {
        return s;
    }
    const auto& kind = xoj::kinds::kindOf(*elements.front());
    if (std::ranges::all_of(elements, [&](const Element* e) { return &xoj::kinds::kindOf(*e) == &kind; })) {
        showOneKind(s, elements, tables, labelEditorOpen);
    } else {
        showMixture(s, elements);
    }
    s.kind = ContextKind::Selection;
    s.targetKey = targetKey;
    s.count = elements.size();
    s.labelEditorOpen = labelEditorOpen;
    s.canLink = true;
    s.link = xoj::commonLink(elements);
    s.canOrder = true;
    finalizeGroups(s);
    return s;
}

SelectionStyleProvider::SelectionStyleProvider(Control* control): control(control) {}

bool SelectionStyleProvider::isActive() const {
    const EditSelection* selection = currentSelection(control);
    if (!selection) {
        return false;
    }
    const auto view = selection->getElementsView();
    return view.begin() != view.end();
}

StyleBarState SelectionStyleProvider::state() const {
    const EditSelection* selection = currentSelection(control);
    if (!selection) {
        return StyleBarState{};
    }
    std::vector<const Element*> elements;
    for (const Element* e: selection->getElementsView()) {
        elements.push_back(e);
    }
    auto s = makeSelectionState(elements, widthTablesOf(control->getToolHandler()), isLabelEditorOpen(control),
                                targetKeyOf(selection));
    s.lastTextHighlight = control->getToolHandler()->getTextHighlightColor();
    return s;
}

void SelectionStyleProvider::apply(const StyleEdit& edit) {
    EditSelection* selection = currentSelection(control);
    if (!selection) {
        return;
    }

    if (edit.order) {
        control->reorderSelection(static_cast<EditSelection::OrderChange>(*edit.order));
    }

    const StyleEdit allowed = allowedSelectionEdit(edit, isLabelEditorOpen(control));
    ToolHandler* tools = control->getToolHandler();
    StyleApplyContext ctx;
    if (tools) {
        if (allowed.textHighlight && *allowed.textHighlight) {
            tools->setTextHighlightColor(**allowed.textHighlight);
        }
        ctx.penFillAlpha = static_cast<uint8_t>(std::clamp(tools->getPenFill(), 0, 255));
        ctx.highlighterFillAlpha = static_cast<uint8_t>(std::clamp(tools->getHighlighterFill(), 0, 255));
        if (allowed.toolSize) {
            const ToolSize sz = *allowed.toolSize;
            ctx.widths = StyleApplyContext::KindWidths{
                    tools->getTool(TOOL_PEN).getThickness(sz),
                    tools->getTool(TOOL_HIGHLIGHTER).getThickness(sz),
                    tools->getTool(TOOL_SHAPE).getThickness(sz),
            };
        }
    }

    if (selection->applyStyleEdit(allowed, ctx)) {
        // Shapes or text boxes may have grown: rebuild the selection so its frame contains them
        UndoRedoController::reselect(control);
        selection = currentSelection(control);
    }

    if (selection && allowed.color) {
        control->getStyleController().recolorSelectedTexImages(*allowed.color);
    }
}

}  // namespace xoj::stylebar
