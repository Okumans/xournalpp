/*
 * Xournal++
 *
 * Which tool is in use, and what has to end when that changes
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <string_view>  // for string_view

#include "control/ShapeToolKind.h"  // for ShapeToolKind
#include "control/ToolEnums.h"      // for ToolType, DrawingType
#include "control/ToolHandler.h"    // for ToolChangeListener

class Settings;
class StyleController;
class ToolUi;
namespace xoj::events {
class AppEvents;
}  // namespace xoj::events

/// It hears of every change of the tool, also the ones which buttons make
class ToolController final: public ToolChangeListener {
public:
    ToolController(ToolHandler& tools, Settings& settings, xoj::events::AppEvents& events, StyleController& style,
                   ToolUi& ui);

    void selectTool(ToolType type);
    /// Selects a tool of the tool registry by its id. @return false if there is no such tool
    bool selectTool(std::string_view id);
    /// Select the Shape tool drawing `kind` (the shape actions, shortcuts and toolbar items)
    void selectShapeTool(ShapeToolKind kind);
    void selectDefaultTool();
    /// How the pen and the highlighter draw
    void setToolDrawingType(DrawingType type);
    /// Set the state of the shape kind actions from the active tool
    void updateShapeKindActions();

    // ToolChangeListener
    void toolChanged() override;
    void toolRemoved(const xoj::canvastool::CanvasTool& tool, bool inUse) override;

private:
    /// Ends what the present tool has going on before another one is selected
    void prepareToolChange(bool toSelectTool);

    ToolHandler& toolHandler;
    Settings& settings;
    xoj::events::AppEvents& events;
    StyleController& style;
    ToolUi& ui;
};
