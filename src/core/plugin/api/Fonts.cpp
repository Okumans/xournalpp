/*
 * Xournal++
 *
 * Lua API, application library: fonts
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#include "config-features.h"  // for ENABLE_PLUGINS

#ifdef ENABLE_PLUGINS

#include <cmath>
#include <cstring>

#include <gtk/gtk.h>
#include <pango/pango.h>

#include "control/Control.h"
#include "control/actions/ActionDatabase.h"  // for ActionDatabase
#include "control/settings/Settings.h"
#include "enums/Action.enum.h"
#include "model/Drawing.h"
#include "model/Font.h"
#include "plugin/DocumentValues.h"  // for readValue, readText, readNumber
#include "plugin/Plugin.h"
#include "util/ShippedFonts.h"      // for fontMap
#include "util/raii/GObjectSPtr.h"  // for GObjectSPtr (font validation)

#include "Common.h"
#include "Tables.h"

/**
 * Helper function to check if a font family exists on the system
 *
 * @param fontName The font family name to validate
 * @return true if the font family exists, false otherwise
 */
static bool isFontFamilyAvailable(const std::string& fontName) {
    if (fontName.empty()) {
        return false;
    }

    PangoFontMap* fontMap = xoj::fonts::fontMap();
    if (!fontMap) {
        return false;
    }

    PangoFontFamily** families = nullptr;
    int nFamilies = 0;
    pango_font_map_list_families(fontMap, &families, &nFamilies);

    if (!families) {
        return false;
    }

    bool found = false;
    for (int i = 0; i < nFamilies; i++) {
        const char* familyName = pango_font_family_get_name(families[i]);
        if (familyName && fontName == familyName) {
            found = true;
            break;
        }
    }

    g_free(families);
    return found;
}

/**
 * Helper function to validate a complete font description including style, weight, etc.
 *
 * @param fontDescription The Pango font description string (e.g., "Arial Bold 12")
 * @return true if the font can be loaded, false otherwise
 */
static bool isFontDescriptionValid(const std::string& fontDescription) {
    if (fontDescription.empty()) {
        return false;
    }

    PangoFontMap* fontMap = xoj::fonts::fontMap();
    if (!fontMap) {
        return false;
    }

    // Create a temporary Pango context
    xoj::util::GObjectSPtr<PangoContext> context(pango_font_map_create_context(fontMap), xoj::util::adopt);
    if (!context) {
        return false;
    }

    // Parse the font description (PangoFontDescription is a boxed type, not GObject)
    PangoFontDescription* desc = pango_font_description_from_string(fontDescription.c_str());
    if (!desc) {
        return false;
    }

    // Try to load the font - this will find the best match
    // If the family doesn't exist at all, we should check that separately
    const char* family = pango_font_description_get_family(desc);
    bool familyValid = true;
    if (family) {
        familyValid = isFontFamilyAvailable(family);
    }

    // Load the font to verify it can be resolved with the specified attributes
    bool result = false;
    if (familyValid) {
        xoj::util::GObjectSPtr<PangoFont> font(pango_font_map_load_font(fontMap, context.get(), desc),
                                               xoj::util::adopt);
        result = (font != nullptr);
    }

    // Free the font description
    pango_font_description_free(desc);

    // If we got a font back, the description is valid (Pango will find closest match for style/weight)
    return result;
}

/**
 * Get list of available font families on the system
 *
 * @return table: A table containing:
 *                - families: array of font family names
 *                - current: index of the currently selected font (or nil if not found)
 *
 * Example:
 *   local fonts = app.getFonts()
 *   for i, family in ipairs(fonts.families) do
 *       print(i, family)
 *   end
 *   print("Current font index:", fonts.current)
 */
static int applib_getFonts(lua_State* L) {
    Plugin* plugin = Plugin::getPluginFromLua(L);
    Control* control = plugin->getControl();
    Settings* settings = control->getSettings();

    // Get the current font name for comparison
    std::string currentFontName = settings->getFont().getName();

    // Get the default Pango font map
    PangoFontMap* fontMap = xoj::fonts::fontMap();
    if (!fontMap) {
        return luaL_error(L, "Failed to get font map");
    }

    // Get font families
    PangoFontFamily** families = nullptr;
    int nFamilies = 0;
    pango_font_map_list_families(fontMap, &families, &nFamilies);

    // Create result table
    lua_newtable(L);

    // Create families array
    lua_newtable(L);
    int currentIndex = -1;
    for (int i = 0; i < nFamilies; i++) {
        const char* familyName = pango_font_family_get_name(families[i]);
        lua_pushstring(L, familyName);
        lua_rawseti(L, -2, i + 1);  // Lua arrays are 1-indexed

        // Check if this is the current font
        if (currentIndex == -1 && currentFontName == familyName) {
            currentIndex = i + 1;  // Lua is 1-indexed
        }
    }
    lua_setfield(L, -2, "families");

    // Set current index (or nil if not found)
    if (currentIndex != -1) {
        lua_pushinteger(L, currentIndex);
    } else {
        lua_pushnil(L);
    }
    lua_setfield(L, -2, "current");

    // Free the families array
    g_free(families);

    return 1;
}

/**
 * Get the current font for text tool
 *
 * @return table: A table with 'name' and 'size' fields representing the current font
 *
 * Example:
 *   local font = app.getFont()
 *   print(font.name)  -- "Arial"
 *   print(font.size)  -- 12
 */
static int applib_getFont(lua_State* L) {
    Plugin* plugin = Plugin::getPluginFromLua(L);
    Control* control = plugin->getControl();
    Settings* settings = control->getSettings();

    XojFont& currentFont = settings->getFont();

    lua_newtable(L);
    lua_pushstring(L, currentFont.getName().c_str());
    lua_setfield(L, -2, "name");
    lua_pushnumber(L, currentFont.getSize());
    lua_setfield(L, -2, "size");

    return 1;
}

/**
 * Set the current font for text tool
 *
 * @param font string|table: Either a Pango-style font description string (e.g., "Arial 12")
 *                           or a table with 'name' and/or 'size' fields
 *
 * The font family name is validated against the system's available fonts.
 * If the font is not available, an error is raised.
 *
 * Examples:
 *   app.setFont("Arial 12")
 *   app.setFont({name = "Arial", size = 12})
 *   app.setFont({name = "Arial"})  -- Only change font name
 *   app.setFont({size = 14})       -- Only change font size
 */
static int applib_setFont(lua_State* L) {
    Control* control = controlWithWindow(L);
    xoj::plugin::requireActionPermission(L, control, Action::FONT, "app.setFont()");
    Settings* settings = control->getSettings();

    // Ensure an argument was provided
    if (lua_gettop(L) < 1) {
        return luaL_error(L, "setFont requires one argument (string or table)");
    }

    XojFont newFont;

    // Parse font specification based on argument type
    if (lua_isstring(L, 1)) {
        // Handle Pango font description string
        const char* fontDesc = luaL_checkstring(L, 1);

        // Validate the complete font description (family + style/weight)
        if (!isFontDescriptionValid(fontDesc)) {
            return luaL_error(L, "Font description '%s' is not valid or not available on this system", fontDesc);
        }

        newFont = XojFont(fontDesc);

        // XojFont constructor handles format validation for string input
        if (newFont.getName().empty() || newFont.getSize() <= 0) {
            return luaL_error(L, "Invalid font specification");
        }
    } else if (lua_istable(L, 1)) {
        // Handle table - allow partial updates
        lua_getfield(L, 1, "name");
        lua_getfield(L, 1, "size");

        bool hasName = !lua_isnil(L, -2);
        bool hasSize = !lua_isnil(L, -1);

        // Validate inputs early
        if (!hasName && !hasSize) {
            lua_pop(L, 2);
            return luaL_error(L, "Font table must contain at least 'name' or 'size' field");
        }

        // Get current font for partial updates
        XojFont& currentFont = settings->getFont();
        std::string currentName = currentFont.getName();
        double currentSize = currentFont.getSize();

        // Extract and validate name if provided
        const char* name = currentName.c_str();
        if (hasName) {
            if (!lua_isstring(L, -2)) {
                lua_pop(L, 2);
                return luaL_error(L, "Font name must be a string");
            }
            name = lua_tostring(L, -2);
            if (strlen(name) == 0) {
                lua_pop(L, 2);
                return luaL_error(L, "Font name cannot be empty");
            }
            // Validate that the font family exists on the system
            if (!isFontFamilyAvailable(name)) {
                lua_pop(L, 2);
                return luaL_error(L, "Font family '%s' is not available on this system", name);
            }
        }

        // Extract and validate size if provided
        double size = currentSize;
        if (hasSize) {
            if (!lua_isnumber(L, -1)) {
                lua_pop(L, 2);
                return luaL_error(L, "Font size must be a number");
            }
            size = lua_tonumber(L, -1);
            if (!std::isfinite(size)) {
                lua_pop(L, 2);
                return luaL_error(L, "Font size must be a finite number");
            }
            if (size <= 0) {
                lua_pop(L, 2);
                return luaL_error(L, "Font size must be positive");
            }
        }

        lua_pop(L, 2);

        newFont = XojFont(name, size);
    } else {
        return luaL_error(L, "Font must be either a string or a table with 'name' and/or 'size' fields");
    }

    // Set the font and trigger UI update
    settings->setFont(newFont);
    std::string fontStr = newFont.asString();
    control->getActionDatabase()->fireChangeActionState(Action::FONT, fontStr.c_str());

    return 0;
}

/// Says which argument of the function is wrong
template <class Read>
static auto namedArgument(const char* name, Read read) {
    try {
        return read();
    } catch (const xoj::plugin::ScriptError& e) {
        throw xoj::plugin::ScriptError(std::string(name) + ": " + e.what());
    }
}

/**
 * The size which words take in an item of a drawing (kind "text"), without its anchor: in points in the preview of a
 * tool. A text there is never hinted, so this size holds at every zoom.
 *
 * @param text string
 * @param font {name:string, size:number}|nil as of a text item; nil, or a part left out: that of a new text element
 * @param width number|nil where the lines break
 * @return number width
 * @return number height
 *
 * Example:
 * local width, height = xoj.textSize("Total: 12", { name = "Sans", size = 10 })
 */
static int applib_textSize(lua_State* L) {
    lua_settop(L, 3);
    if (!lua_isnil(L, 2) && !lua_istable(L, 2)) {
        throw xoj::plugin::ScriptError("font: must be a font such as { name = \"Sans\", size = 12 }");
    }
    const Plugin* plugin = Plugin::getPluginFromLua(L);
    const XojFont& usual =
            plugin->getDrawingFont() ? *plugin->getDrawingFont() : plugin->getControl()->getSettings()->getFont();
    const XojFont font = xoj::plugin::api::textFontAt(L, 2, usual);
    // After the font, whose mistakes are errors of Lua
    const std::string text = namedArgument("text", [&] { return xoj::plugin::readText(L, 1); });
    double width = 0;
    if (!lua_isnil(L, 3)) {
        width = namedArgument("width", [&] { return xoj::plugin::readNumber(L, 3); });
        if (width <= 0) {
            throw xoj::plugin::ScriptError("width: the width has to be above 0 and at most 100000");
        }
    }
    std::string problem;
    const auto size = Drawing::textSize(text, font, width, problem);
    if (!size) {
        throw xoj::plugin::ScriptError(problem);
    }
    lua_pushnumber(L, size->x);
    lua_pushnumber(L, size->y);
    return 2;
}

const xoj::plugin::api::ApiReg xoj::plugin::api::textFunctions[] = {
        {"textSize", applib_textSize, xoj::plugin::Permission::NONE, xoj::plugin::api::ApiReg::InEdit::YES,
         xoj::plugin::api::IN_DRAW},
        {nullptr, nullptr}};

const xoj::plugin::api::ApiReg xoj::plugin::api::fontsFunctions[] = {
        {"getFonts", applib_getFonts, xoj::plugin::Permission::NONE, xoj::plugin::api::ApiReg::InEdit::YES,
         xoj::plugin::api::IN_DRAW},
        {"getFont", applib_getFont, xoj::plugin::Permission::NONE, xoj::plugin::api::ApiReg::InEdit::YES,
         xoj::plugin::api::IN_DRAW},
        {"setFont", applib_setFont, xoj::plugin::Permission::NONE, xoj::plugin::api::NOT_IN_EDIT},
        {nullptr, nullptr}};

#endif
