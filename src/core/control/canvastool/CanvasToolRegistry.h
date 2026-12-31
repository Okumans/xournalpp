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
#include <optional>     // for optional
#include <string_view>  // for string_view
#include <vector>       // for vector

#include "util/ListenerList.h"    // for ListenerList
#include "util/Registration.h"    // for Registration
#include "util/raii/AliveFlag.h"  // for AliveFlag

#include "CanvasTool.h"

namespace xoj::canvastool {

/// Hears of the tools which come and go after the application's own
class CanvasToolListener {
public:
    virtual void toolAdded(const CanvasTool& tool) = 0;
    /// The registry has let go of it already; the object lives until every listener has been told
    virtual void toolRemoved(const CanvasTool& tool) = 0;

protected:
    ~CanvasToolListener() = default;
};

class CanvasToolRegistry {
public:
    /// With the tools of the application, which stay
    CanvasToolRegistry();
    ~CanvasToolRegistry();
    CanvasToolRegistry(const CanvasToolRegistry&) = delete;
    CanvasToolRegistry& operator=(const CanvasToolRegistry&) = delete;

    /**
     * The tool is there until the result is destroyed, which may be after the registry is. The result must not be
     * destroyed from inside a call of the tool or of one of its gestures.
     *
     * std::nullopt if the id is taken or cannot be written to the settings and toolbar files (empty, not text, with
     * a comma, the name of a tool of the application), or if the spec has the type of a tool of the application.
     */
    [[nodiscard]] std::optional<xoj::util::Registration> add(std::unique_ptr<CanvasTool> tool);
    const std::vector<std::unique_ptr<CanvasTool>>& getTools() const { return tools; }
    /// nullptr if there is no tool with this id
    const CanvasTool* find(std::string_view id) const;
    /// The application's tool of this type; the tool which does nothing if there is none
    const CanvasTool& of(ToolType type) const;

    /// The listener hears of changes until the result is destroyed. It is not told about the present tools
    [[nodiscard]] xoj::util::Registration listen(CanvasToolListener& listener);

private:
    void remove(const CanvasTool* tool);

    std::vector<std::unique_ptr<CanvasTool>> tools;
    xoj::util::ListenerList<CanvasToolListener> listeners;
    xoj::util::AliveFlag aliveFlag;
};

}  // namespace xoj::canvastool
