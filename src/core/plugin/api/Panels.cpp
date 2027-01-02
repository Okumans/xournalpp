/*
 * Xournal++
 *
 * Lua API, module xoj.panels: tabs of the plugin in the sidebar
 *
 * @license GNU GPLv2 or later
 */

#include "config-features.h"  // for ENABLE_PLUGINS

#ifdef ENABLE_PLUGINS

#include <algorithm>    // for find
#include <iterator>     // for begin, end
#include <memory>       // for make_shared
#include <string>       // for string
#include <string_view>  // for string_view
#include <utility>      // for move
#include <vector>       // for vector

#include "control/Control.h"           // for Control
#include "gui/blocks/BlockContents.h"  // for BlockContents, FieldState
#include "gui/blocks/BlockReader.h"    // for BlockReader
#include "gui/blocks/Containers.h"     // for ListState
#include "gui/widgets/ListContents.h"  // for ListContents
#include "plugin/LuaJson.h"            // for toJsonValue, pushJson
#include "plugin/PanelContent.h"       // for readRows, readContent, readId, findIcon
#include "plugin/Plugin.h"             // for Plugin
#include "plugin/PluginPermissions.h"  // for PluginCallScope
#include "plugin/ScriptPanel.h"        // for ScriptPanel, PanelDefinition
#include "plugin/ShownText.h"          // for shownText
#include "util/StringUtils.h"          // for StringUtils
#include "util/i18n.h"                 // for _

#include "Common.h"
#include "Forms.h"  // for checkKnownFields, lengthOfList
#include "Options.h"
#include "Tables.h"

using xoj::blocks::BlockReader;
using xoj::plugin::ScriptError;
using xoj::plugin::ScriptPanel;
using xoj::plugin::api::checkOwnId;
using xoj::plugin::api::findIcon;
using xoj::plugin::api::keyField;
using xoj::plugin::api::readId;
using xoj::plugin::api::requiredStringField;
using xoj::plugin::api::shownText;
using xoj::plugin::api::stringField;

namespace {

constexpr const char* OPTIONS[] = {"id", "label", "icon", "run", "toggle", "empty", "buttons", "accelerator"};
constexpr size_t MAX_BUTTONS = 4;
constexpr size_t MAX_ROWS = 10000;
constexpr size_t MAX_LETTERS = 1000;
/// As a setting of a plugin
constexpr size_t MAX_VALUE_BYTES = 256 * 1024;

/// The full id of the handle at index 1
std::string idOfHandle(lua_State* L) {
    luaL_checktype(L, 1, LUA_TTABLE);
    lua_pushliteral(L, "id");
    lua_rawget(L, 1);
    if (lua_type(L, -1) != LUA_TSTRING) {
        luaL_error(L, "This is not a panel: call its functions with a colon, as in panel:setRows(rows)");
    }
    std::string id = lua_tostring(L, -1);
    lua_pop(L, 1);
    return id;
}

/// @throw ScriptError if the panel was removed
std::shared_ptr<ScriptPanel> checkPanel(lua_State* L) {
    const std::string id = idOfHandle(L);
    auto panel = Plugin::getPluginFromLua(L)->findPanel(id);
    if (!panel) {
        throw ScriptError("The panel \"" + id + "\" was removed");
    }
    return panel;
}

/// The ids of the commands in the list at `index`. @throw ScriptError
std::vector<std::string> readButtons(lua_State* L, int index, const Plugin& plugin) {
    const std::string where = "xoj.panels.add: ";
    const auto count = xoj::plugin::api::lengthOfList(L, index);
    if (!count || *count == 0 || *count > MAX_BUTTONS) {
        throw ScriptError(where + "\"buttons\" must be a list of 1 to 4 commands");
    }
    std::vector<std::string> ids;
    for (size_t n = 1; n <= *count; ++n) {
        const std::string which = where + "button " + std::to_string(n);
        lua_rawgeti(L, index, static_cast<lua_Integer>(n));
        std::string id;
        if (lua_istable(L, -1)) {
            lua_pushliteral(L, "id");
            lua_rawget(L, -2);
            id = lua_type(L, -1) == LUA_TSTRING ? lua_tostring(L, -1) : "";
            lua_pop(L, 1);
        }
        lua_pop(L, 1);
        // Also: a plugin puts only its own commands there
        if (!plugin.hasCommand(id)) {
            throw ScriptError(which + " is not a command of this plugin, as xoj.commands.add returns it");
        }
        const Command* command = plugin.getControl()->getCommands().find(id);
        if (!command || command->spec.icon.empty()) {
            throw ScriptError(which + " (\"" + id + "\") needs an \"icon\"");
        }
        if (std::find(ids.begin(), ids.end(), id) != ids.end()) {
            throw ScriptError(which + " (\"" + id + "\") is there twice");
        }
        ids.push_back(std::move(id));
    }
    return ids;
}

/// The list which `select` and `selected` mean, or nullptr. With more than one it would change which one is meant as
/// soon as a list is added above, so that is an error
std::shared_ptr<xoj::blocks::ListState> onlyList(const ScriptPanel& panel, const char* function) {
    if (panel.countLists() > 1) {
        throw ScriptError(std::string(function) + ": the panel has more than one list");
    }
    return panel.getList();
}

}  // namespace

/**
 * Adds a panel: a tab of the sidebar. What it shows is given with panel:setContent(), or for a
 * list alone with panel:setRows(), as often as something changes. A plugin has at most 4 panels.
 *
 * There is also a command which opens it, in the menu of the plugin and in the command palette.
 *
 * A panel which the user leaves open is open again after another document was opened, and after a start.
 *
 * @param opts {id:string, label:string, icon:string, run:function, toggle:function, empty:string, buttons:Command[],
 * accelerator:string}
 *   `id`, `label` and `icon` are needed, the others are optional. `run`, `toggle` and `empty` are about the list
 *   which panel:setRows() makes; a list of panel:setContent() has its own
 *  - id: letters, digits, "-", "_" and "."; other panels of the plugin have other ids
 *  - label: the name of the panel, which is the tooltip of its tab
 *  - icon: the name of an icon, or an image in the folder of the plugin
 *  - run: function(row), called after a click on a row or Enter. It gets the table of the row
 *  - toggle: function(row, on), called after a click on the box of a row or Space. The box shows what the row says: it
 *    turns when the script sets the rows again, with another `checked`
 *  - empty: the text in place of an empty list (default: "Nothing here"). It should say how to fill it
 *  - buttons: 1 to 4 commands with an icon, as xoj.commands.add returned them: buttons at the bottom of the panel
 *  - accelerator: keys which open the panel, as of xoj.commands.add
 * @return Panel the panel
 *
 * Example:
 * local panel = xoj.panels.add{ id = "pages", label = "My pages", icon = "view-list-symbolic" }
 * local function show()
 *   local rows = {}
 *   for _, page in ipairs(xoj.document.pages()) do
 *     rows[#rows + 1] = { id = page.id, label = "Page " .. page.number, target = page }
 *   end
 *   panel:setRows(rows)
 * end
 * xoj.events.on("pageListChanged", show)
 * show()
 */
static int applib_panelsAdd(lua_State* L) {
    lua_settop(L, 1);
    luaL_checktype(L, 1, LUA_TTABLE);
    // A Lua error skips destructors: everything is checked before there are objects
    xoj::plugin::api::checkKnownFields(L, std::begin(OPTIONS), std::size(OPTIONS), "A panel");
    const char* id = requiredStringField(L, "id", "A panel");
    checkOwnId(L, id);
    const char* label = requiredStringField(L, "label", "A panel");
    const char* icon = requiredStringField(L, "icon", "A panel");
    const char* empty = stringField(L, "empty");
    const char* accelerator = keyField(L, "accelerator");
    const bool hasButtons = lua_getfield(L, 1, "buttons") != LUA_TNIL;
    const int buttons = lua_gettop(L);
    for (const char* key: {"run", "toggle"}) {
        if (const int type = lua_getfield(L, 1, key); type != LUA_TNIL && type != LUA_TFUNCTION) {
            return luaL_error(L, "\"%s\" must be a function", key);
        }
    }
    Plugin* plugin = Plugin::getPluginFromLua(L);

    xoj::plugin::PanelDefinition def;
    def.id = plugin->getId() + "." + id;
    def.label = shownText(label, std::char_traits<char>::length(label), MAX_LETTERS, false);
    def.icon = findIcon(*plugin, icon, "xoj.panels.add: ");
    def.empty = empty ? shownText(empty, std::char_traits<char>::length(empty), MAX_LETTERS, false) : _("Nothing here");
    def.accelerator = accelerator ? accelerator : "";
    if (hasButtons) {
        def.buttons = readButtons(L, buttons, *plugin);
    }
    const auto take = [&](int index) -> std::shared_ptr<const LuaFunction> {
        if (lua_isnil(L, index)) {
            return nullptr;
        }
        lua_pushvalue(L, index);
        return std::make_shared<const LuaFunction>(*plugin, L);
    };
    def.list.run = take(buttons + 1);
    def.list.toggle = take(buttons + 2);
    const std::string fullId = def.id;
    if (const std::string problem = plugin->addPanel(std::move(def)); !problem.empty()) {
        throw ScriptError("The panel \"" + fullId + "\" cannot be added: " + problem);
    }
    lua_createtable(L, 0, 1);
    lua_pushlstring(L, fullId.data(), fullId.size());
    lua_setfield(L, -2, "id");
    luaL_setmetatable(L, xoj::plugin::api::PANEL_METATABLE);
    return 1;
}

/**
 * Gives the panel all its rows. Those it had before are gone. What is on the screen stays where it is, the marked row
 * stays marked, and the keyboard stays on its row, if there is still a row with this `id`.
 *
 * A row is a table with
 *  - id: a text or a whole number, such as element.id. Needed, and each only once
 *  - label: text. Needed
 *  - description: a second line
 *  - suffix: a short text at the end of the row, such as the number of a page
 *  - icon: the name of an icon, or an image in the folder of the plugin
 *  - checked: true or false: the row has a box
 *  - target: a page, a layer or an element. A click on the row goes there, before `run` of the panel is called
 *  - data: whatever the script wants to find in `run` and `toggle`
 *
 * All texts are shown as they are, without markup, in one line. The first 10000 rows are shown.
 *
 * @param rows table[] in their order
 *
 * Example: panel:setRows{ { id = 1, label = "First page", target = xoj.document.page(1) } }
 */
static int applib_panelSetRows(lua_State* L) {
    xoj::plugin::refuseInCheck(L, "Panel:setRows");
    lua_settop(L, 2);
    const auto panel = checkPanel(L);
    const auto count = xoj::plugin::api::lengthOfList(L, 2);
    if (!count) {
        throw ScriptError("Panel:setRows: the rows must be a list of tables, with the keys 1, 2, 3 and so on");
    }
    Plugin* plugin = Plugin::getPluginFromLua(L);
    auto data = xoj::plugin::api::readRows(L, 2, *plugin, panel->definition().list.toggle != nullptr, "panel",
                                           "Panel:setRows: ", MAX_ROWS);
    panel->setRows(std::move(data.rows), std::move(data.targets), std::move(data.tables), data.notShown);
    return 0;
}

/**
 * Gives the panel its content: blocks, from top to bottom. It takes the place of what was there, also of a list made
 * with panel:setRows(), which is short for a content of one list.
 *
 * A block is a table with `kind`. The content is a column too, and takes "gap", "padding" and "align".
 * An unknown option or name is an error, which names the place, and then nothing changes. Blocks with the same `id` and
 * kind as before keep their widget: the marked row and the keyboard stay, and the panel does not scroll. Without an id,
 * kind and place count.
 *
 * Fields, in which the user types or chooses: "text", "number", "switch", "choice", "color", "font", "file", with the
 * options of xoj.dialog, and label (the name) and id (needed). Also: change = function(value, values), called after
 * the user changed it (a text: a moment after the last key, and before each run); run = function(value, values) for
 * Enter in a text or number; lines = 2 to 10 for a text of several lines (then Shift+Enter is a new line, and Enter
 * too without run); enabled; check. What is typed belongs to the user: it stays when the content is set again, only
 * panel:setValue() goes over it. `default` counts when the field appears for the first time. A text in place of a
 * block, such as "stampWidth", shows the setting of that name of xoj.settings.add and stores it at once.
 * A button with needsValid = true runs only if no field is refused. All functions get `values`, those of all fields.
 *
 * Kinds, and their options:
 *  - label: a text to read. text (needed). size: "xs", "sm", "md" (default), "lg", "xl", "2xl", "3xl"; a large text
 *    which does not fit takes the next smaller size. bold. style: "heading", "dimmed", "success", "warning", "error".
 *    font: "sans" (default), "serif", "mono", "hand"; a script which a font does not have, such as Thai in "hand" and
 *    "mono", is shown in the usual font. color: a hue. background: a hue or "#rrggbb", on which the app picks black or
 *    white for the text. padding, by default "md" with a background
 *  - button: label and run (needed). needsValid: it first asks all fields. icon: then only the icon is shown, and the
 *    label is its name. description: a longer tooltip. style: "primary", "danger". enabled: false greys it. run:
 *    function(values), an action of the user. A button without an id whose label changes counts as a new one, which
 *    takes no click in the first moment: give an id to a button which is to stay. A held key runs one button or row
 * only
 *  - row and column also take background: a hue, which brings a padding of "md"
 *  - row: blocks side by side. What does not fit goes into the next line. At most 8, and no list. gap (default "sm"),
 *    padding, align: "start", "center", "end", "fill" (default). A row of buttons alone takes the whole width also in
 *    a column with another align; its own align places them
 *  - column: blocks below each other. gap, padding, align, and grow: it takes the room which is left, and scrolls
 *  - space: free room. One above and one below bring a block to the middle
 *  - list: id (needed), label (for screen readers), rows as of panel:setRows(), run, toggle, empty
 *  - messages: the view of a chat. id (needed), label (for screen readers), empty (a text while there is nothing),
 *    items: { id, text (both needed), from: "user" for the user's own, "assistant" or none for others, name, busy,
 * error, markdown }. A message with the id of an earlier one is that message. The last 500 are shown
 *  - picture: image from xoj.image() and label (both needed; the label is what a screen reader says). Never larger than
 *    it is, as wide as the panel at most, at most 400 pixels high. 50 megapixels for all of a panel, beyond that the
 *    label is shown
 *  - progress: label (needed) above a bar. value from 0 to 1; without it the bar moves
 *  - a button also takes key: a letter, a digit or "space", once in a panel. It presses the button while the keyboard
 *    is in the panel and not in a field, and is named in the tooltip
 *  - drawing: an area into which the plugin draws, see "Drawings" in docs/plugins/panels.md. id, label (the name for a
 *    screen reader) and draw (all needed). height (20 to 2000 pixels) or aspect (width divided by height, 0.1 to 10);
 *    without both it takes the room which is left. cursor: "arrow" (default), "crosshair", "pointer", "text", "move" or
 *    "none". draw = function(a) returns the items, as a preview of a tool, and what is to be seen as a text. a has
 *    width, height (pixels of the interface), font = {name, size}, dark, highContrast, reducedMotion. Items may name
 *    colors: "text", "dimmed", "line", "panel" and the hues. draw only reads and draws. Optional input handlers:
 *    press(e, g), move(e, g), release(e, g), cancel(g) (move, release and cancel need press), hover(e) (not for touch),
 *    zoom(e) (Ctrl+wheel or pinch; plain wheel always scrolls the panel), key(e), keyUp(e) (takes focus by click, Tab
 *    or panel:focus; Tab, Escape and Ctrl/Alt/Super stay with the app; keyUp runs once for every key that ran, also on
 *    focus/window/block loss) and tick(seconds, a) (runs before each frame while in sight, seconds <= 0.1, shared 1/3
 *    time budget across all areas of the window). Events carry width and height; press, move and hover may return cheap
 *    items painted over the drawing (no gradients, filled paths <= 100 steps, pictures <= 1 megapixel, <= 3000 steps,
 *    <= 50 ms within the 64 MiB limit; skipped and noted once in the log otherwise); g survives setContent; release and
 *    key may change the document and call panel:focus; a failing press or move gets no release or cancel
 *
 * A hue is "gray", "red", "orange", "yellow", "green", "teal", "blue", "purple", "pink" or "accent", the color of the
 * system; the app picks a shade which can be read, in light, dark and high contrast. "style" says how something went;
 * "color" and "background" are for things which are only different. Two options which both set the color of the text
 * are an error.
 *
 * gap and padding are "none", "xs", "sm", "md", "lg", "xl" or "2xl". Rows and columns may stand in each other, 4 deep.
 * A panel shows 200 blocks at most, a label 10000 letters and a button 200.
 *
 * @param content table the blocks, and the options of the column
 *
 * Example:
 * panel:setContent{
 *   { kind = "label", style = "heading", text = "Cards" },
 *   { kind = "label", size = "2xl", bold = true, text = "Photosynthesis" },
 *   { kind = "row",
 *     { kind = "button", id = "bad", label = "Again", run = function() end },
 *     { kind = "button", id = "good", label = "Good", style = "primary", run = function() end } },
 * }
 */
static int applib_panelSetContent(lua_State* L) {
    xoj::plugin::refuseInCheck(L, "Panel:setContent");
    lua_settop(L, 2);
    const auto panel = checkPanel(L);
    if (!lua_istable(L, 2)) {
        throw ScriptError("Panel:setContent: the content must be a table");
    }
    try {
        panel->setContent(xoj::plugin::api::readContent(L, 2, *Plugin::getPluginFromLua(L), panel->lifetime()));
    } catch (const ScriptError& e) {
        throw ScriptError(std::string("Panel:setContent: ") + e.what());
    }
    return 0;
}

/**
 * Marks a row and brings it into sight, as a click does. Nothing is called, and the document stays where it is.
 * With more than one list in the panel this is an error, as is reading `panel.selected`.
 *
 * @param row string|integer|table|nil the id of the row, or a row, of which only the `id` counts. nil: no row is marked
 *
 * Example: panel:select(element.id)
 */
static int applib_panelSelect(lua_State* L) {
    lua_settop(L, 2);
    const auto panel = checkPanel(L);
    const auto list = onlyList(*panel, "Panel:select");
    if (lua_isnil(L, 2)) {
        if (list) {
            list->rows->select("");
        }
        return 0;
    }
    if (lua_istable(L, 2)) {
        lua_pushliteral(L, "id");
        lua_rawget(L, 2);
        lua_replace(L, 2);
    }
    const std::string id = readId(L, 2);
    if (id.empty()) {
        throw ScriptError("Panel:select needs the id of a row, a row, or nil");
    }
    if (!list || !list->rows->find(id)) {
        throw ScriptError("Panel:select: there is no row with the id \"" + BlockReader::shortened(id) + "\"");
    }
    list->rows->select(id);
    return 0;
}

/// The field of the id at index 2, or an error which names it
const xoj::blocks::Block& fieldOf(lua_State* L, const ScriptPanel& panel, const char* function) {
    const std::string id = readId(L, 2);
    const xoj::blocks::Block* block = id.empty() ? nullptr : panel.getContents().findField(id);
    if (!block) {
        throw ScriptError(std::string(function) + ": there is no field with the id \"" + BlockReader::shortened(id) +
                          "\"");
    }
    return *block;
}

/**
 * What is in this field now. The value of a number is the last one which was taken over, with Enter or by leaving the
 * field. An unknown id is an error.
 *
 * @param id string the id of a field, which is the name of a setting for a setting
 * @return any as the values of xoj.dialog
 *
 * Example: local formula = panel:value("formula")
 */
static int applib_panelValue(lua_State* L) {
    lua_settop(L, 2);
    const auto panel = checkPanel(L);
    const xoj::blocks::Block& block = fieldOf(L, *panel, "Panel:value");
    const auto state = std::static_pointer_cast<xoj::blocks::FieldState>(panel->getContents().getState(block));
    luaL_checkstack(L, xoj::plugin::JSON_STACK + 1, nullptr);
    xoj::plugin::pushJson(L, state->getValue());
    return 1;
}

/**
 * Puts a value into a field, also over what the user typed. Nothing is called. A value which the field cannot have is
 * an error, and so is a call from the "check" of a field.
 *
 * @param id string
 * @param value any
 *
 * Example: panel:setValue("formula", "x^2")
 */
static int applib_panelSetValue(lua_State* L) {
    xoj::plugin::refuseInCheck(L, "Panel:setValue");
    lua_settop(L, 3);
    const auto panel = checkPanel(L);
    std::string problem;
    auto value = xoj::plugin::toJsonValue(L, 3, MAX_VALUE_BYTES, problem);
    const xoj::blocks::Block& block = fieldOf(L, *panel, "Panel:setValue");
    if (!value) {
        throw ScriptError("Panel:setValue (\"" + block.id + "\"): " + problem);
    }
    if (const std::string refusal = panel->getContents().setValue(block, *value); !refusal.empty()) {
        throw ScriptError("Panel:setValue (\"" + block.id + "\"): " + refusal);
    }
    return 0;
}

/**
 * Has a drawing area draw again, before the next frame in which it is seen. Many calls before that frame are one
 * drawing. An unknown id, or a block which is no drawing, is an error.
 *
 * @param id string the id of a block of kind "drawing"
 *
 * Example: panel:redraw("graph")
 */
static int applib_panelRedraw(lua_State* L) {
    xoj::plugin::refuseInCheck(L, "Panel:redraw");
    lua_settop(L, 2);
    const auto panel = checkPanel(L);
    const std::string id = readId(L, 2);
    const xoj::blocks::Block* block = id.empty() ? nullptr : panel->getContents().findId(id);
    if (!block) {
        throw ScriptError("Panel:redraw: there is no block with the id \"" + BlockReader::shortened(id) + "\"");
    }
    if (!panel->getContents().redraw(*block)) {
        throw ScriptError("Panel:redraw: \"" + BlockReader::shortened(id) + "\" is no drawing");
    }
    return 0;
}

/**
 * Gives the keyboard to this block, such as a field which the user is to fill in next. Only after an action of the
 * user. The panel has to be seen: else nothing happens.
 *
 * @param id string the id of a block
 *
 * Example: panel:focus("formula")
 */
static int applib_panelFocus(lua_State* L) {
    lua_settop(L, 2);
    const auto panel = checkPanel(L);
    Plugin* plugin = Plugin::getPluginFromLua(L);
    if (!plugin->getControl()->getWindow() || !xoj::plugin::PluginCallScope::isUserCallActive(plugin->getControl())) {
        throw ScriptError("Panel:focus: the keyboard is given after an action of the user only");
    }
    const std::string id = readId(L, 2);
    const xoj::blocks::Block* block = id.empty() ? nullptr : panel->getContents().findId(id);
    if (!block) {
        throw ScriptError("Panel:focus: there is no block with the id \"" + BlockReader::shortened(id) + "\"");
    }
    panel->getContents().requestFocus(*block);
    return 0;
}

/**
 * Opens the sidebar with this panel. Only after an action of the user, such as in `run` of a command.
 * The keyboard goes into the panel if it was not on screen before.
 *
 * Example: panel:show()
 */
static int applib_panelShow(lua_State* L) {
    const auto panel = checkPanel(L);
    Plugin* plugin = Plugin::getPluginFromLua(L);
    if (!plugin->getControl()->getWindow() || !xoj::plugin::PluginCallScope::isUserCallActive(plugin->getControl())) {
        throw ScriptError("Panel:show: a panel is opened after an action of the user only");
    }
    plugin->showPanel(panel->definition().id, Plugin::Keyboard::IF_NEW);
    return 0;
}

/**
 * Takes the panel away. Calling this again does nothing.
 *
 * Example: panel:remove()
 */
static int applib_panelRemove(lua_State* L) {
    const std::string id = idOfHandle(L);
    Plugin::getPluginFromLua(L)->removePanel(id);
    return 0;
}

/// What a panel has beside its functions, which are the upvalue
static int applib_panelIndex(lua_State* L) {
    lua_settop(L, 2);
    if (lua_type(L, 2) == LUA_TSTRING && std::string_view(lua_tostring(L, 2)) == "selected") {
        const auto panel = checkPanel(L);
        const auto list = onlyList(*panel, "Panel.selected");
        if (list && list->actions) {
            std::static_pointer_cast<const xoj::plugin::ScriptRows>(list->actions)
                    ->pushRow(L, list->rows->getSelected());
        } else {
            lua_pushnil(L);
        }
        return 1;
    }
    luaL_getmetafield(L, 1, "__methods");
    lua_pushvalue(L, 2);
    lua_rawget(L, -2);
    return 1;
}

void xoj::plugin::api::openPanels(lua_State* L) {
    luaL_getmetatable(L, PANEL_METATABLE);
    lua_getfield(L, -1, "__index");
    lua_setfield(L, -2, "__methods");
    pushReader(L, applib_panelIndex);
    lua_setfield(L, -2, "__index");
    lua_pop(L, 1);
}

const xoj::plugin::api::ApiReg xoj::plugin::api::panelsFunctions[] = {
        {"add", applib_panelsAdd, xoj::plugin::Permission::NONE, xoj::plugin::api::NOT_IN_EDIT}, {nullptr, nullptr}};

const xoj::plugin::api::ApiReg xoj::plugin::api::panelMethods[] = {
        {"setRows", applib_panelSetRows},
        {"setContent", applib_panelSetContent},
        {"select", applib_panelSelect},
        {"value", applib_panelValue, xoj::plugin::Permission::NONE, xoj::plugin::api::ApiReg::InEdit::YES,
         xoj::plugin::api::IN_DRAW},
        {"setValue", applib_panelSetValue},
        {"redraw", applib_panelRedraw},
        {"focus", applib_panelFocus, xoj::plugin::Permission::NONE, xoj::plugin::api::NOT_IN_EDIT},
        {"show", applib_panelShow, xoj::plugin::Permission::NONE, xoj::plugin::api::NOT_IN_EDIT},
        {"remove", applib_panelRemove, xoj::plugin::Permission::NONE, xoj::plugin::api::NOT_IN_EDIT},
        {nullptr, nullptr}};

#endif
