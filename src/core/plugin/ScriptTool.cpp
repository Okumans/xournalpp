#include "ScriptTool.h"

#include "config-features.h"  // for ENABLE_PLUGINS

#ifdef ENABLE_PLUGINS

#include <algorithm>     // for find_if
#include <chrono>        // for milliseconds
#include <functional>    // for function
#include <shared_mutex>  // for shared_lock
#include <utility>       // for move

#include <gtk/gtk.h>

#include "control/Control.h"                     // for Control
#include "control/ToolHandler.h"                 // for ToolHandler
#include "control/stylebar/StyleBarModel.h"      // for StyleBarState
#include "control/stylebar/ToolStyle.h"          // for ToolStyle
#include "control/tools/InputHandler.h"          // for InputHandler
#include "gui/MainWindow.h"                      // for MainWindow
#include "gui/XournalView.h"                     // for XournalView
#include "gui/inputdevices/PositionInputData.h"  // for PositionInputData
#include "model/Document.h"                      // for Document
#include "model/Drawing.h"                       // for Drawing
#include "model/Layer.h"                         // for Layer
#include "model/OverlayBase.h"                   // for OverlayBase
#include "model/Point.h"                         // for Point::NO_PRESSURE
#include "model/XojPage.h"                       // for XojPage
#include "plugin/api/Tables.h"                   // for pushPageHandle, pushLayerHandle
#include "util/raii/AliveFlag.h"                 // for AliveFlag
#include "view/overlays/DrawingOverlayView.h"    // for DrawingPreview
#include "view/overlays/OverlayView.h"           // for OverlayView

#include "Plugin.h"        // for Plugin, ScriptCall, LuaFunction
#include "PreviewItems.h"  // for readPreview
#include "ScriptDocument.h"  // for ScriptDocument
#include "ToolOption.h"    // for ToolOption

extern "C" {
#include <lua.h>
}

namespace xoj::plugin {

/// How long press, move, release and cancel may run
constexpr auto TOOL_LIMIT = std::chrono::milliseconds(50);
/// How often it is asked whether what a call waits for is over
constexpr unsigned RETRY_MS = 20;

struct ShownPreview: public OverlayBase {
    xoj::view::DrawingPreview preview;
};

namespace {
const char* nameOf(InputDeviceClass device) {
    switch (device) {
        case INPUT_DEVICE_PEN:
            return "pen";
        case INPUT_DEVICE_ERASER:
            return "eraser";
        case INPUT_DEVICE_TOUCHSCREEN:
            return "touch";
        case INPUT_DEVICE_MOUSE:
        case INPUT_DEVICE_IGNORE:
            break;
    }
    return "mouse";
}

void setNumber(lua_State* L, const char* key, double value) {
    lua_pushnumber(L, value);
    lua_setfield(L, -2, key);
}
void setFlag(lua_State* L, const char* key, bool value) {
    lua_pushboolean(L, value);
    lua_setfield(L, -2, key);
}
void setPoint(lua_State* L, const xoj::util::Point<double>& p) {
    setNumber(L, "x", p.x);
    setNumber(L, "y", p.y);
}

/// The table `e`
void pushEvent(lua_State* L, const ScriptDocument& doc, const ToolEvent& e, const xoj::util::Point<double>& start) {
    lua_createtable(L, 0, 13);
    setPoint(L, {e.x, e.y});
    lua_createtable(L, 0, 2);
    setPoint(L, start);
    lua_setfield(L, -2, "start");
    setNumber(L, "force", e.force);
    lua_pushstring(L, nameOf(e.device));
    lua_setfield(L, -2, "device");
    setFlag(L, "shift", e.shift);
    setFlag(L, "control", e.control);
    setFlag(L, "alt", e.alt);
    api::pushPageHandle(L, doc, e.page);
    lua_setfield(L, -2, "page");
    api::pushLayerHandle(L, doc, e.layer);
    lua_setfield(L, -2, "layer");
    if (e.color) {
        lua_pushinteger(L, static_cast<lua_Integer>(static_cast<uint32_t>(*e.color) & 0xffffffU));
        lua_setfield(L, -2, "color");
    }
    if (e.lineWidth) {
        setNumber(L, "lineWidth", *e.lineWidth);
    }
}
}  // namespace

ToolScript::ToolScript(Plugin& plugin, ToolDefinition definition): plugin(plugin), def(std::move(definition)) {}

ToolScript::~ToolScript() = default;

const std::vector<std::shared_ptr<xoj::stylebar::StyleOption>>& ToolScript::getOptions() const {
    std::vector<std::shared_ptr<xoj::stylebar::StyleOption>> now;
    for (const std::string& name: removed ? std::vector<std::string>() : def.options) {
        const auto group = plugin.findGroupOf(name);
        if (!group) {
            continue;  // The script took it away. It may come back
        }
        const auto same = std::find_if(options.begin(), options.end(), [&](const auto& option) {
            return option->getField().getId() == name && static_cast<const ToolOption&>(*option).isOf(group);
        });
        now.push_back(same != options.end() ? *same : std::make_shared<ToolOption>(*this, group, *group->find(name)));
    }
    options = std::move(now);
    return options;
}

bool ToolScript::canStart() const {
    // A function of the plugin which waits in a window of its own shares its time and its edit with what would start
    return !removed && !plugin.isRunning();
}

ToolEvent ToolScript::eventAt(Control& control, const PageRef& page, const PositionInputData& pos, double zoom) const {
    ToolEvent e;
    e.x = pos.x / zoom;
    e.y = pos.y / zoom;
    e.force = pos.pressure == Point::NO_PRESSURE ? 1.0 : pos.pressure;
    e.device = pos.deviceClass;
    e.shift = pos.isShiftDown();
    e.control = pos.isControlDown();
    e.alt = pos.isAltDown();
    e.page = page->getId();
    {
        const std::shared_lock lock(*control.getDocument());
        e.layer = page->getSelectedLayer()->getId();
    }
    const ToolHandler* tools = control.getToolHandler();
    if (def.color) {
        e.color = tools->getColor();
    }
    if (def.widths) {
        e.lineWidth = tools->getThickness();
    }
    return e;
}

bool ToolScript::draw(const std::shared_ptr<const LuaFunction>& run, int gesture, bool isPress, const ToolEvent& e,
                      const xoj::util::Point<double>& start, Preview& preview) {
    std::string error;
    ScriptCall how;
    how.arguments = [&](lua_State* L) {
        pushEvent(L, *plugin.getScriptDocument(), e, start);
        if (isPress) {
            lua_newtable(L);
            lua_pushvalue(L, -1);
            tables[gesture] = std::make_shared<const LuaFunction>(plugin, L);
        } else if (const auto table = tables.find(gesture); table != tables.end()) {
            table->second->push(L);
        } else {
            lua_pushnil(L);
        }
        return 2;
    };
    how.result = [&](lua_State* L) { preview = readPreview(L, lua_gettop(L), ItemRules{}); };
    how.limit = TOOL_LIMIT;
    how.readOnly = true;
    how.error = &error;
    // The functions are held: the script may remove the tool, and with it the last other owner of this object
    const auto self = shared_from_this();
    const auto function = run;
    if (plugin.call(function, how)) {
        return true;
    }
    tables.erase(gesture);
    if (!error.empty()) {
        report(error);
    }
    return false;
}

void ToolScript::laterRelease(int gesture, const ToolEvent& e, const xoj::util::Point<double>& start,
                              const PageRef& page, std::shared_ptr<ShownPreview> shown) {
    pending.push_back({Pending::What::RELEASE, gesture, e, start, page, std::move(shown)});
    schedule();
}

void ToolScript::laterCancel(int gesture) {
    if (removed || !def.cancel) {
        tables.erase(gesture);
        return;
    }
    pending.push_back({Pending::What::CANCEL, gesture});
    schedule();
}

void ToolScript::report(const std::string& message) {
    if (message == lastError) {
        return;
    }
    lastError = message;
    Pending p{Pending::What::REPORT};
    p.message = message;
    pending.push_back(std::move(p));
    schedule();
}

void ToolScript::flushCancels() {
    const auto self = shared_from_this();
    while (!pending.empty() && pending.front().what == Pending::What::CANCEL) {
        const int gesture = pending.front().gesture;
        pending.pop_front();
        runCancel(gesture);
    }
}

void ToolScript::schedule(unsigned ms) {
    if (source) {
        return;
    }
    struct Call {
        std::weak_ptr<ToolScript> script;
    };
    const auto run = +[](gpointer data) -> gboolean {
        if (const auto self = static_cast<Call*>(data)->script.lock()) {
            self->source.consume();
            self->runPending();
        }
        return G_SOURCE_REMOVE;
    };
    const auto destroy = +[](gpointer data) { delete static_cast<Call*>(data); };
    auto* call = new Call{weak_from_this()};
    // Before the next event of an input device, which GTK handles at the default priority
    source = ms == 0 ? g_idle_add_full(G_PRIORITY_HIGH, run, call, destroy) :
                       g_timeout_add_full(G_PRIORITY_DEFAULT, ms, run, call, destroy);
}

void ToolScript::runPending() {
    const auto self = shared_from_this();
    while (!pending.empty()) {
        Control* control = plugin.getControl();
        const MainWindow* win = control->getWindow();
        const auto what = pending.front().what;
        const bool mustWait = what == Pending::What::REPORT ? win && win->getXournal()->hasActiveInput() :
                                                              plugin.isRunning() || control->isBlocked();
        if (mustWait) {
            schedule(RETRY_MS);
            return;
        }
        const Pending next = std::move(pending.front());
        pending.pop_front();
        switch (next.what) {
            case Pending::What::RELEASE:
                runRelease(next);
                break;
            case Pending::What::CANCEL:
                runCancel(next.gesture);
                break;
            case Pending::What::REPORT:
                plugin.reportAgain(next.message);
                break;
        }
    }
}

void ToolScript::runRelease(const Pending& release) {
    bool pageIsThere = false;
    {
        const Document& doc = *plugin.getControl()->getDocument();
        const std::shared_lock lock(doc);
        pageIsThere = doc.indexOf(release.page) != npos;
    }
    if (!pageIsThere) {
        // Removed, or another document is open: the gesture ends as one which was broken off
        if (def.cancel) {
            runCancel(release.gesture);
        }
        tables.erase(release.gesture);
    } else if (!removed && def.release) {
        std::string error;
        ScriptCall how;
        how.arguments = [&](lua_State* L) {
            pushEvent(L, *plugin.getScriptDocument(), release.event, release.start);
            if (const auto table = tables.find(release.gesture); table != tables.end()) {
                table->second->push(L);
            } else {
                lua_pushnil(L);
            }
            return 2;
        };
        how.limit = TOOL_LIMIT;
        how.error = &error;
        const auto function = def.release;
        if (plugin.call(function, how)) {
            lastError.clear();
        } else if (!error.empty()) {
            report(error);
        }
        tables.erase(release.gesture);
    } else {
        lastError.clear();
        tables.erase(release.gesture);
    }
    // After the edit, so that the page is not seen without both
    release.shown->preview.show(nullptr);
}

void ToolScript::runCancel(int gesture) {
    const auto table = tables.find(gesture);
    if (removed || table == tables.end()) {
        tables.erase(gesture);
        return;
    }
    const auto g = table->second;
    tables.erase(table);
    std::string error;
    ScriptCall how;
    how.arguments = [&](lua_State* L) {
        g->push(L);
        return 1;
    };
    how.limit = TOOL_LIMIT;
    how.readOnly = true;
    how.error = &error;
    const auto function = def.cancel;
    if (!plugin.call(function, how) && !error.empty()) {
        report(error);
    }
}

namespace {

class ScriptGesture final: public InputHandler {
public:
    ScriptGesture(Control* control, const PageRef& page, std::weak_ptr<ToolScript> script):
            InputHandler(control, page), script(std::move(script)), shown(std::make_shared<ShownPreview>()) {}
    ~ScriptGesture() override { onSequenceCancelEvent(); }

    void onButtonPressEvent(const PositionInputData& pos, double zoom) override {
        const auto tool = script.lock();
        if (!tool || !tool->canStart()) {
            over = failed = true;
            return;
        }
        tool->flushCancels();
        const ToolEvent e = tool->eventAt(*control, page, pos, zoom);
        start = {e.x, e.y};
        sent = e;
        gesture = tool->newGesture();
        call(*tool, tool->definition().press, true, e);
    }

    bool onMotionNotifyEvent(const PositionInputData& pos, double zoom) override {
        const auto tool = script.lock();
        if (over || !tool || tool->isRemoved() || !tool->definition().move) {
            return true;
        }
        const ToolEvent e = tool->eventAt(*control, page, pos, zoom);
        if (e == sent) {
            waiting.reset();
            return true;
        }
        waiting = e;
        if (!tickRequested) {
            requestTick();
        }
        return true;
    }

    void onButtonReleaseEvent(const PositionInputData& pos, double zoom) override {
        const auto tool = script.lock();
        if (over || !tool || tool->isRemoved()) {
            return;
        }
        over = true;
        waiting.reset();
        tool->laterRelease(gesture, tool->eventAt(*control, page, pos, zoom), start, page, shown);
    }

    void onSequenceCancelEvent() override {
        if (over) {
            return;
        }
        over = true;
        waiting.reset();
        shown->preview.show(nullptr);
        if (const auto tool = script.lock()) {
            tool->laterCancel(gesture);
        }
    }

    bool isFinished() const override { return failed; }

    std::unique_ptr<xoj::view::OverlayView> createView(xoj::view::Repaintable* parent) const override {
        // Not a view of the gesture: the preview stays until `release` has run
        return shown->preview.createView(*shown, parent);
    }

private:
    void call(ToolScript& tool, const std::shared_ptr<const LuaFunction>& run, bool isPress, const ToolEvent& e) {
        ToolScript::Preview preview;
        if (!tool.draw(run, gesture, isPress, e, start, preview)) {
            over = failed = true;
            shown->preview.show(nullptr);
        } else if (preview && !over) {
            shown->preview.show(std::move(*preview));
        }
    }

    /// `move` is called once for each frame, with the latest place
    void requestTick() {
        MainWindow* win = control->getWindow();
        if (!win) {
            return;
        }
        tickRequested = true;
        gtk_widget_add_tick_callback(
                win->getXournal()->getWidget(),
                +[](GtkWidget*, GdkFrameClock*, gpointer data) -> gboolean {
                    (*static_cast<std::function<void()>*>(data))();
                    return G_SOURCE_REMOVE;
                },
                new std::function<void()>(alive.bind([this]() { onFrame(); })),
                +[](gpointer data) { delete static_cast<std::function<void()>*>(data); });
    }

    void onFrame() {
        tickRequested = false;
        const auto tool = script.lock();
        if (over || !waiting || !tool || tool->isRemoved()) {
            return;
        }
        const ToolEvent e = *waiting;
        waiting.reset();
        sent = e;
        call(*tool, tool->definition().move, false, e);
    }

    std::weak_ptr<ToolScript> script;
    std::shared_ptr<ShownPreview> shown;
    int gesture = 0;
    xoj::util::Point<double> start{};
    ToolEvent sent{};
    std::optional<ToolEvent> waiting;
    bool tickRequested = false;
    bool over = false;  ///< No function of the gesture is called any more
    bool failed = false;
    xoj::util::AliveFlag alive;
};

/// The color and the width as of other tools, and the options of the script
class ScriptToolStyle final: public xoj::stylebar::ToolStyle {
public:
    void state(xoj::stylebar::StyleBarState& s, const xoj::stylebar::StyleContext& context,
               const Tool& tool) const override {
        xoj::stylebar::colorAndWidthStyle().state(s, context, tool);
        if (const auto own = script.lock()) {
            s.options = own->getOptions();
        }
    }
    void apply(const xoj::stylebar::StyleEdit& edit, const xoj::stylebar::StyleContext& context,
               Tool& tool) const override {
        xoj::stylebar::colorAndWidthStyle().apply(edit, context, tool);
    }

    std::weak_ptr<ToolScript> script;
};

class ScriptTool final: public xoj::canvastool::CanvasTool {
public:
    ScriptTool(const std::shared_ptr<ToolScript>& script, std::shared_ptr<const std::string> label):
            CanvasTool(script->definition().id, specOf(script->definition(), *label)),
            script(script),
            label(std::move(label)) {
        const ToolDefinition& def = script->definition();
        shown.icon = def.icon;
        shown.description = def.description;
        shown.group = def.group;
        shown.place = def.place;
        shown.accelerator = def.accelerator;
        shown.canvasKey = def.canvasKey;
        shown.toolbarButton = def.toolbar;
        if (!def.deviceButtons) {
            shown.buttonPlace = std::nullopt;
        }
        hasStyle = def.color || def.widths;
        bar.script = script;
        themed = def.cursor;
    }

    xoj::canvastool::ToolPresentation presentation() const override { return shown; }
    xoj::canvastool::ToolCursor cursor(const xoj::canvastool::CursorState&) const override { return themed; }

    const xoj::stylebar::ToolStyle* style() const override {
        const auto tool = script.lock();
        return hasStyle || (tool && !tool->getOptions().empty()) ? &bar : nullptr;
    }

    std::unique_ptr<InputHandler> createGesture(const xoj::canvastool::GestureContext& c) const override {
        return std::make_unique<ScriptGesture>(&c.control, c.page, script);
    }

private:
    static xoj::tool::ToolSpec specOf(const ToolDefinition& def, const std::string& label) {
        xoj::tool::ToolSpec spec;
        spec.displayName = label.c_str();
        spec.requiresClearedSelection = true;
        // One gesture, one page
        spec.singlePage = true;
        spec.acceptsOutOfPage = true;
        if (def.color) {
            spec.capabilities |= TOOL_CAP_COLOR;
            spec.defaultColor = *def.color;
        }
        if (def.widths) {
            spec.capabilities |= TOOL_CAP_SIZE;
            spec.defaultThickness = def.widths;
        }
        return spec;
    }

    std::weak_ptr<ToolScript> script;
    std::shared_ptr<const std::string> label;  ///< The spec points into it
    xoj::canvastool::ToolPresentation shown;
    AVAILABLECURSORS themed = CRSR_TCROSS;
    bool hasStyle = false;  ///< A color or a width, for the style bar
    ScriptToolStyle bar;
};

}  // namespace

std::unique_ptr<xoj::canvastool::CanvasTool> makeScriptTool(const std::shared_ptr<ToolScript>& script) {
    return std::make_unique<ScriptTool>(script, std::make_shared<const std::string>(script->definition().label));
}

}  // namespace xoj::plugin

#endif
