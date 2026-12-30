/*
 * Xournal++
 *
 * Lua API, function xoj.dialog, and the fields of a form
 *
 * @license GNU GPLv2 or later
 */

#include "Forms.h"

#include "config-features.h"  // for ENABLE_PLUGINS

#ifdef ENABLE_PLUGINS

#include <algorithm>  // for any_of, find
#include <array>      // for array
#include <chrono>     // for milliseconds
#include <memory>     // for make_shared
#include <optional>   // for optional
#include <string>     // for string
#include <utility>    // for move

#include "control/Control.h"           // for Control
#include "control/events/AppEvents.h"  // for AppEvents
#include "control/events/ChangeSet.h"  // for ChangeSet
#include "gui/MainWindow.h"            // for MainWindow
#include "gui/form/Field.h"            // for readField, FormError
#include "gui/form/FormDialog.h"       // for FormDialog
#include "model/Document.h"            // for Document
#include "plugin/LuaJson.h"            // for toJsonValue, pushJson
#include "plugin/Plugin.h"             // for Plugin
#include "util/raii/CStringWrapper.h"  // for OwnedCString

#include "Common.h"
#include "Options.h"
#include "Tables.h"

using xoj::form::FormDialog;
using xoj::form::FormField;
using xoj::plugin::ScriptError;
using xoj::plugin::api::requiredStringField;
using xoj::plugin::api::stringField;
namespace json = xoj::json;

namespace {

/// As the functions of a tool
constexpr auto CHECK_LIMIT = std::chrono::milliseconds(50);
constexpr size_t MAX_FIELD_BYTES = 256 * 1024;
constexpr size_t MAX_VALUES_BYTES = 1024 * 1024;
constexpr glong MAX_REFUSAL_CHARACTERS = 500;

/// A text which can be shown
std::string readable(const char* text, size_t length) {
    const auto valid = xoj::util::OwnedCString::assumeOwnership(g_utf8_make_valid(text, static_cast<gssize>(length)));
    if (g_utf8_strlen(valid.get(), -1) <= MAX_REFUSAL_CHARACTERS) {
        return valid.get();
    }
    const auto cut = xoj::util::OwnedCString::assumeOwnership(g_utf8_substring(valid.get(), 0, MAX_REFUSAL_CHARACTERS));
    return std::string(cut.get()) + "\u2026";
}

/// What check() says. A failing one accepts the value: a broken plugin does not lock its own form
std::string runCheck(Plugin& plugin, const std::shared_ptr<const LuaFunction>& check, const json::Value& value,
                     const json::Object& values) {
    std::string refusal;
    plugin.call(check, ScriptCall{.kind = PluginCall::CHECK,
                                  .arguments =
                                          [&](lua_State* L) {
                                              luaL_checkstack(L, xoj::plugin::JSON_STACK + 1, nullptr);
                                              xoj::plugin::pushJson(L, value);
                                              xoj::plugin::pushJson(L, {values});
                                              return 2;
                                          },
                                  .result =
                                          [&](lua_State* L) {
                                              if (lua_isnil(L, -1)) {
                                                  return;
                                              }
                                              if (lua_type(L, -1) != LUA_TSTRING) {
                                                  throw ScriptError(
                                                          "check must return a text, which refuses the value, or nil");
                                              }
                                              size_t length = 0;
                                              const char* text = lua_tolstring(L, -1, &length);
                                              refusal = readable(text, length);
                                          },
                                  .limit = CHECK_LIMIT,
                                  .readOnly = true});
    return refusal;
}

/// The field without its functions, which are no data
json::Object readOptions(lua_State* L, int index, std::shared_ptr<const LuaFunction>& check) {
    if (!lua_istable(L, index)) {
        throw ScriptError("it must be a table");
    }
    const int top = lua_gettop(L);
    lua_newtable(L);
    lua_pushnil(L);
    while (lua_next(L, index) != 0) {
        lua_pushvalue(L, -2);
        lua_insert(L, -2);
        lua_rawset(L, top + 1);
    }
    lua_pushliteral(L, "check");
    if (lua_rawget(L, top + 1) == LUA_TFUNCTION) {
        check = std::make_shared<const LuaFunction>(*Plugin::getPluginFromLua(L), L);
    } else if (lua_isnil(L, -1)) {
        lua_pop(L, 1);
    } else {
        throw ScriptError("\"check\" must be a function");
    }
    lua_pushliteral(L, "check");
    lua_pushnil(L);
    lua_rawset(L, top + 1);

    std::string problem;
    auto options = xoj::plugin::toJsonValue(L, top + 1, MAX_FIELD_BYTES, problem);
    lua_settop(L, top);
    if (!options) {
        throw ScriptError(problem);
    }
    if (auto* table = std::get_if<json::Object>(&options->data)) {
        return std::move(*table);
    }
    throw ScriptError("it needs \"kind\", \"id\" and \"label\"");
}

/// " ("stampWidth")", if it can be told
std::string nameOfField(lua_State* L, int index) {
    std::string name;
    if (lua_istable(L, index)) {
        lua_pushliteral(L, "id");
        if (lua_rawget(L, index) == LUA_TSTRING) {
            name = std::string(" (\"") + lua_tostring(L, -1) + "\")";
        }
        lua_pop(L, 1);
    }
    return name;
}

/// The document which was there when the dialog came up
struct DialogDocument {
    uint64_t contentId = 0;
    xoj::util::Registration replaced;
};

}  // namespace

void xoj::plugin::api::checkKnownFields(lua_State* L, const char* const* known, size_t count, const char* thing) {
    lua_pushnil(L);
    while (lua_next(L, 1) != 0) {
        const char* key = lua_type(L, -2) == LUA_TSTRING ? lua_tostring(L, -2) : nullptr;
        if (!key) {
            luaL_error(L, "%s has only fields with a name", thing);
        }
        if (std::find(known, known + count, std::string_view(key)) == known + count) {
            luaL_error(L, "%s has no field \"%s\"", thing, key);
        }
        lua_pop(L, 1);
    }
}

std::optional<size_t> xoj::plugin::api::lengthOfList(lua_State* L, int index) {
    index = lua_absindex(L, index);
    if (!lua_istable(L, index)) {
        return std::nullopt;
    }
    size_t count = 0;
    lua_pushnil(L);
    while (lua_next(L, index) != 0) {
        lua_pop(L, 1);
        ++count;
    }
    return count == lua_rawlen(L, index) ? std::optional(count) : std::nullopt;
}

FormField xoj::plugin::api::readField(lua_State* L, int index, const std::string& where) {
    index = lua_absindex(L, index);
    const auto fail = [&](const char* problem) { return ScriptError(where + nameOfField(L, index) + ": " + problem); };
    try {
        std::shared_ptr<const LuaFunction> check;
        FormField made;
        made.field = xoj::form::readField(readOptions(L, index, check));
        if (check) {
            made.check = [plugin = Plugin::getPluginFromLua(L), check](const json::Value& value,
                                                                       const json::Object& values) {
                return runCheck(*plugin, check, value, values);
            };
        }
        return made;
    } catch (const ScriptError& e) {
        throw fail(e.what());
    } catch (const xoj::form::FormError& e) {
        throw fail(e.what());
    }
}

std::vector<FormField> xoj::plugin::api::readFields(lua_State* L, int index, const char* where) {
    index = lua_absindex(L, index);
    if (!lua_istable(L, index)) {
        throw ScriptError(std::string(where) + ": \"fields\" must be a list of tables");
    }
    const auto count = lengthOfList(L, index);
    if (!count || *count > MAX_FIELDS) {
        throw ScriptError(std::string(where) + ": \"fields\" must be a list of at most " + std::to_string(MAX_FIELDS) +
                          " tables, with the keys 1, 2, 3 and so on");
    }
    std::vector<FormField> fields;
    fields.reserve(*count);
    for (size_t n = 1; n <= *count; ++n) {
        lua_rawgeti(L, index, static_cast<lua_Integer>(n));
        const std::string which = std::string(where) + ": field " + std::to_string(n);
        FormField made = readField(L, -1, which);
        const std::string& id = made.field->getId();
        if (std::any_of(fields.begin(), fields.end(), [&](const FormField& f) { return f.field->getId() == id; })) {
            throw ScriptError(which + " (\"" + id + "\"): there is another field with this id");
        }
        fields.push_back(std::move(made));
        lua_pop(L, 1);
    }
    return fields;
}

/**
 * Asks the user for values. The script does not wait: `run` gets them. The dialog closes when the user has answered,
 * when another document is opened, and when the plugin is switched off (then nothing is called).
 *
 * A dialog is opened after an action of the user: from a command, from `release` of a tool or from `run` of another
 * dialog. From a timer, an event, a process or while the plugin is loaded it is an error; use xoj.toast there.
 *
 * A field is a table with these entries:
 *  - kind: see below. id: letters, digits, "-", "_" and ".". label: what the user reads. These three are needed
 *  - description: one or two sentences more
 *  - shortLabel: used in place of `label` where there is little room: in the style bar, see xoj.tools.add
 *  - default: the value it begins with
 *  - check: function(value, values), called when the user leaves the field and with "OK". A text which it returns
 * refuses the value and is shown below the field, nil accepts it. `values` has all fields by id. It cannot change the
 * document or open a dialog, and may run for 50 milliseconds
 *
 * The kinds, with their own entries and their value:
 *  - "switch": true or false. default: false
 *  - "text": a text of one line. default: "". required: it must not be empty
 *  - "number": min, max, step (default: 1). A whole number if `step` is one, else rounded to the decimals of `step`.
 *    It needs a default
 *  - "choice": choices, a list of texts or of {id = string, label = string}. The value is the id. default: the first
 * one
 *  - "color": 0xRRGGBB. It needs a default
 *  - "font": {name = "Sans Bold", size = 12}. It needs a default
 *  - "file": the full path, or false if none is chosen. default: false. mode: "open" (default), "save" or "folder".
 *    filter: a list such as {"*.png", "*.jpg"}. required: one must be chosen. xoj.image can read a file which the user
 *    chose with "open", without the permission "files"; after a restart only if it was chosen in the preferences
 *
 * @param opts {title:string, fields:table[], run:function, values:table, description:string, ok:string,
 * cancel:function}
 *   `title` and `run` are needed, the others are optional
 *  - fields: at most 50. Without any it is a question with two buttons
 *  - run: function(values), called after "OK" with the value of each field by its id
 *  - values: a table by id which goes before the defaults, such as what was used last. What does not fit is passed over
 *  - description: a text above the fields
 *  - ok: the label of the button, which should say what it does, such as "Insert"
 *  - cancel: function(), called when the dialog was closed in another way
 * @return boolean true, or nil and "busy" while another dialog is open
 *
 * Example:
 * xoj.dialog{ title = "Insert table", ok = "Insert",
 *             fields = { { kind = "number", id = "rows", label = "Rows", min = 1, max = 50, default = 3 },
 *                        { kind = "color", id = "color", label = "Lines", default = 0x000000 } },
 *             run = function(values) print(values.rows, values.color) end }
 */
static int applib_dialog(lua_State* L) {
    static constexpr std::array KNOWN = {"title", "fields", "run", "values", "description", "ok", "cancel"};
    lua_settop(L, 1);
    luaL_checktype(L, 1, LUA_TTABLE);
    // A Lua error skips destructors: everything is checked before there are objects
    xoj::plugin::api::checkKnownFields(L, KNOWN.data(), KNOWN.size(), "A dialog");
    const char* title = requiredStringField(L, "title", "A dialog");
    const char* description = stringField(L, "description");
    const char* ok = stringField(L, "ok");
    if (lua_getfield(L, 1, "run") != LUA_TFUNCTION) {
        return luaL_error(L, "A dialog needs \"run\", which must be a function");
    }
    const int run = lua_gettop(L);
    if (const int type = lua_getfield(L, 1, "cancel"); type != LUA_TNIL && type != LUA_TFUNCTION) {
        return luaL_error(L, "\"cancel\" must be a function");
    }
    const int cancel = lua_gettop(L);
    if (const int type = lua_getfield(L, 1, "values"); type != LUA_TNIL && type != LUA_TTABLE) {
        return luaL_error(L, "\"values\" must be a table");
    }
    const int values = lua_gettop(L);
    const bool hasFields = lua_getfield(L, 1, "fields") != LUA_TNIL;
    const int list = lua_gettop(L);

    Plugin* plugin = Plugin::getPluginFromLua(L);
    Control* control = plugin->getControl();
    if (!control->getWindow() || !xoj::plugin::PluginCallScope::isUserCallActive(control)) {
        return luaL_error(L, "xoj.dialog is opened after an action of the user; use xoj.toast");
    }

    FormDialog::Question question;
    question.title = title;
    question.description = description ? description : "";
    question.ok = ok ? ok : "";
    if (hasFields) {
        question.fields = xoj::plugin::api::readFields(L, list, "xoj.dialog");
    }
    if (!lua_isnil(L, values)) {
        std::string problem;
        auto given = xoj::plugin::toJsonValue(L, values, MAX_VALUES_BYTES, problem);
        if (!given) {
            throw ScriptError("xoj.dialog: \"values\": " + problem);
        }
        if (auto* byId = std::get_if<json::Object>(&given->data)) {
            question.values = std::move(*byId);
        }
    }
    if (FormDialog::isBusy()) {
        lua_pushnil(L);
        lua_pushliteral(L, "busy");
        return 2;
    }

    const auto take = [&](int index) {
        lua_pushvalue(L, index);
        return std::make_shared<const LuaFunction>(*plugin, L);
    };
    auto document = std::make_shared<DialogDocument>();
    document->contentId = control->getDocument()->getContentId();
    const auto isReplaced = [control, id = document->contentId]() {
        return control->getDocument()->getContentId() != id;
    };
    std::function<void()> cancelled;
    if (!lua_isnil(L, cancel)) {
        cancelled = plugin->bind([plugin, isReplaced, fn = take(cancel)]() {
            // Nobody asked for this if the document went away
            plugin->call(fn, {}, isReplaced() ? PluginCall::CALLBACK_ANSWER : PluginCall::ANSWER);
        });
    }
    question.cancelled = cancelled;
    question.answered = plugin->bind([plugin, isReplaced, cancelled, fn = take(run)](
                                             json::Object answer, std::vector<xoj::form::PickedFile> picked) {
        if (!isReplaced()) {
            for (xoj::form::PickedFile& file: picked) {
                plugin->allowPicture(std::move(file));
            }
            plugin->call(fn, std::move(answer), PluginCall::ANSWER);
        } else if (cancelled) {
            cancelled();
        }
    });

    GtkWindow* window = FormDialog::open(control->getGladeSearchPath(), control->getGtkWindow(), std::move(question));
    plugin->closeWithPlugin(window);
    document->replaced = control->getEvents().subscribe(xoj::events::Event::DOCUMENT_REPLACED,
                                                        {[window, isReplaced](const auto&) {
                                                             if (isReplaced()) {  // Not one from before the dialog
                                                                 FormDialog::cancel(window);
                                                             }
                                                         },
                                                         {}});
    FormDialog::keep(window, std::move(document));
    lua_pushboolean(L, true);
    return 1;
}

const xoj::plugin::api::ApiReg xoj::plugin::api::formsFunctions[] = {
        {"dialog", applib_dialog, xoj::plugin::Permission::NONE, xoj::plugin::api::NOT_IN_EDIT}, {nullptr, nullptr}};

#endif
