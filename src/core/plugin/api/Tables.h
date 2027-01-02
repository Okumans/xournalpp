/*
 * Xournal++
 *
 * Lua API, application library: the function tables
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstddef>  // for size_t
#include <memory>   // for shared_ptr
#include <string>   // for string
#include <string_view>  // for string_view

#include "model/DocumentTarget.h"              // for DocumentTarget
#include "model/Element.h"                     // for ElementPtr
#include "model/Ids.h"                         // for PageId, LayerId
#include "plugin/PluginPermissions.h"          // for Permission
#include "plugin/process/BackgroundProcess.h"  // for BackgroundProcess

extern "C" {
#include <lauxlib.h>  // for luaL_Reg
#include <lua.h>      // for lua_State, lua_CFunction
}

class Control;
class Drawing;
class Image;
class PictureDecoding;
class XojFont;
namespace xoj::events {
struct ChangeSet;
enum class Event : size_t;
}  // namespace xoj::events

namespace xoj::plugin {
class ScriptDocument;
}

/// The functions of `app` and `xoj`: one table for each file, with the permission each needs. Ends with {nullptr,
/// nullptr}
namespace xoj::plugin::api {

struct ApiReg {
    const char* name;
    lua_CFunction func;
    Permission permission = Permission::NONE;
    /// Whether it can be called while a function given to xoj.document.edit() runs. Not what changes the document in
    /// another way, runs commands or opens and writes files
    /// Such a function is not called either while a tool draws its preview or is cancelled, or a field is checked.
    /// NOT_DRAWING: it is only refused then
    enum class InEdit { NO, YES, NOT_DRAWING } inEdit = InEdit::YES;
    /// Whether it can be called while the `draw` of a drawing area runs. Only what reads: a function which is not
    /// marked is refused there, so that who adds one has to decide
    enum class InDraw { NO, YES } inDraw = InDraw::NO;
};
constexpr auto NOT_IN_EDIT = ApiReg::InEdit::NO;
constexpr auto NOT_DRAWING = ApiReg::InEdit::NOT_DRAWING;
constexpr auto IN_DRAW = ApiReg::InDraw::YES;

extern const ApiReg actionsFunctions[];
extern const ApiReg dialogsFunctions[];
extern const ApiReg elementsFunctions[];
extern const ApiReg filesFunctions[];
extern const ApiReg fontsFunctions[];
/// The function xoj.textSize
extern const ApiReg textFunctions[];

/**
 * The font of a text, from the table at `index`. nil, and a name or size which is left out, are those of `without`: the
 * font of a new text element. The one reader of it, for the item and for xoj.textSize. May raise a Lua error.
 */
XojFont textFontAt(lua_State* L, int index, const XojFont& without);
extern const ApiReg pagesFunctions[];
extern const ApiReg uiFunctions[];
extern const ApiReg viewFunctions[];

/// The module xoj.plugin
extern const ApiReg pluginFunctions[];
/// The module xoj.commands
extern const ApiReg commandsFunctions[];
/// What can be called on a command, and the name of its metatable
extern const ApiReg commandMethods[];
constexpr const char* COMMAND_METATABLE = "xoj.Command";
/// The module xoj.events
extern const ApiReg eventsFunctions[];
/// What can be called on a subscription, and the name of its metatable
extern const ApiReg subscriptionMethods[];
constexpr const char* SUBSCRIPTION_METATABLE = "xoj.Subscription";
/// The function xoj.timer
extern const ApiReg timerFunctions[];
/// What can be called on a timer, and the name of its metatable
extern const ApiReg timerMethods[];
constexpr const char* TIMER_METATABLE = "xoj.Timer";
/// The module xoj.json
extern const ApiReg jsonFunctions[];
/// The module xoj.process
extern const ApiReg processFunctions[];
/// What can be called on a process, and the name of its metatable
extern const ApiReg processMethods[];
constexpr const char* PROCESS_METATABLE = "xoj.Process";
/// The function xoj.toast
extern const ApiReg toastFunctions[];
/// The function xoj.dialog
extern const ApiReg formsFunctions[];
/// Pushes the handle of the timer
void pushTimer(lua_State* L, int id);
/// Pushes the table which onDone of a process gets
void pushProcessResult(lua_State* L, const BackgroundProcess::Result& result);
/// What xoj.image() gives, and the picture of an element
struct ScriptImage {
    std::shared_ptr<const std::string> bytes;  ///< of the file
    /// Unpacks it, and keeps it unpacked. That of an element has none until something needs its pixels, and can be of
    /// another format, and larger, than xoj.image() allows
    std::shared_ptr<PictureDecoding> decoding;
    int width = 0;  ///< in pixels
    int height = 0;
    std::string_view format{};  ///< "png", "jpeg", ...; empty if it is not known
    bool ofElement = false;
};
/// The function xoj.image
extern const ApiReg imageFunctions[];
/// Makes the metatable of a picture
void openImages(lua_State* L);
/// The picture at `index`, or nullptr
ScriptImage* toImage(lua_State* L, int index);
/// The picture of an element. The caller holds the lock of the document
ScriptImage imageOf(const Image& element);
void pushImage(lua_State* L, ScriptImage image);
/// Gives the element this picture, and its size in pixels. @throw ScriptError if it cannot be read
void putInto(lua_State* L, Image& element, ScriptImage& image);
/// @throw ScriptError if it is one of an element which xoj.image() would not take
std::shared_ptr<PictureDecoding> decodingOf(lua_State* L, ScriptImage& image);
/**
 * Holds the program until the picture is unpacked, for what needs its pixels now.
 * @throw ScriptError if it cannot be read, and as decodingOf()
 */
void needPixels(lua_State* L, ScriptImage& image);

/**
 * The element which the table at `index` describes, as layer:insert() takes it, without what the plugin keeps on it
 * ("data"). Runs no code of the script.
 * @throw ScriptError
 */
ElementPtr readNewElement(lua_State* L, int index);

/// The module xoj.tools
extern const ApiReg toolsFunctions[];
/// What can be called on a tool, and the name of its metatable
extern const ApiReg toolMethods[];
constexpr const char* TOOL_METATABLE = "xoj.Tool";

/// The module xoj.panels
extern const ApiReg panelsFunctions[];
/// What can be called on a panel, and the name of its metatable
extern const ApiReg panelMethods[];
constexpr const char* PANEL_METATABLE = "xoj.Panel";
/// Completes that metatable, which has the methods already
void openPanels(lua_State* L);
/// The page, layer or element of the open document whose handle is at `index`. std::monostate if it is something else
/// @throw ScriptError if it is one of another document
DocumentTarget toDocumentTarget(lua_State* L, int index);

/// Pushes the handle of the page or the layer, which is one of this document
void pushPageHandle(lua_State* L, const ScriptDocument& doc, PageId id);
void pushLayerHandle(lua_State* L, const ScriptDocument& doc, LayerId id);

/// The module xoj.document
extern const ApiReg documentFunctions[];
/// What can be called on a page, a layer and an element
extern const ApiReg pageMethods[];
extern const ApiReg layerMethods[];
extern const ApiReg elementMethods[];
/// Makes the metatables of the three, and pushes the constant MIXED
void openDocumentHandles(lua_State* L);
/// Gives the table on top of the stack, xoj.document, the fields which are no functions
void openDocumentFields(lua_State* L);
/// The module xoj.settings
extern const ApiReg settingsFunctions[];
/// What can be called on a group of settings, and the name of its metatable
extern const ApiReg settingsGroupMethods[];
constexpr const char* SETTINGS_GROUP_METATABLE = "xoj.SettingsGroup";
/**
 * Pushes the table which a function subscribed to this event gets.
 * @param plugin the id of the plugin which subscribed
 * @return false, and nothing is pushed, if there is nothing to tell
 */
bool pushChange(lua_State* L, Control* control, xoj::events::Event event, const xoj::events::ChangeSet& set,
                const std::string& plugin);
}  // namespace xoj::plugin::api
