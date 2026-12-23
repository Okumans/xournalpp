#include "CanvasToolRegistry.h"

#include <utility>  // for move

#include "BuiltinTools.h"

namespace xoj::canvastool {

const CanvasTool* CanvasToolRegistry::add(std::unique_ptr<CanvasTool> tool) {
    if (find(tool->id())) {
        return nullptr;
    }
    return tools.emplace_back(std::move(tool)).get();
}

const CanvasTool* CanvasToolRegistry::find(std::string_view id) const {
    for (const auto& tool: tools) {
        if (tool->id() == id) {
            return tool.get();
        }
    }
    return nullptr;
}

const CanvasTool& CanvasToolRegistry::of(ToolType type) const {
    static const CanvasTool none("xournalpp.none", xoj::tool::getToolSpec(TOOL_NONE));
    if (type != TOOL_NONE) {
        for (const auto& tool: tools) {
            if (tool->spec().type == type) {
                return *tool;
            }
        }
    }
    return none;
}

CanvasToolRegistry CanvasToolRegistry::makeBuiltin() {
    CanvasToolRegistry registry;
    for (int type = TOOL_PEN; type < TOOL_END_ENTRY; ++type) {
        registry.add(makeBuiltinTool(static_cast<ToolType>(type)));
    }
    return registry;
}

}  // namespace xoj::canvastool
