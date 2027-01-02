#include "ScriptPainter.h"

#ifdef ENABLE_PLUGINS

#include <chrono>   // for milliseconds
#include <string>   // for string
#include <utility>  // for move

#include "api/Common.h"         // for ScriptError
#include "control/Control.h"    // for Control
#include "gui/blocks/Colors.h"  // for namedColor
#include "model/Drawing.h"      // for Drawing

#include "Plugin.h"        // for Plugin, ScriptCall
#include "PreviewItems.h"  // for readPreview, ItemRules
#include "ShownText.h"     // for shownText

extern "C" {
#include <lua.h>
}

namespace xoj::plugin {
namespace {

constexpr auto DRAW_LIMIT = std::chrono::milliseconds(50);
constexpr size_t MAX_WORDS = 1000;

/// Per-drag table `g` held by the widget across setContent
struct ScriptDrag {
    const Plugin* plugin = nullptr;
    std::shared_ptr<const LuaFunction> table;
};

constexpr const char* DEVICE_NAMES[] = {"mouse", "pen", "eraser", "touch"};

Color colorOf(const GdkRGBA& c) {
    return Color(static_cast<uint8_t>(c.red * 255 + 0.5F), static_cast<uint8_t>(c.green * 255 + 0.5F),
                 static_cast<uint8_t>(c.blue * 255 + 0.5F));
}

ItemRules rulesFor(const blocks::AreaLook& look, const Drawing::Limits& limits) {
    ItemRules rules;
    rules.place = "drawing";
    rules.limits = limits;
    rules.font = look.font;
    rules.ink = colorOf(*blocks::namedColor("text", look.dark, look.highContrast));
    rules.colorByName = [&look](std::string_view name) -> std::optional<Color> {
        const auto color = blocks::namedColor(name, look.dark, look.highContrast);
        return color ? std::optional(colorOf(*color)) : std::nullopt;
    };
    return rules;
}

void setNumber(lua_State* L, const char* name, double value) {
    lua_pushnumber(L, value);
    lua_setfield(L, -2, name);
}
void setInt(lua_State* L, const char* name, int value) {
    lua_pushinteger(L, value);
    lua_setfield(L, -2, name);
}
void setFlag(lua_State* L, const char* name, bool value) {
    lua_pushboolean(L, value);
    lua_setfield(L, -2, name);
}

/// The argument `a` of draw(a)
void pushLook(lua_State* L, const blocks::AreaLook& look) {
    lua_createtable(L, 0, 6);
    setInt(L, "width", look.width);
    setInt(L, "height", look.height);
    lua_createtable(L, 0, 2);
    lua_pushstring(L, look.font.getName().c_str());
    lua_setfield(L, -2, "name");
    setNumber(L, "size", look.font.getSize());
    lua_setfield(L, -2, "font");
    setFlag(L, "dark", look.dark);
    setFlag(L, "highContrast", look.highContrast);
    setFlag(L, "reducedMotion", look.reducedMotion);
}

void pushPointerFields(lua_State* L, const blocks::AreaEvent& e) {
    setNumber(L, "x", e.x);
    setNumber(L, "y", e.y);
    setInt(L, "width", e.width);
    setInt(L, "height", e.height);
    lua_pushstring(L, DEVICE_NAMES[static_cast<size_t>(e.device)]);
    lua_setfield(L, -2, "device");
    setFlag(L, "shift", e.shift);
    setFlag(L, "control", e.control);
    setFlag(L, "alt", e.alt);
}

void pushDragTable(lua_State* L, const Plugin& plugin, const ScriptDrag* drag) {
    if (drag && drag->plugin == &plugin && drag->table) {
        drag->table->push(L);
    } else {
        lua_newtable(L);
    }
}

int pushDragArgs(lua_State* L, const Plugin& plugin, const blocks::AreaEvent& e, const ScriptDrag* drag) {
    lua_createtable(L, 0, 11);
    pushPointerFields(L, e);
    lua_createtable(L, 0, 2);
    setNumber(L, "x", e.startX);
    setNumber(L, "y", e.startY);
    lua_setfield(L, -2, "start");
    setNumber(L, "force", e.force);
    setInt(L, "clicks", e.clicks);
    pushDragTable(L, plugin, drag);
    return 2;
}

int pushCancelArgs(lua_State* L, const Plugin& plugin, const blocks::AreaEvent&, const ScriptDrag* drag) {
    pushDragTable(L, plugin, drag);
    return 1;
}

int pushHoverArgs(lua_State* L, const Plugin&, const blocks::AreaEvent& e, const ScriptDrag*) {
    lua_createtable(L, 0, 8);
    pushPointerFields(L, e);
    return 1;
}

int pushZoomArgs(lua_State* L, const Plugin&, const blocks::AreaEvent& e, const ScriptDrag*) {
    lua_createtable(L, 0, 7);
    setNumber(L, "x", e.x);
    setNumber(L, "y", e.y);
    setInt(L, "width", e.width);
    setInt(L, "height", e.height);
    setNumber(L, "factor", e.factor);
    setNumber(L, "dx", e.dx);
    setNumber(L, "dy", e.dy);
    return 1;
}

int pushKeyArgs(lua_State* L, const Plugin&, const blocks::AreaEvent& e, const ScriptDrag*) {
    lua_createtable(L, 0, 5);
    lua_pushlstring(L, e.key.data(), e.key.size());
    lua_setfield(L, -2, "key");
    setFlag(L, "shift", e.shift);
    setFlag(L, "repeated", e.repeated);
    setInt(L, "width", e.width);
    setInt(L, "height", e.height);
    return 1;
}

int pushTickArgs(lua_State* L, const Plugin&, const blocks::AreaEvent& e, const ScriptDrag*) {
    lua_pushnumber(L, e.dt);
    lua_createtable(L, 0, 2);
    setInt(L, "width", e.width);
    setInt(L, "height", e.height);
    return 2;
}

/// Table indexed by AreaHandler: one place for all input callbacks
struct HandlerSpec {
    std::shared_ptr<const LuaFunction> AreaFunctions::* fn;
    PluginCall kind;
    bool readOnly;
    bool wantsOverlay;
    int (*pushArgs)(lua_State*, const Plugin&, const blocks::AreaEvent&, const ScriptDrag*);
};

constexpr HandlerSpec HANDLERS[] = {
        {&AreaFunctions::press, PluginCall::GESTURE, true, true, pushDragArgs},
        {&AreaFunctions::move, PluginCall::GESTURE, true, true, pushDragArgs},
        {&AreaFunctions::release, PluginCall::COMMAND, false, false, pushDragArgs},
        {&AreaFunctions::cancel, PluginCall::GESTURE, true, false, pushCancelArgs},
        {&AreaFunctions::hover, PluginCall::GESTURE, true, true, pushHoverArgs},
        {&AreaFunctions::zoom, PluginCall::GESTURE, true, false, pushZoomArgs},
        {&AreaFunctions::key, PluginCall::COMMAND, false, false, pushKeyArgs},
        {&AreaFunctions::keyUp, PluginCall::GESTURE, true, false, pushKeyArgs},
        {&AreaFunctions::tick, PluginCall::GESTURE, true, false, pushTickArgs},
};

}  // namespace

ScriptPainter::ScriptPainter(Plugin& plugin, std::weak_ptr<const void> owner, AreaFunctions functions):
        plugin(plugin), owner(std::move(owner)), functions(std::move(functions)), bytes(plugin.getTextureBytes()) {}

std::shared_ptr<std::atomic<size_t>> ScriptPainter::textureBytes() const { return bytes; }

bool ScriptPainter::has(blocks::AreaHandler handler) const {
    return functions.*(HANDLERS[static_cast<size_t>(handler)].fn) != nullptr;
}

bool ScriptPainter::isAlive() const { return !owner.expired() && plugin.isAliveForCallbacks(); }

bool ScriptPainter::isFree() const { return !owner.expired() && plugin.isFreeForCallbacks(); }

bool ScriptPainter::isBlocked() const { return !owner.expired() && plugin.getControl()->isBlocked(); }

std::shared_ptr<const void> ScriptPainter::makeDrag() const {
    if (owner.expired()) {
        return nullptr;
    }
    lua_State* L = plugin.getLuaState();
    if (!L) {
        return nullptr;
    }
    lua_newtable(L);
    return std::make_shared<ScriptDrag>(ScriptDrag{&plugin, std::make_shared<const LuaFunction>(plugin, L)});
}

void ScriptPainter::reportError(const std::string& message) const {
    if (!owner.expired() && !message.empty()) {
        plugin.reportAgain(message);
    }
}

void ScriptPainter::note(const std::string& message) const {
    if (!owner.expired()) {
        g_message("Plugin \"%s\": %s", plugin.getName().c_str(), message.c_str());
    }
}

bool ScriptPainter::whenFree(std::function<void()> fn) const {
    return !owner.expired() && plugin.callWhenFree(std::move(fn));
}

std::optional<blocks::AreaDrawn> ScriptPainter::draw(const blocks::AreaLook& look) const {
    blocks::AreaDrawn drawn;
    if (owner.expired() || !functions.draw) {
        return drawn;
    }
    if (!plugin.isFreeForCallbacks()) {
        return std::nullopt;
    }
    const ItemRules rules = rulesFor(look, Drawing::AREA_LIMITS);

    std::string problem;
    ScriptCall call;
    call.kind = PluginCall::DRAW;
    call.limit = DRAW_LIMIT;
    call.readOnly = true;
    call.error = &problem;
    call.results = 2;
    call.arguments = [&look](lua_State* L) {
        pushLook(L, look);
        return 1;
    };
    call.result = [&](lua_State* L) {
        const int words = lua_gettop(L);
        const int items = words - 1;
        if (!lua_isnil(L, words)) {
            if (lua_type(L, words) != LUA_TSTRING) {
                throw ScriptError("draw returns the items and then what is to be seen, a text");
            }
            size_t length = 0;
            const char* text = lua_tolstring(L, words, &length);
            drawn.words = api::shownText(text, length, MAX_WORDS, true);
        }
        if (auto read = readPreview(L, items, rules)) {
            drawn.drawing = std::move(*read);
        }
    };
    const auto font = plugin.setDrawingFont(look.font);
    const bool ok = plugin.call(functions.draw, call);
    plugin.setDrawingFont(font);
    if (!ok) {
        drawn.drawing.reset();
        drawn.error = problem.empty() ? std::string("draw could not be run") : problem;
    }
    return drawn;
}

blocks::AreaCallResult ScriptPainter::call(blocks::AreaHandler handler, const blocks::AreaEvent& event,
                                           const std::shared_ptr<const void>& drag,
                                           const blocks::AreaLook& look) const {
    blocks::AreaCallResult out;
    if (owner.expired()) {
        out.ran = false;
        return out;
    }
    const HandlerSpec& spec = HANDLERS[static_cast<size_t>(handler)];
    const auto fn = functions.*(spec.fn);
    if (!fn || !plugin.isFreeForCallbacks()) {
        out.ran = false;
        return out;
    }
    const ItemRules rules = rulesFor(look, Drawing::PREVIEW_LIMITS);
    const auto* scriptDrag = static_cast<const ScriptDrag*>(drag.get());

    std::string problem;
    ScriptCall how;
    how.kind = spec.kind;
    how.limit = DRAW_LIMIT;
    how.readOnly = spec.readOnly;
    how.error = &problem;
    how.results = spec.wantsOverlay ? 1 : 0;
    how.arguments = [&](lua_State* L) { return spec.pushArgs(L, plugin, event, scriptDrag); };
    if (spec.wantsOverlay) {
        how.result = [&](lua_State* L) { out.overlay = readPreview(L, lua_gettop(L), rules); };
    }
    const auto font = plugin.setDrawingFont(look.font);
    const bool ok = plugin.call(fn, how);
    plugin.setDrawingFont(font);
    if (!ok) {
        if (problem.empty()) {
            out.ran = false;
        } else if (owner.expired()) {
            // The callback removed its own panel and then failed: report while the plugin is still alive on stack
            out.ok = false;
            if (plugin.isAliveForCallbacks()) {
                plugin.reportAgain(problem);
            }
        } else {
            out.ok = false;
            out.error = std::move(problem);
        }
    }
    return out;
}

}  // namespace xoj::plugin

#endif
