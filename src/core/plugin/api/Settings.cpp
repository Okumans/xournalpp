/*
 * Xournal++
 *
 * Lua API, module xoj.settings: values which a plugin keeps between starts
 *
 * @license GNU GPLv2 or later
 */

#include "config-features.h"  // for ENABLE_PLUGINS

#ifdef ENABLE_PLUGINS

#include <algorithm>  // for find, sort
#include <cmath>      // for isfinite
#include <cstdint>    // for int64_t
#include <optional>   // for optional
#include <string>     // for string, to_string
#include <utility>    // for move
#include <vector>     // for vector

#include <glib.h>  // for g_warning

#include "control/Control.h"            // for Control
#include "control/events/AppEvents.h"   // for AppEvents
#include "control/settings/Settings.h"  // for Settings
#include "plugin/Plugin.h"              // for Plugin
#include "plugin/PluginSettings.h"      // for PluginSettings
#include "util/Json.h"                  // for Value, parse, write

#include "Common.h"
#include "Tables.h"

namespace {

using xoj::plugin::PluginSettings;
namespace json = xoj::json;

/**
 * Turns a value of a script into JSON. Raises no Lua error and runs no code of the script: tables are read without
 * their metatables. Stops at the first thing which cannot be stored.
 */
class Converter {
public:
    explicit Converter(lua_State* L): L(L) {}

    bool convert(int index, json::Value& out, size_t depth = 0) {
        switch (lua_type(L, index)) {
            case LUA_TBOOLEAN:
                out.data = lua_toboolean(L, index) != 0;
                return spend(1);
            case LUA_TNUMBER:
                if (lua_isinteger(L, index)) {
                    out.data = static_cast<int64_t>(lua_tointeger(L, index));
                } else if (const double d = lua_tonumber(L, index); std::isfinite(d)) {
                    out.data = d;
                } else {
                    return fail("NaN and infinity cannot be stored");
                }
                return spend(1);
            case LUA_TSTRING: {
                std::string text;
                if (!string(index, text)) {
                    return false;
                }
                out.data = std::move(text);
                return true;
            }
            case LUA_TTABLE:
                return table(index, out, depth + 1);
            default:
                return fail(std::string("a ") + luaL_typename(L, index) + " cannot be stored");
        }
    }

    std::string problem;

private:
    bool fail(std::string what) {
        problem = std::move(what);
        return false;
    }

    /// Each value takes at least a byte: so a table which holds the same tables many times ends soon
    bool spend(size_t bytes) {
        if (bytes > budget) {
            return fail("it is larger than " + std::to_string(PluginSettings::MAX_VALUE_BYTES / 1024) + " KB");
        }
        budget -= bytes;
        return true;
    }

    bool string(int index, std::string& out) {
        size_t length = 0;
        const char* text = lua_tolstring(L, index, &length);
        if (!spend(1 + length)) {
            return false;
        }
        out.assign(text, length);
        return json::isUtf8(out) || fail("a text is not valid UTF-8");
    }

    bool table(int index, json::Value& out, size_t depth) {
        if (depth > json::MAX_DEPTH) {
            return fail("tables are nested more than " + std::to_string(json::MAX_DEPTH) + " deep");
        }
        const void* self = lua_topointer(L, index);
        if (std::find(path.begin(), path.end(), self) != path.end()) {
            return fail("a table contains itself");
        }
        if (!spend(1) || !lua_checkstack(L, 4)) {
            return problem.empty() ? fail("there is no memory left") : false;
        }
        path.push_back(self);
        index = lua_absindex(L, index);

        std::vector<std::pair<lua_Integer, json::Value>> numbered;
        json::Object named;
        lua_pushnil(L);
        while (lua_next(L, index) != 0) {
            json::Value value;
            if (!convert(-1, value, depth)) {
                return false;  // What is left on the stack goes away with the error
            }
            if (lua_type(L, -2) == LUA_TSTRING) {
                std::string name;
                if (!string(-2, name)) {
                    return false;
                }
                named.push_back({std::move(name), std::move(value)});
            } else if (lua_isinteger(L, -2)) {
                numbered.emplace_back(lua_tointeger(L, -2), std::move(value));
            } else {
                return fail("the keys of a table must be texts or whole numbers");
            }
            lua_pop(L, 1);
        }
        path.pop_back();

        if (!numbered.empty() && !named.empty()) {
            return fail("a table has both numbers and texts as keys");
        }
        if (!numbered.empty()) {
            json::Array array(numbered.size());
            for (auto& [key, value]: numbered) {
                // The keys differ: they are 1 to n exactly if all are between these
                if (key < 1 || static_cast<size_t>(key) > array.size()) {
                    return fail("a list has gaps, or a key below 1: its keys must be 1, 2, 3 and so on");
                }
                array[static_cast<size_t>(key) - 1] = std::move(value);
            }
            out.data = std::move(array);
        } else {
            // lua_next() has no fixed order: the same table must give the same text
            std::sort(named.begin(), named.end(), [](const auto& a, const auto& b) { return a.name < b.name; });
            out.data = std::move(named);
        }
        return true;
    }

    lua_State* L;
    std::vector<const void*> path;  ///< The tables which are being read
    size_t budget = PluginSettings::MAX_VALUE_BYTES;
};

/// The stack must have room for 3 * MAX_DEPTH values
void push(lua_State* L, const json::Value& value) {
    if (const auto* b = std::get_if<bool>(&value.data)) {
        lua_pushboolean(L, *b);
    } else if (const auto* i = std::get_if<int64_t>(&value.data)) {
        lua_pushinteger(L, static_cast<lua_Integer>(*i));
    } else if (const auto* d = std::get_if<double>(&value.data)) {
        lua_pushnumber(L, *d);
    } else if (const auto* s = std::get_if<std::string>(&value.data)) {
        lua_pushlstring(L, s->data(), s->size());
    } else if (const auto* array = std::get_if<json::Array>(&value.data)) {
        lua_newtable(L);
        lua_Integer n = 0;
        for (const json::Value& element: *array) {
            push(L, element);
            lua_rawseti(L, -2, ++n);
        }
    } else if (const auto* object = std::get_if<json::Object>(&value.data)) {
        lua_newtable(L);
        for (const json::Member& member: *object) {
            lua_pushlstring(L, member.name.data(), member.name.size());
            push(L, member.value);
            lua_rawset(L, -3);
        }
    } else {
        lua_pushnil(L);
    }
}

PluginSettings settingsOf(lua_State* L) {
    Plugin* plugin = Plugin::getPluginFromLua(L);
    return PluginSettings(*plugin->getControl()->getSettings(), plugin->getId());
}

const char* checkName(lua_State* L) {
    size_t length = 0;
    const char* name = luaL_checklstring(L, 1, &length);
    if (!PluginSettings::isName({name, length})) {
        luaL_error(L, "A name of a setting is a text of 1 to %d bytes of valid text",
                   static_cast<int>(PluginSettings::MAX_NAME_BYTES));
    }
    return name;
}

void noteChange(lua_State* L, const char* name) {
    Plugin* plugin = Plugin::getPluginFromLua(L);
    plugin->getControl()->getEvents().noteSetting(plugin->getId(), name);
}

}  // namespace

/**
 * Reads a setting of this plugin, see xoj.settings.set. Each call gives a new table.
 *
 * @param name string
 * @return any the value, or nil if there is none. If the stored text is broken, nil and what is wrong with it; it stays
 * as it is until the plugin sets or removes the setting.
 *
 * Example: local width = xoj.settings.get("width") or 100
 */
static int applib_settingsGet(lua_State* L) {
    lua_settop(L, 1);
    const char* name = checkName(L);
    // Before there are objects: this may raise a Lua error
    luaL_checkstack(L, static_cast<int>(3 * json::MAX_DEPTH + 4), "too deeply nested");

    const std::optional<std::string> text = settingsOf(L).get(name);
    if (!text) {
        lua_pushnil(L);
        return 1;
    }
    std::string error;
    const std::optional<json::Value> value = json::parse(*text, &error);
    if (!value) {
        g_warning("Plugin \"%s\": the stored setting \"%s\" is broken: %s",
                  Plugin::getPluginFromLua(L)->getId().c_str(), name, error.c_str());
        lua_pushnil(L);
        lua_pushfstring(L, "the stored setting \"%s\" is broken: %s", name, error.c_str());
        return 2;
    }
    push(L, *value);
    return 1;
}

/**
 * Keeps a value under a name, also after Xournal++ is closed. Only this plugin sees it: it is found again by the id of
 * the plugin ("id=" in plugin.ini, else the name of its folder), also after it was switched off or not installed.
 *
 * A value is a text of valid UTF-8, a number (whole numbers stay whole numbers), true or false, or a table of these:
 * either a list (keys 1, 2, 3 and so on without gaps) or a table with texts as keys, nested at most 32 deep. Metatables
 * are not kept, and an empty table is read back as an empty table. Not stored: nil (see xoj.settings.remove),
 * functions, userdata, tables which contain themselves, NaN and infinity. A value may take up to 64 KB, as JSON text,
 * and all settings of a plugin 1 MB; larger data belongs into a file, see app.getFolder().
 *
 * @param name string 1 to 128 bytes of valid text
 * @param value any
 *
 * Example: xoj.settings.set("recent", { "a.pdf", "b.pdf" })
 */
static int applib_settingsSet(lua_State* L) {
    lua_settop(L, 2);
    const char* name = checkName(L);
    luaL_argcheck(L, !lua_isnil(L, 2), 2, "nil cannot be stored: use xoj.settings.remove(name)");
    bool changed = false;
    bool failed = false;
    {  // lua_error() skips destructors
        json::Value value;
        Converter converter(L);
        std::string problem;
        if (!converter.convert(2, value)) {
            problem = converter.problem;
        } else if (const auto text = json::write(value); !text) {
            problem = "it cannot be written";
        } else {
            switch (settingsOf(L).set(name, *text)) {
                case PluginSettings::Result::CHANGED:
                    changed = true;
                    break;
                case PluginSettings::Result::UNCHANGED:
                    break;
                case PluginSettings::Result::TOO_LARGE:
                    problem = "all settings of a plugin together may take 1 MB, and one value 64 KB";
                    break;
                case PluginSettings::Result::BAD_PLUGIN_ID:
                    problem = "the name of the folder of the plugin is not valid text: add \"id=\" to its plugin.ini";
                    break;
            }
        }
        if (!problem.empty()) {
            luaL_where(L, 1);
            lua_pushfstring(L, "The setting \"%s\" cannot be stored: %s", name, problem.c_str());
            lua_concat(L, 2);
            failed = true;
        }
    }
    if (failed) {
        return lua_error(L);
    }
    if (changed) {
        noteChange(L, name);
    }
    return 0;
}

/**
 * Forgets a setting.
 *
 * @param name string
 * @return boolean whether there was one
 *
 * Example: xoj.settings.remove("recent")
 */
static int applib_settingsRemove(lua_State* L) {
    lua_settop(L, 1);
    const char* name = checkName(L);
    const bool removed = settingsOf(L).remove(name);
    if (removed) {
        noteChange(L, name);
    }
    lua_pushboolean(L, removed);
    return 1;
}

/**
 * The names of all settings of this plugin, sorted.
 *
 * @return string[]
 *
 * Example: for _, name in ipairs(xoj.settings.names()) do print(name) end
 */
static int applib_settingsNames(lua_State* L) {
    lua_newtable(L);
    lua_Integer n = 0;
    for (const std::string& name: settingsOf(L).names()) {
        lua_pushlstring(L, name.data(), name.size());
        lua_rawseti(L, -2, ++n);
    }
    return 1;
}

const xoj::plugin::api::ApiReg xoj::plugin::api::settingsFunctions[] = {{"get", applib_settingsGet},
                                                                        {"set", applib_settingsSet},
                                                                        {"remove", applib_settingsRemove},
                                                                        {"names", applib_settingsNames},
                                                                        {nullptr, nullptr}};

#endif
