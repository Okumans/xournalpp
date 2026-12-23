/*
 * Xournal++
 *
 * The tools of the canvas
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <memory>       // for unique_ptr
#include <string_view>  // for string_view
#include <vector>       // for vector

#include "CanvasTool.h"

namespace xoj::canvastool {

class CanvasToolRegistry {
public:
    /// @return the added tool, or nullptr if the id is taken
    const CanvasTool* add(std::unique_ptr<CanvasTool> tool);
    const std::vector<std::unique_ptr<CanvasTool>>& getTools() const { return tools; }
    /// nullptr if there is no tool with this id
    const CanvasTool* find(std::string_view id) const;
    /// The application's tool of this type; the tool which does nothing if there is none
    const CanvasTool& of(ToolType type) const;

    /// A registry with the tools of the application
    static CanvasToolRegistry makeBuiltin();

private:
    std::vector<std::unique_ptr<CanvasTool>> tools;
};

}  // namespace xoj::canvastool
