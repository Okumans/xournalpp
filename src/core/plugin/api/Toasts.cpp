/*
 * Xournal++
 *
 * Lua API, module xoj: short messages above the canvas
 *
 * @license GNU GPLv2 or later
 */

#include "config-features.h"  // for ENABLE_PLUGINS

#ifdef ENABLE_PLUGINS

#include <string>  // for string

#include "plugin/Plugin.h"  // for Plugin

#include "Common.h"
#include "Tables.h"

/**
 * Shows a short message above the canvas for a few seconds. The text is plain text, never markup. It is shown on as
 * many lines as it needs, and is cut after 200 characters or 5 lines of its own. A plugin has at most one message at a
 * time: while it is there, a new one changes its text instead of showing another. Before the window is up, the message
 * waits for it.
 *
 * @param text string
 *
 * Example: xoj.toast("Saved to git")
 */
static int applib_toast(lua_State* L) {
    size_t length = 0;
    const char* text = luaL_checklstring(L, 1, &length);
    luaL_argcheck(L, length > 0 && *text, 1, "the text must not be empty");
    Plugin::getPluginFromLua(L)->showToast(std::string(text, length));
    return 0;
}

const xoj::plugin::api::ApiReg xoj::plugin::api::toastFunctions[] = {{"toast", applib_toast}, {nullptr, nullptr}};

#endif
