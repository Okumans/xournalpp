#include "InputUtils.h"

#include <glib.h>  // for g_message

#include "control/ToolEnums.h"               // for TOOL_NONE
#include "control/ToolHandler.h"             // for ToolHandler
#include "control/settings/ButtonConfig.h"   // for ButtonConfig
#include "control/settings/Settings.h"       // for Settings
#include "control/settings/SettingsEnums.h"  // for Button, BUTTON_TOUCH
#include "util/Assert.h"


bool InputUtils::applyButton(ToolHandler* toolHandler, Settings* settings, Button button) {
    // A button without a tool of its own (or whose tool is not there) uses the one of the toolbar, whatever another
    // button has left behind
    if (settings->getButtonConfig(button)->getToolId().empty() || !toolHandler->hasButtonTool(button)) {
        return toolHandler->pointActiveToolToToolbarTool();
    }

    // if active tool already points to the correct tool nothing needs to be done
    if (toolHandler->pointActiveToolToButtonTool(button)) {
        ButtonConfig* cfg = settings->getButtonConfig(button);

        cfg->applyNoChangeSettings(toolHandler, button);
        return true;
    }
    return false;
}

bool InputUtils::touchDrawingDisallowed(ToolHandler* toolHandler, Settings* settings) {
    static bool warningAlreadyShown{false};
    ButtonConfig* cfg = settings->getButtonConfig(Button::BUTTON_TOUCH);
    const bool noTool = cfg->getToolId().empty() || !toolHandler->hasButtonTool(Button::BUTTON_TOUCH);
    if (cfg->getDisableDrawing() && noTool && toolHandler->isDrawingTool()) {
        if (!warningAlreadyShown)
            g_message("Ignoring touchscreen for drawing:\n"
                      " Please check the settings for Touchscreen.\n"
                      " The current combination of \"Disable Drawing for this device\"\n"
                      " together with \"Tool - don't change\"\n"
                      " prevents any drawing with the selected tool using the TouchScreen.");
        warningAlreadyShown = true;
        return true;
    }
    // reset warningAlreadyShown this allows the message to be sent multiple times
    // in case the user switches the settings in between multiple times
    warningAlreadyShown = false;
    return false;
}
