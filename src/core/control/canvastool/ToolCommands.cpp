#include "ToolCommands.h"

#include <utility>  // for move

#include "control/ToolHandler.h"               // for ToolHandler
#include "control/commands/CommandRegistry.h"  // for CommandRegistry, CommandSpec
#include "util/i18n.h"                         // for _

namespace xoj::canvastool {

ToolCommands::ToolCommands(ToolHandler& tools, CommandRegistry& commands,
                           std::function<void(const std::string&)> select):
        tools(tools), commands(commands), select(std::move(select)) {
    listening = tools.getToolRegistry().listen(*this);
    for (const auto& tool: tools.getToolRegistry().getTools()) {
        if (tool->spec().type == TOOL_NONE) {
            toolAdded(*tool);
        }
    }
    tools.addToolChangedListener(aliveFlag.bind([this](ToolType) { showToolInUse(); }));
}

ToolCommands::~ToolCommands() = default;

void ToolCommands::toolAdded(const CanvasTool& tool) {
    const ToolPresentation shown = tool.presentation();
    CommandSpec spec;
    spec.id = commandId(tool.id());
    spec.group = shown.group.id.empty() ? CommandGroup{"xournalpp.tools", _("Tools")} : shown.group;
    spec.label = *tool.spec().displayName ? tool.spec().displayName : tool.id();
    spec.icon = shown.icon;
    spec.description = shown.description;
    spec.place = shown.place;
    spec.accelerator = shown.accelerator;
    spec.canvasKey = shown.canvasKey;
    if (shown.toolbarButton) {
        spec.toolbarName = toolbarName(tool.id());
    }
    spec.checked = tools.activeCanvasTool().id() == tool.id();
    spec.run = [this, id = tool.id()]() { select(id); };
    if (auto command = commands.add(std::move(spec))) {
        byTool.insert_or_assign(tool.id(), std::move(*command));
    }
}

void ToolCommands::toolRemoved(const CanvasTool& tool) { byTool.erase(tool.id()); }

void ToolCommands::showToolInUse() {
    const std::string& inUse = tools.activeCanvasTool().id();
    for (const auto& [tool, command]: byTool) {
        commands.setChecked(commandId(tool), tool == inUse);
    }
}

}  // namespace xoj::canvastool
