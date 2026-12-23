#include "ToolStyleProvider.h"

#include <functional>  // for hash
#include <string>      // for string

#include "control/Control.h"      // for Control
#include "control/Tool.h"         // for Tool
#include "control/ToolHandler.h"  // for ToolHandler
#include "control/canvastool/CanvasTool.h"

#include "ToolStyle.h"

namespace xoj::stylebar {

ToolStyleProvider::ToolStyleProvider(Control* control): control(control) {}

bool ToolStyleProvider::isActive() const {
    const ToolHandler* tools = control ? control->getToolHandler() : nullptr;
    // The tool selected in the toolbar, not the active one: a middle-drag pan, the stylus eraser tip or a drag in the
    // margin switch the active tool for the length of a gesture, and the bar must stay where it is
    return tools && tools->toolbarTool().getCanvasTool().style();
}

StyleBarState ToolStyleProvider::state() const {
    if (!isActive()) {
        return StyleBarState{};
    }
    const Tool& tool = control->getToolHandler()->toolbarTool();
    const auto& canvasTool = tool.getCanvasTool();

    StyleBarState s;
    s.kind = ContextKind::Tool;
    // The tools of the application by their type, others by their id
    s.targetKey = tool.getToolType() != TOOL_NONE ? static_cast<size_t>(tool.getToolType()) + 1 :
                                                    std::hash<std::string>{}(canvasTool.id());
    s.count = 1;
    canvasTool.style()->state(s, *control, tool);

    finalizeGroups(s);
    return s;
}

void ToolStyleProvider::apply(const StyleEdit& edit) {
    if (!isActive()) {
        return;
    }
    Tool& tool = control->getToolHandler()->toolbarTool();
    tool.getCanvasTool().style()->apply(edit, *control, tool);
}

}  // namespace xoj::stylebar
