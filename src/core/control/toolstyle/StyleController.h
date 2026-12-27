/*
 * Xournal++
 *
 * The style: what new things look like, and applying it to the selection and to the text being typed
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <functional>  // for function
#include <optional>    // for optional
#include <string>      // for string

#include <gio/gio.h>  // for GCancellable

#include "control/ToolEnums.h"      // for ToolSize, ToolType, EraserType, OpacityFeature
#include "control/ToolHandler.h"    // for ToolStyleListener
#include "util/raii/GObjectSPtr.h"  // for GObjectSPtr

class Settings;
class ToolUi;
class UndoRedoHandler;
class XojFont;

/**
 * A style command changes what is selected, as one undo step, and what the tools draw with from then on. It hears of
 * every change of the style of the tools and shows it: the actions, the cursor, the status line and the style bars.
 */
class StyleController final: public ToolStyleListener {
public:
    /// @param selectTool chooses a tool, as ToolController::selectTool()
    StyleController(ToolHandler& tools, Settings& settings, UndoRedoHandler& undoRedo, ToolUi& ui,
                    std::function<void(ToolType)> selectTool);

    void setToolSize(ToolSize size);
    void setFill(bool fill);
    /// Changes the line style of the selection, or else selects the pen and changes its line style
    void setLineStyle(const std::string& style);
    /// Changes the eraser type and selects the eraser, if it is not selected
    void setEraserType(EraserType type);
    /// The user chose this font
    void fontChanged(const XojFont& font);
    /// The user chose this opacity for the fill or the marker
    void setOpacity(int alpha, OpacityFeature feature);
    /// Renders the selected formulas anew in `color`, later
    void recolorSelectedTexImages(Color color);
    /// A recoloring which is under way must not change anything any more
    void cancelRecolor();

    /// The line style the actions show: that of the pen, or the one the selection has in common. nullopt if it has none
    std::optional<std::string> getLineStyleToSelect() const;
    /// Sets the TEXT_BOLD .. TEXT_SUBSCRIPT toggles to the formatting a new text box starts with (the Text tool's
    /// session defaults, see ToolHandler::getTextDefaultBold)
    void syncTextDefaultActions();

    // The size of one tool was set: its action shows it
    void eraserSizeChanged();
    void penSizeChanged();
    void highlighterSizeChanged();

    // ToolStyleListener
    void toolColorChanged() override;
    void changeColorOfSelection() override;
    void toolSizeChanged() override;
    void toolFillChanged() override;
    void toolLineStyleChanged() override;
    void eraserTypeChanged() override;
    void toolShapeSettingsChanged() override;

private:
    ToolHandler& toolHandler;
    Settings& settings;
    UndoRedoHandler& undoRedo;
    ToolUi& ui;
    std::function<void(ToolType)> selectTool;
    xoj::util::GObjectSPtr<GCancellable> latexRecolorCancellable;
};
