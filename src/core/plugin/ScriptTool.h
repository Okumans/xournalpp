/*
 * Xournal++
 *
 * A tool of the canvas whose gestures are functions of a plugin's script (xoj.tools.add)
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include "config-features.h"  // for ENABLE_PLUGINS

#ifdef ENABLE_PLUGINS

#include <array>     // for array
#include <deque>     // for deque
#include <map>       // for map
#include <memory>    // for shared_ptr, unique_ptr, enable_shared_from_this
#include <optional>  // for optional
#include <string>    // for string
#include <vector>    // for vector

#include "control/canvastool/CanvasTool.h"  // for CanvasTool, CommandGroup, CommandPlace
#include "gui/CursorIds.h"                  // for AVAILABLECURSORS
#include "gui/inputdevices/InputEvents.h"   // for InputDeviceClass
#include "model/Ids.h"                      // for LayerId, PageId
#include "model/PageRef.h"                  // for PageRef
#include "util/Color.h"                     // for Color
#include "util/Point.h"                     // for Point
#include "util/raii/GSourceURef.h"          // for GSourceURef

class Control;
class Drawing;
class LuaFunction;
class Plugin;
class PositionInputData;

namespace xoj::stylebar {
class StyleOption;
}

namespace xoj::plugin {

/// What xoj.tools.add{} says, checked
struct ToolDefinition {
    std::string id;  ///< with the id of the plugin
    std::string label;
    std::string description;
    std::string icon;
    std::string accelerator;
    std::string canvasKey;
    bool toolbar = true;
    bool deviceButtons = true;  ///< The preferences offer it for a button of the pen or the mouse
    AVAILABLECURSORS cursor = CRSR_TCROSS;
    std::optional<Color> color;
    std::optional<std::array<double, 5>> widths;
    std::vector<std::string> options;  ///< Names of settings which the style bar offers, in this order
    int ownOptions = 0;                ///< The number of the group with those which only this tool has
    std::shared_ptr<const LuaFunction> press;
    std::shared_ptr<const LuaFunction> move;     ///< may be empty, as the two below
    std::shared_ptr<const LuaFunction> release;  ///< may be empty
    std::shared_ptr<const LuaFunction> cancel;   ///< may be empty
    CommandGroup group;
    CommandPlace place;
};

/// What a function of the tool is told. Everything is as it was when the pen was there
struct ToolEvent {
    double x = 0;  ///< in page points
    double y = 0;
    double force = 1;
    InputDeviceClass device = INPUT_DEVICE_MOUSE;
    bool shift = false;
    bool control = false;
    bool alt = false;
    PageId page = PageId::NONE;
    LayerId layer = LayerId::NONE;
    std::optional<Color> color;
    std::optional<double> lineWidth;

    bool operator==(const ToolEvent&) const = default;
};

/// The preview of one gesture, which outlives its gesture until `release` has run
struct ShownPreview;

/**
 * The functions of one tool, and what waits to be called. The plugin owns it: it goes before the script does.
 * The CanvasTool and the gestures only know it weakly.
 */
class ToolScript: public std::enable_shared_from_this<ToolScript> {
public:
    ToolScript(Plugin& plugin, ToolDefinition definition);
    ~ToolScript();

    const ToolDefinition& definition() const { return def; }
    Plugin& getPlugin() const { return plugin; }
    /// Those of its options whose settings are there now. An option stays the same object as long as its setting
    const std::vector<std::shared_ptr<xoj::stylebar::StyleOption>>& getOptions() const;
    /// The tool is being taken away: nothing of it is called any more
    void remove() { removed = true; }
    bool isRemoved() const { return removed; }

    /// Whether a press can be a gesture now
    bool canStart() const;
    ToolEvent eventAt(Control& control, const PageRef& page, const PositionInputData& pos, double zoom) const;

    /// What the preview has to be now: nullopt is what it was, an empty pointer is none
    using Preview = std::optional<std::shared_ptr<const Drawing>>;
    /**
     * press or move. `gesture` is the number from newGesture(); press makes its table.
     * @return false if the gesture is over, because of an error or because it could not be run
     */
    bool draw(const std::shared_ptr<const LuaFunction>& run, int gesture, bool isPress, const ToolEvent& e,
              const xoj::util::Point<double>& start, Preview& preview);
    int newGesture() { return ++lastGesture; }

    /// Runs `release` from the main loop. `shown` stays until it has
    void laterRelease(int gesture, const ToolEvent& e, const xoj::util::Point<double>& start, const PageRef& page,
                      std::shared_ptr<ShownPreview> shown);
    /// Runs `cancel` from the main loop, or before the next press
    void laterCancel(int gesture);
    /// Forgets the table of a gesture which ended without a call
    void forget(int gesture) { tables.erase(gesture); }
    /// Runs the calls of `cancel` which wait: they change nothing, so they may run while the canvas works
    void flushCancels();

private:
    struct Pending {
        enum class What { RELEASE, CANCEL, REPORT } what;
        int gesture = 0;
        ToolEvent event{};
        xoj::util::Point<double> start{};
        PageRef page{};
        std::shared_ptr<ShownPreview> shown{};
        std::string message{};
    };

    void schedule(unsigned ms = 0);
    void runPending();
    void runRelease(const Pending& pending);
    void runCancel(int gesture);
    void report(const std::string& message);

    Plugin& plugin;
    ToolDefinition def;
    std::map<int, std::shared_ptr<const LuaFunction>> tables;  ///< `g` of each gesture
    std::deque<Pending> pending;
    xoj::util::GSourceURef source;
    mutable std::vector<std::shared_ptr<xoj::stylebar::StyleOption>> options;
    std::string lastError;  ///< Shown once, until a gesture succeeds
    int lastGesture = 0;
    bool removed = false;
};

/// The tool for the registry of the application
std::unique_ptr<xoj::canvastool::CanvasTool> makeScriptTool(const std::shared_ptr<ToolScript>& script);

}  // namespace xoj::plugin

#endif
