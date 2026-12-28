/*
 * Xournal++
 *
 * A command for every tool which is not one of the application's own
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <functional>  // for function
#include <map>         // for map
#include <string>      // for string

#include "util/Registration.h"    // for Registration
#include "util/raii/AliveFlag.h"  // for AliveFlag

#include "CanvasToolRegistry.h"  // for CanvasToolListener

class CommandRegistry;
class ToolHandler;

namespace xoj::canvastool {

/**
 * The application's tools have their actions, menu items and toolbar buttons. A tool which is added gets the same from
 * one command: it is in the menu, the command palette, the list of shortcuts and the toolbar, is checked while the tool
 * is in use, and goes away with the tool.
 */
class ToolCommands final: private CanvasToolListener {
public:
    /// @param select selects the tool with this id, as the user does
    ToolCommands(ToolHandler& tools, CommandRegistry& commands, std::function<void(const std::string&)> select);
    ~ToolCommands();
    ToolCommands(const ToolCommands&) = delete;
    ToolCommands& operator=(const ToolCommands&) = delete;

    /// The id of the command of the tool with this id
    static std::string commandId(const std::string& toolId) { return "tool:" + toolId; }
    /// What a toolbar layout calls its button
    static std::string toolbarName(const std::string& toolId) { return "Tool::" + toolId; }

private:
    void toolAdded(const CanvasTool& tool) override;
    void toolRemoved(const CanvasTool& tool) override;
    void showToolInUse();

    ToolHandler& tools;
    CommandRegistry& commands;
    std::function<void(const std::string&)> select;
    std::map<std::string, xoj::util::Registration> byTool;
    xoj::util::Registration listening;
    xoj::util::AliveFlag aliveFlag;
};

}  // namespace xoj::canvastool
