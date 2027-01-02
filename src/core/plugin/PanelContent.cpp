/*
 * Xournal++
 *
 * Lua API: reads the rows of a list and the blocks of a panel
 *
 * @license GNU GPLv2 or later
 */

#include "PanelContent.h"

#ifdef ENABLE_PLUGINS

#include <algorithm>      // for min
#include <chrono>         // for milliseconds
#include <string_view>    // for string_view
#include <unordered_map>  // for unordered_map
#include <unordered_set>  // for unordered_set
#include <utility>        // for move
#include <variant>        // for holds_alternative

#include "api/Common.h"
#include "api/Forms.h"               // for lengthOfList, makeCheck
#include "api/Tables.h"              // for toDocumentTarget, toImage
#include "control/Control.h"         // for Control
#include "gui/blocks/BlockReader.h"  // for BlockSource, readContent
#include "gui/form/Field.h"          // for FormError, Field
#include "model/Drawing.h"           // for Drawing
#include "plugin/LuaJson.h"          // for pushJson, JSON_STACK
#include "plugin/Plugin.h"           // for Plugin, LuaFunction
#include "util/StringUtils.h"        // for StringUtils

#include "ScriptPainter.h"  // for ScriptPainter
#include "ShownText.h"      // for shownText

namespace {

using xoj::form::FormError;
using xoj::gui::ListRow;
using xoj::plugin::ScriptError;
using xoj::plugin::api::findIcon;
using xoj::plugin::api::shownText;

constexpr size_t MAX_LETTERS = 1000;  ///< Of a text of a row

std::string nameOfType(const char* name) { return "\"" + std::string(name) + "\""; }

/// Reads the rows. Runs no code of the script
class RowReader {
public:
    RowReader(lua_State* L, const Plugin& plugin, bool canToggle, const char* owner, const std::string& where):
            L(L), plugin(plugin), canToggle(canToggle), owner(owner), where(where) {}

    /// The table on top of the stack. @param n its number
    void read(size_t n) {
        number = n;
        row = {};
        target = {};
        const int table = lua_gettop(L);
        if (!lua_istable(L, table)) {
            throw ScriptError(where + "row " + std::to_string(n) + " is not a table");
        }
        // First, for the other messages
        lua_pushliteral(L, "id");
        lua_rawget(L, table);
        row.id = xoj::plugin::api::readId(L, -1);
        if (row.id.empty()) {
            const int type = lua_type(L, -1);
            throw fail(type == LUA_TNIL || type == LUA_TSTRING ? "needs an \"id\", which is a text or a whole number" :
                                                                 "\"id\" must be a text or a whole number");
        }
        lua_pop(L, 1);

        bool hasLabel = false;
        lua_pushnil(L);
        while (lua_next(L, table) != 0) {
            // Also: turning a number into a text would confuse lua_next()
            if (lua_type(L, -2) != LUA_TSTRING) {
                throw fail("has a value without a name");
            }
            size_t keyLength = 0;
            const char* keyText = lua_tolstring(L, -2, &keyLength);
            const std::string_view key(keyText, keyLength);  // With what follows a zero byte
            if (key == "label") {
                row.label = readText("label");
                hasLabel = true;
            } else if (key == "description") {
                row.description = readText("description");
            } else if (key == "suffix") {
                row.suffix = readText("suffix");
            } else if (key == "icon") {
                row.icon = readIcon();
            } else if (key == "checked") {
                if (!lua_isboolean(L, -1)) {
                    throw fail("\"checked\" must be true or false");
                }
                if (!canToggle) {
                    throw fail(std::string("\"checked\" needs the function \"toggle\" of the ") + owner);
                }
                row.checked = lua_toboolean(L, -1);
            } else if (key == "target") {
                try {
                    target = xoj::plugin::api::toDocumentTarget(L, -1);
                } catch (const ScriptError& e) {
                    throw fail(std::string("\"target\": ") + e.what());
                }
                if (std::holds_alternative<std::monostate>(target)) {
                    throw fail("\"target\" must be a page, a layer or an element");
                }
            } else if (key != "id" && key != "data") {
                throw fail("unknown field \"" + xoj::blocks::BlockReader::shortened(std::string(key)) + "\"");
            }
            lua_pop(L, 1);
        }
        if (!hasLabel) {
            throw fail("needs a \"label\"");
        }
    }

    ListRow row;
    DocumentTarget target;

    ScriptError fail(const std::string& problem) const {
        return ScriptError(where + "row " + std::to_string(number) +
                           (row.id.empty() ? "" : " (" + xoj::blocks::BlockReader::shortened(row.id) + ")") + ": " +
                           problem);
    }

private:
    std::string readText(const char* key) const {
        const int type = lua_type(L, -1);
        if (type != LUA_TSTRING && type != LUA_TNUMBER) {
            throw fail(nameOfType(key) + " must be a text");
        }
        size_t length = 0;
        const char* text = lua_tolstring(L, -1, &length);  // The copy of a number on the stack becomes a text
        return shownText(text, length, MAX_LETTERS, false);
    }
    std::string readIcon() {
        if (lua_type(L, -1) != LUA_TSTRING) {
            throw fail("\"icon\" must be a text");
        }
        const std::string name = lua_tostring(L, -1);
        const auto known = icons.find(name);
        if (known != icons.end()) {
            return known->second;
        }
        return icons.emplace(name, findIcon(plugin, name, fail("").what())).first->second;
    }

    lua_State* L;
    const Plugin& plugin;
    const bool canToggle;
    const char* owner;
    const std::string where;
    size_t number = 0;
    std::unordered_map<std::string, std::string> icons;  ///< Looking for a file in each row would take long
};

/// What a function of a block calls
class ScriptAction final: public xoj::blocks::Action {
public:
    ScriptAction(Plugin& plugin, std::weak_ptr<const void> owner, std::shared_ptr<const LuaFunction> function):
            plugin(plugin), owner(std::move(owner)), function(std::move(function)) {}

    bool call(const Call& how) const override {
        if (owner.expired()) {
            return true;
        }
        const xoj::json::Object values = how.values;
        std::optional<xoj::json::Value> value;
        if (how.value) {
            value = *how.value;
        }
        const auto arguments = [values, value](lua_State* L) {
            luaL_checkstack(L, xoj::plugin::JSON_STACK + 2, nullptr);
            if (value) {
                xoj::plugin::pushJson(L, *value);
            }
            xoj::plugin::pushJson(L, {values});
            return value ? 2 : 1;
        };
        if (!how.isChange) {
            return plugin.callForUser(function, arguments);
        }
        std::string problem;
        ScriptCall call;
        call.kind = PluginCall::COMMAND;
        call.arguments = arguments;
        call.limit = CHANGE_LIMIT;
        call.error = &problem;
        const bool ok = plugin.call(function, call);
        if (!ok && how.tellError && !problem.empty()) {
            plugin.reportAgain(problem);
        }
        return ok;
    }

    bool postpone(std::function<void()> later) const override {
        if (!plugin.getControl()->isBlocked()) {
            return false;
        }
        plugin.getControl()->runWhenUnblocked(std::move(later));
        return true;
    }

private:
    static constexpr auto CHANGE_LIMIT = std::chrono::milliseconds(200);

    Plugin& plugin;
    const std::weak_ptr<const void> owner;
    const std::shared_ptr<const LuaFunction> function;
};

constexpr size_t MAX_FIELD_BYTES = 256 * 1024;

/// A table of a script, which stays where it is on the stack while this is there. Runs no code of the script
class LuaBlockSource final: public xoj::blocks::BlockSource {
public:
    /// @param pushed whether the table is popped with this
    LuaBlockSource(lua_State* L, int index, Plugin& plugin, std::weak_ptr<const void> owner, bool pushed):
            L(L), index(lua_absindex(L, index)), plugin(plugin), owner(std::move(owner)), pushed(pushed) {}
    ~LuaBlockSource() override {
        if (pushed) {
            lua_settop(L, index - 1);
        }
    }

    std::optional<std::string> takeString(std::string_view name) override {
        const int type = take(name);
        if (type == LUA_TNIL) {
            return std::nullopt;
        }
        if (type != LUA_TSTRING) {
            throw wrong(name, "a text");
        }
        return popString();
    }

    std::optional<std::string> takeText(std::string_view name, size_t maxLetters, bool keepLines) override {
        const int type = take(name);
        if (type == LUA_TNIL) {
            return std::nullopt;
        }
        if (type != LUA_TSTRING && type != LUA_TNUMBER) {
            throw wrong(name, "a text");
        }
        const std::string text = popString();
        return shownText(text.data(), text.size(), maxLetters, keepLines);
    }

    std::optional<double> takeNumber(std::string_view name) override {
        const int type = take(name);
        if (type == LUA_TNIL) {
            return std::nullopt;
        }
        if (type != LUA_TNUMBER) {
            throw wrong(name, "a number");
        }
        const double value = lua_tonumber(L, -1);
        lua_pop(L, 1);
        return value;
    }

    std::shared_ptr<const xoj::blocks::AreaPainter> takePainter() override {
        xoj::plugin::AreaFunctions functions;
        functions.draw = takeFunction("draw");
        functions.press = takeFunction("press");
        functions.move = takeFunction("move");
        functions.release = takeFunction("release");
        functions.cancel = takeFunction("cancel");
        functions.hover = takeFunction("hover");
        functions.zoom = takeFunction("zoom");
        functions.key = takeFunction("key");
        functions.keyUp = takeFunction("keyUp");
        functions.tick = takeFunction("tick");
        return functions.draw ? std::make_shared<xoj::plugin::ScriptPainter>(plugin, owner, std::move(functions)) :
                                nullptr;
    }

    std::optional<bool> takeBool(std::string_view name) override {
        const int type = take(name);
        if (type == LUA_TNIL) {
            return std::nullopt;
        }
        if (type != LUA_TBOOLEAN) {
            throw wrong(name, "true or false");
        }
        const bool value = lua_toboolean(L, -1);
        lua_pop(L, 1);
        return value;
    }

    std::optional<xoj::blocks::Picture> takeImage(std::string_view name) override {
        if (take(name) == LUA_TNIL) {
            return std::nullopt;
        }
        auto* image = xoj::plugin::api::toImage(L, -1);
        if (!image) {
            throw wrong(name, "a picture, from xoj.image()");
        }
        // Held by the block, also if the script lets the picture go
        xoj::blocks::Picture picture;
        try {
            picture = {xoj::plugin::api::decodingOf(L, *image)};
        } catch (const ScriptError& e) {
            throw FormError(e.what());
        }
        lua_pop(L, 1);
        return picture;
    }

    std::optional<std::string> takeId() override {
        if (take("id") == LUA_TNIL) {
            return std::nullopt;
        }
        std::string id = xoj::plugin::api::readId(L, -1);
        if (id.empty() && lua_type(L, -1) != LUA_TSTRING) {
            throw wrong("id", "a text or a whole number");
        }
        lua_pop(L, 1);
        return id;
    }

    std::shared_ptr<const xoj::blocks::Action> takeAction(std::string_view name) override {
        auto function = takeFunction(name);
        return function ? std::make_shared<ScriptAction>(plugin, owner, std::move(function)) : nullptr;
    }

    std::function<std::string(const xoj::json::Value&, const xoj::json::Object&)> takeCheck(
            std::string_view name) override {
        auto function = takeFunction(name);
        if (!function) {
            return {};
        }
        return [check = xoj::plugin::api::makeCheck(plugin, std::move(function)), owner = owner](
                       const xoj::json::Value& value, const xoj::json::Object& values) {
            return owner.expired() ? std::string() : check(value, values);
        };
    }

    std::function<void(const xoj::form::PickedFile&)> pickedFiles() override {
        return [&plugin = plugin, owner = owner](const xoj::form::PickedFile& file) {
            if (!owner.expired()) {
                plugin.allowPicture(file);
            }
        };
    }

    xoj::json::Object takeRest() override {
        const int top = lua_gettop(L);
        lua_newtable(L);
        lua_pushnil(L);
        while (lua_next(L, index) != 0) {
            // What is no data stays unknown: a function, a key which is a number
            if (lua_type(L, -2) != LUA_TSTRING || lua_isfunction(L, -1)) {
                lua_pop(L, 1);
                continue;
            }
            size_t length = 0;
            const char* text = lua_tolstring(L, -2, &length);
            if (!taken.emplace(text, length).second) {
                lua_pop(L, 1);
                continue;
            }
            lua_pushvalue(L, -2);
            lua_insert(L, -2);
            lua_rawset(L, top + 1);
        }
        std::string problem;
        auto data = xoj::plugin::toJsonValue(L, top + 1, MAX_FIELD_BYTES, problem);
        lua_settop(L, top);
        if (!data) {
            throw FormError(problem);
        }
        auto* object = std::get_if<xoj::json::Object>(&data->data);
        return object ? std::move(*object) : xoj::json::Object();
    }

    std::optional<std::string> settingName() const override {
        if (lua_type(L, index) != LUA_TSTRING) {
            return std::nullopt;
        }
        size_t length = 0;
        const char* name = lua_tolstring(L, index, &length);
        return std::string(name, length);
    }

    std::optional<xoj::blocks::FieldPart> takeSetting(const std::string& name) override {
        const auto group = plugin.findGroupOf(name);
        if (!group || !group->inPreferences) {
            return std::nullopt;
        }
        const xoj::form::FormField* entry = group->find(name);
        xoj::blocks::FieldPart part;
        part.spec.field = entry->field;
        const std::weak_ptr<const PluginFieldGroup> weak = group;
        const std::shared_ptr<const xoj::form::Field> field = entry->field;
        Plugin& of = plugin;
        part.spec.check = [&of, weak, field, owner = owner](const xoj::json::Value& value, const xoj::json::Object&) {
            const auto now = weak.lock();
            return now && !owner.expired() ? of.findRefusal(*now, *field, value) : std::string();
        };
        part.store = [&of, field, owner = owner](const xoj::json::Value& value, const xoj::form::PickedFile* picked) {
            return owner.expired() ? std::string() : of.storeFieldValue(*field, value, picked);
        };
        part.stored = plugin.getFieldValue(*field);
        part.control = "setting " + name;
        return part;
    }

    std::optional<std::string> takeIcon(std::string_view name) override {
        const auto icon = takeString(name);
        if (!icon) {
            return std::nullopt;
        }
        try {
            return findIcon(plugin, *icon, "");
        } catch (const ScriptError& e) {
            throw FormError(e.what());
        }
    }

    std::optional<size_t> countItems(std::string_view name) override {
        if (take(name) == LUA_TNIL) {
            return std::nullopt;
        }
        const auto count = xoj::plugin::api::lengthOfList(L, -1);
        lua_pop(L, 1);
        if (!count) {
            throw FormError("\"" + std::string(name) + "\" must be a list of tables, with the keys 1, 2, 3 and so on");
        }
        return count;
    }

    std::unique_ptr<xoj::blocks::BlockSource> item(std::string_view name, size_t at) override {
        luaL_checkstack(L, 8, nullptr);
        take(name);
        lua_rawgeti(L, -1, static_cast<lua_Integer>(at + 1));
        lua_remove(L, -2);
        auto source = std::make_unique<LuaBlockSource>(L, -1, plugin, owner, true);
        if (!lua_istable(L, -1)) {
            throw FormError("it is not a table");
        }
        return source;
    }

    void takeRows(xoj::blocks::ListSpec& list, size_t most) override {
        xoj::plugin::ListFunctions functions{takeFunction("run"), takeFunction("toggle")};
        xoj::plugin::api::ScriptRowData data;
        if (const int type = take("rows"); type != LUA_TNIL) {
            if (!xoj::plugin::api::lengthOfList(L, -1)) {
                throw FormError("\"rows\" must be a list of tables, with the keys 1, 2, 3 and so on");
            }
            try {
                data = xoj::plugin::api::readRows(L, lua_gettop(L), plugin, functions.toggle != nullptr, "list", "",
                                                  most);
            } catch (const ScriptError& e) {
                throw FormError(e.what());
            }
            lua_pop(L, 1);
        }
        std::vector<std::string> ids;
        ids.reserve(data.rows.size());
        for (const ListRow& row: data.rows) {
            ids.push_back(row.id);
        }
        list.rows = std::move(data.rows);
        list.notShown = data.notShown;
        list.actions = std::make_shared<xoj::plugin::ScriptRows>(plugin, owner, std::move(functions), ids,
                                                                 std::move(data.targets), std::move(data.tables));
    }

    size_t countChildren() override {
        size_t count = 0;
        lua_Integer highest = 0;
        lua_pushnil(L);
        while (lua_next(L, index) != 0) {
            lua_pop(L, 1);
            if (lua_type(L, -1) == LUA_TSTRING) {
                continue;
            }
            const lua_Integer key = lua_isinteger(L, -1) ? lua_tointeger(L, -1) : 0;
            if (key < 1) {
                throw FormError("the blocks must have the keys 1, 2, 3 and so on");
            }
            highest = std::max(highest, key);
            ++count;
        }
        if (static_cast<size_t>(highest) != count) {
            throw FormError("the blocks must have the keys 1, 2, 3 and so on");
        }
        children = true;
        return count;
    }

    std::unique_ptr<xoj::blocks::BlockSource> child(size_t at) override {
        luaL_checkstack(L, 8, nullptr);
        lua_rawgeti(L, index, static_cast<lua_Integer>(at + 1));
        auto source = std::make_unique<LuaBlockSource>(L, -1, plugin, owner, true);
        if (!lua_istable(L, -1) && lua_type(L, -1) != LUA_TSTRING) {
            throw FormError("a block is a table");
        }
        return source;
    }

    std::optional<std::string> unknownOption() const override {
        std::optional<std::string> unknown;
        lua_pushnil(L);
        while (lua_next(L, index) != 0) {
            lua_pop(L, 1);
            if (lua_type(L, -1) == LUA_TSTRING) {
                size_t length = 0;
                const char* text = lua_tolstring(L, -1, &length);
                if (std::string name(text, length); !taken.contains(name)) {
                    unknown = std::move(name);
                }
            } else if (!children) {
                unknown = lua_isinteger(L, -1) ? std::to_string(lua_tointeger(L, -1)) : "?";
            }
            if (unknown) {
                lua_pop(L, 1);
                break;
            }
        }
        return unknown;
    }

private:
    /// Pushes the option and notes that it is known. @return its type; nil is not left on the stack
    int take(std::string_view name) {
        taken.emplace(name);
        lua_pushlstring(L, name.data(), name.size());
        const int type = lua_rawget(L, index);
        if (type == LUA_TNIL) {
            lua_pop(L, 1);
        }
        return type;
    }
    std::string popString() {
        size_t length = 0;
        const char* text = lua_tolstring(L, -1, &length);
        std::string value(text, length);
        lua_pop(L, 1);
        return value;
    }
    static FormError wrong(std::string_view name, const char* what) {
        return FormError("\"" + std::string(name) + "\" must be " + what);
    }
    std::shared_ptr<const LuaFunction> takeFunction(std::string_view name) {
        const int type = take(name);
        if (type == LUA_TNIL) {
            return nullptr;
        }
        if (type != LUA_TFUNCTION) {
            throw wrong(name, "a function");
        }
        return std::make_shared<const LuaFunction>(plugin, L);  // Takes it from the stack
    }

    lua_State* L;
    const int index;
    Plugin& plugin;
    const std::weak_ptr<const void> owner;
    const bool pushed;
    bool children = false;
    std::unordered_set<std::string> taken;
};

}  // namespace

std::string xoj::plugin::api::readId(lua_State* L, int index) {
    if (lua_type(L, index) == LUA_TSTRING) {
        size_t length = 0;
        const char* id = lua_tolstring(L, index, &length);
        return {id, length};
    }
    int isWhole = false;
    const lua_Integer id = lua_type(L, index) == LUA_TNUMBER ? lua_tointegerx(L, index, &isWhole) : 0;
    return isWhole ? std::to_string(id) : std::string();
}

std::string xoj::plugin::api::findIcon(const Plugin& plugin, const std::string& name, const std::string& where) {
    if (!StringUtils::endsWith(name, ".svg") && !StringUtils::endsWith(name, ".png")) {
        if (name.find('/') != std::string::npos || name.find('\\') != std::string::npos) {
            throw ScriptError(where + "\"icon\" is the name of an icon, or an image (.svg or .png) of the plugin");
        }
        return name;
    }
    std::string file = plugin.findImage(name);
    if (file.empty()) {
        throw ScriptError(where + "there is no image \"" + name + "\" in the folder of the plugin");
    }
    return file;
}

xoj::plugin::api::ScriptRowData xoj::plugin::api::readRows(lua_State* L, int index, const Plugin& plugin,
                                                           bool canToggle, const char* owner, const std::string& where,
                                                           size_t most) {
    index = lua_absindex(L, index);
    const size_t count = lengthOfList(L, index).value_or(0);
    const size_t shown = std::min(count, most);
    ScriptRowData data;
    data.notShown = count - shown;
    data.rows.reserve(shown);
    data.targets.reserve(shown);
    std::unordered_set<std::string> ids;
    ids.reserve(shown);
    // A list of its own: the script may go on with the one it gave
    lua_createtable(L, static_cast<int>(shown), 0);
    const int tables = lua_gettop(L);
    RowReader reader(L, plugin, canToggle, owner, where);
    for (size_t n = 1; n <= shown; ++n) {
        lua_rawgeti(L, index, static_cast<lua_Integer>(n));
        reader.read(n);
        if (!ids.insert(reader.row.id).second) {
            throw reader.fail("this id is there twice");
        }
        data.rows.push_back(std::move(reader.row));
        data.targets.push_back(reader.target);
        lua_rawseti(L, tables, static_cast<lua_Integer>(n));
    }
    data.tables = std::make_shared<const LuaFunction>(plugin, L);  // Takes it from the stack
    return data;
}

std::shared_ptr<const xoj::blocks::Block> xoj::plugin::api::readContent(lua_State* L, int index, Plugin& plugin,
                                                                        std::weak_ptr<const void> owner) {
    const int top = lua_gettop(L);
    try {
        LuaBlockSource source(L, index, plugin, std::move(owner), false);
        auto content = xoj::blocks::readContent(source);
        lua_settop(L, top);
        return content;
    } catch (const FormError& e) {
        lua_settop(L, top);
        throw ScriptError(e.what());
    }
}

#endif
