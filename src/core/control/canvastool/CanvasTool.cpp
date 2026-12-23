#include "CanvasTool.h"

#include <utility>  // for move

namespace xoj::canvastool {

CanvasTool::CanvasTool(std::string id, const xoj::tool::ToolSpec& spec): identifier(std::move(id)), toolSpec(spec) {
    if (toolSpec.type == TOOL_NONE && toolSpec.name.empty()) {
        toolSpec.name = identifier;
    }
}

CanvasTool::~CanvasTool() = default;

}  // namespace xoj::canvastool
