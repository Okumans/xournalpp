/*
 * Xournal++
 *
 * Configuration for Mouse Buttons, Eraser and default configuration
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <optional>  // for optional, nullopt
#include <string>    // for string

#include "control/ShapeToolKind.h"           // for ShapeToolKind
#include "control/ToolEnums.h"               // for DrawingType, ToolType
#include "control/settings/SettingsEnums.h"  // for Button
#include "model/LineStyle.h"
#include "util/Color.h"  // for Color

class ToolHandler;

class ButtonConfig {
public:
    ButtonConfig(ToolType action, std::optional<Color> color, ToolSize size, DrawingType drawingType,
                 EraserType eraserMode, StrokeType strokeType = STROKE_TYPE_NONE);
    virtual ~ButtonConfig();

public:
    /**
     * @brief Apply Changes to the button tool in case "Don't Change" was selected for one of it's properties
     * This is usually used after switching to a button tool from the toolbar tool
     * Note: In case of the setting "Don't Change" for Size/Color/DrawingType/EraserType/StrokeType the
     * Size/Color/DrawingType/EraserType/StrokeType of the corresponding tool in the toolbar is used.
     *
     * @param toolHandler
     * @param button button to be applied
     * @return true if some action was selected
     * @return false if no action was selected
     */
    bool applyNoChangeSettings(ToolHandler* toolHandler, Button button) const;

    /**
     * @brief Initialize Button tool
     * In case of "No change" settings the property will remain in it's default value.
     * As this will be overwritten during `applyNoChangeSettings` this makes sense.
     *
     * @param toolHandler
     * @param button
     */
    void initButton(ToolHandler* toolHandler, Button button) const;

    /**
     * @brief Apply the Config to the toolbar Tool
     * This is used for applying the Default Button Config
     *
     * @param toolHandler
     */
    void applyConfigToToolbarTool(ToolHandler* toolHandler) const;


    /// The type of the button's tool if it is one of the application's; else TOOL_NONE
    ToolType getAction() const;
    /// The tool of the button by its id, also while that tool is not there; empty: "don't change"
    const std::string& getToolId() const;
    /// A tool which is not one of the application's. `name` is shown while it is not there
    void setTool(std::string id, std::string name);
    bool getDisableDrawing() const;
    void setDisableDrawing(bool disable);
    DrawingType getDrawingType() const;
    /// The kind of shape a Shape tool button draws; empty: the toolbar Shape tool's kind
    std::optional<ShapeToolKind> getShapeKind() const;

private:
    std::string toolId;
    std::string toolName;
    std::optional<Color> color = std::nullopt;
    ToolSize size;
    EraserType eraserMode;
    DrawingType drawingType;
    StrokeType strokeType;
    std::optional<ShapeToolKind> shapeKind = std::nullopt;

    bool disableDrawing;

public:
    std::string device;

    friend class Settings;
    friend class ButtonConfigGui;
};
