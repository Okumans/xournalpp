#include "SelectionStyleProvider.h"

#include <algorithm>   // for all_of, clamp
#include <cstdint>     // for uint64_t, uint8_t
#include <functional>  // for hash
#include <optional>    // for optional

#include "control/Control.h"              // for Control
#include "control/ToolEnums.h"            // for TOOL_PEN, TOOL_HIGHLIGHTER, TOOL_SHAPE, ToolSize
#include "control/ToolHandler.h"          // for ToolHandler
#include "control/UndoRedoController.h"   // for UndoRedoController
#include "control/tools/EditSelection.h"  // for EditSelection
#include "control/tools/TextEditor.h"     // for TextEditor
#include "gui/MainWindow.h"               // for MainWindow
#include "gui/XournalView.h"              // for XournalView
#include "model/Element.h"                // for Element, ELEMENT_SHAPE, ELEMENT_STROKE, ELEMENT_TEXT
#include "model/Shape.h"                  // for Shape
#include "model/Stroke.h"                 // for Stroke, StrokeTool
#include "model/TexImage.h"               // for TexImage
#include "model/Text.h"                   // for Text

namespace xoj::stylebar {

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

bool supportsColor(const Element* e) {
    const ElementType type = e->getType();
    return type == ELEMENT_SHAPE || type == ELEMENT_STROKE || type == ELEMENT_TEXT || type == ELEMENT_TEXIMAGE;
}

/// Uniform value of a text attribute across every segment of every selected text box
template <class Get>
auto uniformTextProp(const std::vector<const Text*>& texts, Get get)
        -> Mixed<std::decay_t<decltype(get(*texts.front(), texts.front()->getFont(), uint32_t{0}, Color{}))>> {
    using Value = std::decay_t<decltype(get(*texts.front(), texts.front()->getFont(), uint32_t{0}, Color{}))>;
    std::optional<Value> result;
    for (const Text* t: texts) {
        const auto& runs = t->getStyleRuns();
        const size_t textLen = t->getText().size();
        auto check = [&](const XojFont& font, uint32_t attrs, Color color) {
            color.alpha = 0xff;
            Value v = get(*t, font, attrs, color);
            if (!result) {
                result = std::move(v);
                return true;
            }
            return *result == v;
        };

        if (runs.empty() || textLen == 0) {
            if (!check(t->getFont(), 0, t->getColor())) {
                return std::nullopt;
            }
            continue;
        }

        size_t pos = 0;
        for (const auto& run: runs) {
            if (run.start > pos) {
                if (!check(t->getFont(), 0, t->getColor())) {
                    return std::nullopt;
                }
            }
            if (!check(run.font, run.attributes, run.color.value_or(t->getColor()))) {
                return std::nullopt;
            }
            pos = run.end;
        }
        if (pos < textLen) {
            if (!check(t->getFont(), 0, t->getColor())) {
                return std::nullopt;
            }
        }
    }
    return result;
}

}  // namespace

StyleBarState makeSelectionState(const std::vector<const Element*>& elements, const SelectionWidthTables& tables,
                                 bool labelEditorOpen, size_t targetKey) {
    if (elements.empty()) {
        return StyleBarState{};
    }

    std::vector<const Shape*> shapes;
    std::vector<const Stroke*> strokes;
    std::vector<const Stroke*> penStrokes;
    std::vector<const Stroke*> highlighterStrokes;
    std::vector<const Stroke*> drawnStrokes;
    std::vector<const Text*> texts;
    std::vector<const TexImage*> texImages;
    bool hasOther = false;
    bool allColorable = true;

    for (const Element* e: elements) {
        if (!supportsColor(e)) {
            allColorable = false;
        }
        switch (e->getType()) {
            case ELEMENT_SHAPE:
                shapes.push_back(static_cast<const Shape*>(e));
                break;
            case ELEMENT_STROKE: {
                const auto* stroke = static_cast<const Stroke*>(e);
                strokes.push_back(stroke);
                if (stroke->getToolType() == StrokeTool::PEN) {
                    penStrokes.push_back(stroke);
                    drawnStrokes.push_back(stroke);
                } else if (stroke->getToolType() == StrokeTool::HIGHLIGHTER) {
                    highlighterStrokes.push_back(stroke);
                    drawnStrokes.push_back(stroke);
                } else {
                    hasOther = true;
                }
                break;
            }
            case ELEMENT_TEXT:
                texts.push_back(static_cast<const Text*>(e));
                break;
            case ELEMENT_TEXIMAGE:
                texImages.push_back(static_cast<const TexImage*>(e));
                break;
            default:
                hasOther = true;
                break;
        }
    }

    const bool hasShapes = !shapes.empty();
    const bool hasStrokes = !strokes.empty();
    const bool hasPenStrokes = !penStrokes.empty();
    const bool hasHighlighterStrokes = !highlighterStrokes.empty();
    const bool hasText = !texts.empty();
    const bool hasTexImages = !texImages.empty();

    const bool shapesOnly = hasShapes && !hasStrokes && !hasText && !hasTexImages && !hasOther;
    const bool strokesOnly = hasStrokes && !hasShapes && !hasText && !hasTexImages && !hasOther;
    const bool textOnly = hasText && !hasShapes && !hasStrokes && !hasTexImages && !hasOther;
    const bool texImagesOnly = hasTexImages && !hasShapes && !hasStrokes && !hasText && !hasOther;
    const bool shapesAndStrokes =
            hasShapes && hasStrokes && !hasText && !hasTexImages && !hasOther && !drawnStrokes.empty();

    StyleBarState s;
    if (shapesOnly) {
        s = summarize(shapes);
        if (labelEditorOpen) {
            s.hasLabel = false;
        }
        s.showStroke = true;
        if (s.allClosed) {
            s.fillMode = FillMode::ShapeColor;
        }
        s.showWidth = true;
        s.showLineStyle = true;
        s.showOpacity = true;
        s.widthTable = tables.shape;
        if (s.width) {
            s.toolSize = matchToolSize(*s.width, tables.shape);
        }
        if (s.hasLabel) {
            s.showFont = true;
            s.showFontFamily = false;
            s.showTextStyle = false;
            s.showTextColor = true;
            s.showTextAlign = s.allClosed;
            s.showTextJustify = false;
        }
    } else if (strokesOnly) {
        if (!drawnStrokes.empty()) {
            s.showStroke = true;
            s.color = uniform(drawnStrokes, [](const Stroke* st) {
                Color c = st->getColor();
                c.alpha = 0xff;
                return c;
            });
            s.fillMode = FillMode::StrokeToggle;
            s.strokeFilled = uniform(drawnStrokes, [](const Stroke* st) { return st->getFill() != -1; });
            for (const Stroke* st: drawnStrokes) {
                if (st->getFill() != -1) {
                    s.strokeFillAlpha = static_cast<uint8_t>(std::clamp(st->getFill(), 0, 255));
                    break;
                }
            }
            s.showWidth = true;
            s.width = uniform(drawnStrokes, [](const Stroke* st) { return st->getWidth(); });
            if (hasPenStrokes && !hasHighlighterStrokes) {
                s.widthTable = tables.pen;
            } else if (hasHighlighterStrokes && !hasPenStrokes) {
                s.widthTable = tables.highlighter;
            }
            if (s.widthTable && s.width) {
                s.toolSize = matchToolSize(*s.width, *s.widthTable);
            }
            if (hasPenStrokes) {
                s.showLineStyle = true;
                s.lineStyle = uniform(penStrokes, [](const Stroke* st) { return st->getLineStyle(); });
            }
        }
    } else if (textOnly) {
        s.showFont = true;
        s.showFontFamily = true;
        s.showTextStyle = true;
        s.showTextColor = true;
        s.showTextAlign = true;
        s.showTextJustify = true;

        s.fontFamily = uniformTextProp(
                texts, [](const Text&, const XojFont& f, uint32_t, Color) { return Text::familyOf(f); });
        s.fontSize = uniformTextProp(texts, [](const Text&, const XojFont& f, uint32_t, Color) { return f.getSize(); });
        s.textBold =
                uniformTextProp(texts, [](const Text&, const XojFont& f, uint32_t, Color) { return Text::isBold(f); });
        s.textItalic = uniformTextProp(
                texts, [](const Text&, const XojFont& f, uint32_t, Color) { return Text::isItalic(f); });
        s.textUnderline = uniformTextProp(texts, [](const Text&, const XojFont&, uint32_t attrs, Color) {
            return (attrs & Text::UNDERLINE) != 0;
        });
        s.textStrikethrough = uniformTextProp(texts, [](const Text&, const XojFont&, uint32_t attrs, Color) {
            return (attrs & Text::STRIKETHROUGH) != 0;
        });
        s.textSuperscript = uniformTextProp(texts, [](const Text&, const XojFont&, uint32_t attrs, Color) {
            return (attrs & Text::SUPERSCRIPT) != 0;
        });
        s.textSubscript = uniformTextProp(texts, [](const Text&, const XojFont&, uint32_t attrs, Color) {
            return (attrs & Text::SUBSCRIPT) != 0;
        });
        s.textColor = uniformTextProp(texts, [](const Text&, const XojFont&, uint32_t, Color c) { return c; });
        s.textAlignment =
                uniform(texts, [](const Text* t) { return static_cast<TextAlignment::Value>(t->getAlign()); });
        s.textJustify = uniform(texts, [](const Text* t) { return t->getJustify(); });
    } else if (texImagesOnly) {
        s.showStroke = true;
        s.colorOnlyLabel = true;
        s.color = uniform(texImages, [](const TexImage* img) {
            Color c = img->getColor();
            c.alpha = 0xff;
            return c;
        });
    } else if (shapesAndStrokes) {
        s.showStroke = true;
        s.showWidth = true;
        if (!hasHighlighterStrokes) {
            s.showLineStyle = true;
        }

        // Uniform colour across all shapes + drawn strokes
        std::optional<Color> firstColor;
        bool colorSame = true;
        std::optional<double> firstWidth;
        bool widthSame = true;
        auto checkColor = [&](Color c) {
            c.alpha = 0xff;
            if (!firstColor) {
                firstColor = c;
            } else if (*firstColor != c) {
                colorSame = false;
            }
        };
        auto checkWidth = [&](double w) {
            if (!firstWidth) {
                firstWidth = w;
            } else if (std::abs(*firstWidth - w) > 1e-6) {
                widthSame = false;
            }
        };
        for (const Shape* sh: shapes) {
            checkColor(sh->getColor());
            checkWidth(sh->getStyle().width);
        }
        for (const Stroke* st: drawnStrokes) {
            checkColor(st->getColor());
            checkWidth(st->getWidth());
        }
        if (colorSame) {
            s.color = firstColor;
        }
        if (widthSame) {
            s.width = firstWidth;
        }
        if (s.showLineStyle) {
            std::optional<LineStyle> firstStyle;
            bool styleSame = true;
            auto checkStyle = [&](const LineStyle& ls) {
                if (!firstStyle) {
                    firstStyle = ls;
                } else if (!(*firstStyle == ls)) {
                    styleSame = false;
                }
            };
            for (const Shape* sh: shapes) {
                checkStyle(sh->getStyle().lineStyle);
            }
            for (const Stroke* st: penStrokes) {
                checkStyle(st->getLineStyle());
            }
            if (styleSame) {
                s.lineStyle = firstStyle;
            }
        }
    } else {
        if (allColorable) {
            s.showStroke = true;
            s.color = uniform(elements, [](const Element* e) {
                Color c = e->getColor();
                c.alpha = 0xff;
                return c;
            });
        }
    }

    s.kind = ContextKind::Selection;
    s.targetKey = targetKey;
    s.count = elements.size();
    s.shapeCount = shapes.size();
    s.hasShapes = hasShapes;
    s.hasStrokes = hasStrokes;
    s.hasPenStrokes = hasPenStrokes;
    s.hasHighlighterStrokes = hasHighlighterStrokes;
    s.hasText = hasText;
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
    return makeSelectionState(elements, widthTablesOf(control->getToolHandler()), isLabelEditorOpen(control),
                              targetKeyOf(selection));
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
    const ToolHandler* tools = control->getToolHandler();
    StyleApplyContext ctx;
    if (tools) {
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

    const bool hasTexImage =
            allowed.color && std::any_of(selection->getElementsView().begin(), selection->getElementsView().end(),
                                         [](const Element* e) { return e->getType() == ELEMENT_TEXIMAGE; });

    if (selection->applyStyleEdit(allowed, ctx)) {
        // Shapes or text boxes may have grown: rebuild the selection so its frame contains them
        UndoRedoController::reselect(control);
        selection = currentSelection(control);
    }

    if (hasTexImage && selection && allowed.color) {
        control->recolorSelectedTexImages(*allowed.color);
    }
}

}  // namespace xoj::stylebar
