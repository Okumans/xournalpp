#include "ScriptPainter.h"

#ifdef ENABLE_PLUGINS

#include <chrono>   // for milliseconds
#include <string>   // for string
#include <utility>  // for move

#include "api/Common.h"         // for ScriptError
#include "gui/blocks/Colors.h"  // for namedColor
#include "model/Drawing.h"      // for Drawing

#include "Plugin.h"        // for Plugin, ScriptCall
#include "PreviewItems.h"  // for readDrawing, ItemRules
#include "ShownText.h"     // for shownText

extern "C" {
#include <lua.h>
}

namespace xoj::plugin {
namespace {

constexpr auto DRAW_LIMIT = std::chrono::milliseconds(50);
constexpr size_t MAX_WORDS = 1000;

Color colorOf(const GdkRGBA& c) {
    return Color(static_cast<uint8_t>(c.red * 255 + 0.5F), static_cast<uint8_t>(c.green * 255 + 0.5F),
                 static_cast<uint8_t>(c.blue * 255 + 0.5F));
}

/// The argument `a`
void pushLook(lua_State* L, const blocks::AreaLook& look) {
    lua_createtable(L, 0, 6);
    const auto number = [L](const char* name, double value) {
        lua_pushnumber(L, value);
        lua_setfield(L, -2, name);
    };
    const auto truth = [L](const char* name, bool value) {
        lua_pushboolean(L, value);
        lua_setfield(L, -2, name);
    };
    lua_pushinteger(L, look.width);
    lua_setfield(L, -2, "width");
    lua_pushinteger(L, look.height);
    lua_setfield(L, -2, "height");
    lua_createtable(L, 0, 2);
    lua_pushstring(L, look.font.getName().c_str());
    lua_setfield(L, -2, "name");
    number("size", look.font.getSize());
    lua_setfield(L, -2, "font");
    truth("dark", look.dark);
    truth("highContrast", look.highContrast);
    truth("reducedMotion", look.reducedMotion);
}

}  // namespace

ScriptPainter::ScriptPainter(Plugin& plugin, std::weak_ptr<const void> owner,
                             std::shared_ptr<const LuaFunction> function):
        plugin(plugin), owner(std::move(owner)), function(std::move(function)), bytes(plugin.getTextureBytes()) {}

std::shared_ptr<std::atomic<size_t>> ScriptPainter::textureBytes() const { return bytes; }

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
    if (owner.expired()) {
        return drawn;
    }
    if (!plugin.isFreeForCallbacks()) {
        return std::nullopt;
    }
    ItemRules rules;
    rules.place = "drawing";
    rules.limits = Drawing::AREA_LIMITS;
    rules.font = look.font;
    rules.ink = colorOf(*blocks::namedColor("text", look.dark, look.highContrast));
    rules.colorByName = [&look](std::string_view name) -> std::optional<Color> {
        const auto color = blocks::namedColor(name, look.dark, look.highContrast);
        return color ? std::optional(colorOf(*color)) : std::nullopt;
    };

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
    const bool ok = plugin.call(function, call);
    plugin.setDrawingFont(font);
    if (!ok) {
        drawn.drawing.reset();
        drawn.error = problem.empty() ? std::string("draw could not be run") : problem;
    }
    return drawn;
}

}  // namespace xoj::plugin

#endif
