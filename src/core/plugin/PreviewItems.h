/*
 * Xournal++
 *
 * The preview of a tool of a script: a list of Lua tables, as a Drawing
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include "config-features.h"  // for ENABLE_PLUGINS

#ifdef ENABLE_PLUGINS

#include <functional>   // for function
#include <memory>       // for shared_ptr
#include <optional>     // for optional
#include <string_view>  // for string_view

#include "model/Drawing.h"  // for Drawing::Limits
#include "model/Font.h"     // for XojFont
#include "util/Color.h"     // for Color

extern "C" {
#include <lua.h>  // for lua_State
}

namespace xoj::plugin {

/**
 * What differs between the places which show items, as data: one reader serves them all. The preview of a tool lies on
 * the page and has none of it.
 */
struct ItemRules {
    /// A color by its name, for a drawing which follows the theme; nullopt if there is none of this name. Without the
    /// function a color is 0xRRGGBB and nothing else
    std::function<std::optional<Color>(std::string_view)> colorByName;
    /// Of a text which names no font, or no color. Without: those of a new text element
    std::optional<XojFont> font;
    std::optional<Color> ink;
    /// What the list is called in a message: the preview of a tool, or the drawing of an area
    const char* place = "preview";
    /// How much one list may hold. Without a word of the place, that of a preview, the smaller one
    Drawing::Limits limits = Drawing::PREVIEW_LIMITS;
};

/**
 * What press or move returned, at `index`. Runs no code of the script.
 *
 * "path" and "group" items are for drawings only. Every other item is an element as layer:insert() takes it, so that
 * one table serves for both; a text may also say its "anchor" and "width".
 *
 * @return nullopt for nil: the preview stays. An empty pointer for false or an empty list: there is none
 * @throw ScriptError which names the item
 */
std::optional<std::shared_ptr<const Drawing>> readPreview(lua_State* L, int index, const ItemRules& rules);

}  // namespace xoj::plugin

#endif
