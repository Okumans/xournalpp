#include "StyleController.h"

#include <cstdint>  // for uint32_t
#include <utility>  // for move
#include <vector>   // for vector

#include "control/settings/Settings.h"    // for Settings
#include "control/tools/EditSelection.h"  // for EditSelection
#include "control/tools/TextEditor.h"     // for TextEditor
#include "model/Element.h"                // for Element
#include "model/Font.h"                   // for XojFont
#include "model/LineStyle.h"              // for LineStyle
#include "model/Shape.h"                  // for Shape
#include "model/Stroke.h"                 // for Stroke
#include "model/StrokeStyle.h"            // for StrokeStyle
#include "model/TexImage.h"               // for TexImage
#include "model/Text.h"                   // for Text
#include "undo/UndoAction.h"              // for UndoActionPtr
#include "undo/UndoRedoHandler.h"         // for UndoRedoHandler
#include "util/Stacktrace.h"              // for Stacktrace

#include "ToolUi.h"  // for ToolUi

using std::string;

StyleController::StyleController(ToolHandler& tools, Settings& settings, UndoRedoHandler& undoRedo, ToolUi& ui,
                                 std::function<void(ToolType)> selectTool):
        toolHandler(tools), settings(settings), undoRedo(undoRedo), ui(ui), selectTool(std::move(selectTool)) {}

void StyleController::setOpacity(int alpha, OpacityFeature feature) {
    switch (feature) {
        case OPACITY_FILL_PEN:
            toolHandler.setPenFill(alpha);
            break;
        case OPACITY_FILL_HIGHLIGHTER:
            toolHandler.setHighlighterFill(alpha);
            break;
        case OPACITY_SELECT_PDF_TEXT_MARKER:
            toolHandler.setSelectPDFTextMarkerOpacity(alpha);
            break;
        case OPACITY_FILL_SHAPE:
            toolHandler.setShapeFillAlpha(alpha);
            break;
        default:
            g_warning("Unhandled OpacityFeature for callback of SelectOpacityDialog: %s",
                      opacityFeatureToString(feature).data());
            Stacktrace::printStacktrace();
            break;
    }
    // The fill opacity changes no tool event
    ui.updateStyleBars();
}

void StyleController::eraserSizeChanged() { ui.setActionState(Action::TOOL_ERASER_SIZE, toolHandler.getEraserSize()); }

void StyleController::penSizeChanged() { ui.setActionState(Action::TOOL_PEN_SIZE, toolHandler.getPenSize()); }

void StyleController::highlighterSizeChanged() {
    ui.setActionState(Action::TOOL_HIGHLIGHTER_SIZE, toolHandler.getHighlighterSize());
}

void StyleController::toolSizeChanged() {
    if (ui.hasActions()) {
        if (toolHandler.getToolType() == TOOL_PEN) {
            penSizeChanged();
        } else if (toolHandler.getToolType() == TOOL_ERASER) {
            eraserSizeChanged();
        } else if (toolHandler.getToolType() == TOOL_HIGHLIGHTER) {
            highlighterSizeChanged();
        }

        ui.setActionState(Action::TOOL_SIZE, toolHandler.getSize());
    }

    ui.updateCursor();
    ui.updateToolStatus();
    ui.updateStyleBars();
}

void StyleController::toolFillChanged() {
    if (ui.hasActions()) {
        ui.setActionState(Action::TOOL_FILL, toolHandler.getFill() != -1);
        ui.setActionState(Action::TOOL_PEN_FILL, toolHandler.getPenFillEnabled());
        ui.setActionState(Action::TOOL_HIGHLIGHTER_FILL, toolHandler.getHighlighterFillEnabled());
    }
    ui.updateStyleBars();
}

void StyleController::toolLineStyleChanged() {
    if (ui.hasActions()) {
        std::optional<string> style = getLineStyleToSelect();
        ui.setActionState(Action::TOOL_PEN_LINE_STYLE, style ? style->c_str() : "none");
    }
    ui.updateStyleBars();
}

void StyleController::toolShapeSettingsChanged() {
    // May fire at startup, before the window and its style row exist
    ui.updateStyleBars();
}

void StyleController::eraserTypeChanged() {
    if (ui.hasActions()) {
        ui.setActionState(Action::TOOL_ERASER_TYPE, this->toolHandler.getEraserType());
    }
    ui.updateStyleBars();
}

auto StyleController::getLineStyleToSelect() const -> std::optional<string> {
    std::optional<std::string> style;
    if (auto* tool = toolHandler.getActiveTool(); tool->getToolType() == TOOL_PEN) {
        style = StrokeStyle::formatStyle(tool->getLineStyle());
    }

    const EditSelection* sel = ui.selection();
    if (!sel) {
        return style;
    }

    bool isFirstPenStrokeElement = true;
    std::optional<std::string> previous_style;

    // Todo(cpp20) Replace with std::ranges::filter_view and for_first_then_for_each
    for (const Element* e: sel->getElementsView()) {
        if (e->getType() == ELEMENT_STROKE) {
            const auto* s = dynamic_cast<const Stroke*>(e);

            if (s->getToolType().hasLineStyle()) {
                style = StrokeStyle::formatStyle(s->getLineStyle());

                if (isFirstPenStrokeElement) {
                    previous_style = style;
                    isFirstPenStrokeElement = false;
                } else {
                    if (style != previous_style) {
                        return std::nullopt;
                    }
                }
            }
        } else if (e->getType() == ELEMENT_SHAPE) {
            style = StrokeStyle::formatStyle(static_cast<const Shape*>(e)->getStyle().lineStyle);

            if (isFirstPenStrokeElement) {
                previous_style = style;
                isFirstPenStrokeElement = false;
            } else if (style != previous_style) {
                return std::nullopt;
            }
        }
    }

    return style;
}

void StyleController::toolColorChanged() {
    if (ui.hasActions()) {
        ui.setActionState(Action::TOOL_COLOR, toolHandler.getColorMaskAlpha());
    }
    ui.updateCursor();
    ui.updateToolStatus();
    ui.updateStyleBars();
}

void StyleController::recolorSelectedTexImages(Color color) {
    EditSelection* sel = ui.selection();
    if (!sel) {
        return;
    }

    std::vector<TexImage*> targets;
    for (const Element* e: sel->getElementsView()) {
        if (e->getType() == ELEMENT_TEXIMAGE) {
            targets.push_back(const_cast<TexImage*>(static_cast<const TexImage*>(e)));
        }
    }
    if (targets.empty()) {
        return;
    }

    cancelRecolor();
    latexRecolorCancellable.reset(g_cancellable_new(), xoj::util::adopt);
    ui.recolorTexImages(sel->getSourcePage(), sel->getSourceLayer(), std::move(targets), color,
                        latexRecolorCancellable);
}

void StyleController::cancelRecolor() {
    if (latexRecolorCancellable) {
        g_cancellable_cancel(latexRecolorCancellable.get());
        latexRecolorCancellable.reset();
    }
}

void StyleController::changeColorOfSelection() {
    if (ui.hasCanvas() && toolHandler.hasCapability(TOOL_CAP_COLOR)) {
        EditSelection* sel = ui.selection();
        if (sel) {
            const Color color = toolHandler.getColor();
            undoRedo.addUndoAction(sel->setColor(color));
            recolorSelectedTexImages(color);
        }

        TextEditor* edit = ui.textEditor();

        // A label editor is only open with a select tool: the palette colours its text with any of them
        if (edit != nullptr &&
            (this->toolHandler.getToolType() == TOOL_TEXT || this->toolHandler.getToolType() == TOOL_SMART_SELECT ||
             edit->getLabelShape() != nullptr)) {
            // Todo move into selection
            edit->setColor(toolHandler.getColor());
        }
    }
}

void StyleController::setFill(bool fill) {
    EditSelection* sel = ui.selection();

    if (sel) {
        undoRedo.addUndoAction(UndoActionPtr(sel->setFill(fill ? toolHandler.getPenFill() : -1,
                                                          fill ? toolHandler.getHighlighterFill() : -1,
                                                          fill ? toolHandler.getTool(TOOL_SHAPE).getFillAlpha() : -1)));
    }
    toolHandler.setFillEnabled(fill);
}

void StyleController::setLineStyle(const string& style) {
    LineStyle stl = StrokeStyle::parseStyle(style);

    if (ui.selection()) {
        undoRedo.addUndoAction(ui.selection()->setLineStyle(stl));
    } else if (this->toolHandler.getActiveTool()->getToolType() != TOOL_PEN) {
        this->selectTool(TOOL_PEN);
    }
    this->toolHandler.setLineStyle(stl);
}

void StyleController::setEraserType(EraserType type) {
    if (type != ERASER_TYPE_NONE) {
        if (this->toolHandler.getActiveTool()->getToolType() != TOOL_ERASER) {
            this->selectTool(TOOL_ERASER);
        }
    }
    this->toolHandler.setEraserType(type);
    ui.updateCursor();
}

void StyleController::setToolSize(ToolSize size) {
    EditSelection* sel = ui.selection();

    if (sel) {
        undoRedo.addUndoAction(UndoActionPtr(sel->setSize(
                toolHandler.getToolThickness(TOOL_PEN)[size], toolHandler.getToolThickness(TOOL_HIGHLIGHTER)[size],
                toolHandler.getToolThickness(TOOL_ERASER)[size], toolHandler.getTool(TOOL_SHAPE).getThickness(size))));
    }
    this->toolHandler.setSize(size);
}

void StyleController::fontChanged(const XojFont& font) {
    settings.setFont(font);

    if (EditSelection* sel = ui.selection(); sel) {
        undoRedo.addUndoAction(UndoActionPtr(sel->setFont(font)));
    }

    if (TextEditor* editor = ui.textEditor(); editor) {
        editor->setFont(font);
    }
    ui.updateStyleBars();
}

void StyleController::syncTextDefaultActions() {
    if (!ui.hasActions()) {
        return;
    }
    const uint32_t attributes = toolHandler.getTextDefaultAttributes();
    ui.setActionState(Action::TEXT_BOLD, toolHandler.getTextDefaultBold());
    ui.setActionState(Action::TEXT_ITALIC, toolHandler.getTextDefaultItalic());
    ui.setActionState(Action::TEXT_UNDERLINE, (attributes & Text::UNDERLINE) != 0);
    ui.setActionState(Action::TEXT_STRIKETHROUGH, (attributes & Text::STRIKETHROUGH) != 0);
    ui.setActionState(Action::TEXT_SUPERSCRIPT, (attributes & Text::SUPERSCRIPT) != 0);
    ui.setActionState(Action::TEXT_SUBSCRIPT, (attributes & Text::SUBSCRIPT) != 0);
}
