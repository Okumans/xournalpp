#include "CanvasToolRegistry.h"

#include <algorithm>  // for find, find_if
#include <utility>    // for move

#include "util/StringUtils.h"  // for StringUtils

#include "BuiltinTools.h"

namespace xoj::canvastool {

namespace {
/// Settings and toolbar files name the tools by their ids
bool isUsableId(const std::string& id) {
    return !id.empty() && StringUtils::isXmlSafe(id) && id.find_first_of(",\n\r\t") == std::string::npos &&
           id != "none" && toolTypeFromString(id) == TOOL_NONE;
}
}  // namespace

CanvasToolRegistry::CanvasToolRegistry() {
    for (int type = TOOL_PEN; type < TOOL_END_ENTRY; ++type) {
        tools.push_back(makeBuiltinTool(static_cast<ToolType>(type)));
    }
}

CanvasToolRegistry::~CanvasToolRegistry() { aliveFlag.invalidate(); }

auto CanvasToolRegistry::add(std::unique_ptr<CanvasTool> tool) -> std::optional<xoj::util::Registration> {
    if (!tool || tool->spec().type != TOOL_NONE || !isUsableId(tool->id()) || find(tool->id())) {
        return std::nullopt;
    }
    const CanvasTool* added = tools.emplace_back(std::move(tool)).get();
    for (auto* listener: std::vector(listeners)) {
        listener->toolAdded(*added);
    }
    return xoj::util::Registration(aliveFlag.bind([this, added]() { remove(added); }));
}

void CanvasToolRegistry::remove(const CanvasTool* tool) {
    const auto it = std::find_if(tools.begin(), tools.end(), [tool](const auto& t) { return t.get() == tool; });
    if (it == tools.end()) {
        return;
    }
    const std::unique_ptr<CanvasTool> removed = std::move(*it);
    tools.erase(it);
    for (auto* listener: std::vector(listeners)) {
        listener->toolRemoved(*removed);
    }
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

auto CanvasToolRegistry::listen(CanvasToolListener& listener) -> xoj::util::Registration {
    listeners.push_back(&listener);
    return xoj::util::Registration(aliveFlag.bind([this, l = &listener]() { std::erase(listeners, l); }));
}

}  // namespace xoj::canvastool
