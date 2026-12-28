#include "CanvasTool.h"

#include <utility>  // for move

#include "control/tools/InputHandler.h"  // for InputHandler

namespace xoj::canvastool {

CanvasTool::CanvasTool(std::string id, const xoj::tool::ToolSpec& spec): identifier(std::move(id)), toolSpec(spec) {
    if (toolSpec.type == TOOL_NONE && toolSpec.name.empty()) {
        toolSpec.name = identifier;
    }
}

CanvasTool::~CanvasTool() = default;

SelectionAtPress CanvasTool::selectionAtPress(const HeldKeys& keys) const {
    const bool adds = keys.shift && toolSpec.isSelectSingleLayer;
    return adds || pansView() ? SelectionAtPress::PASSED_OVER : SelectionAtPress::ENDS;
}

std::unique_ptr<InputHandler> CanvasTool::createGesture(const GestureContext&) const { return nullptr; }

}  // namespace xoj::canvastool
