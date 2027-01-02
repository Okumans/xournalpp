/*
 * Xournal++
 *
 * Lua API, application library: files and folders
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#include "config-features.h"  // for ENABLE_PLUGINS

#ifdef ENABLE_PLUGINS

#include <cstring>
#include <exception>  // for exception
#include <memory>

#include <gtk/gtk.h>

#include "control/Control.h"
#include "control/ExportHelper.h"
#include "control/files/DocumentOpener.h"
#include "control/jobs/ExportParameters.h"
#include "plugin/Plugin.h"
#include "util/PathUtil.h"  // for clea...
#include "util/StringUtils.h"
#include "util/raii/GObjectSPtr.h"  // for GObjectSPtr (font validation)

#include "Common.h"
#include "Tables.h"

/**
 * Renames file 'from' to file 'to' in the file system.
 * Overwrites 'to' if it already exists.
 *
 * @param from string
 * @param to string
 * @return number|nil Returns 1 on success, and (nil, message) on failure.
 * @return string
 *
 * Example:
 *   assert(app.glib_rename("path/to/foo", "other/bar"))
 *
 * Preferred to os.rename() because it works across
 * partitions. Uses glib's rename function.
 *
 * Returns 1 on success, and (nil, message) on failure.
 */
static int applib_glib_rename(lua_State* L) {
    const char* fromPath = luaL_checkstring(L, 1);
    const char* toPath = luaL_checkstring(L, 2);

    GError* err = nullptr;
    xoj::util::GObjectSPtr<GFile> to(g_file_new_for_path(toPath), xoj::util::adopt);
    xoj::util::GObjectSPtr<GFile> from(g_file_new_for_path(fromPath), xoj::util::adopt);

    g_file_move(from.get(), to.get(), G_FILE_COPY_OVERWRITE, nullptr, nullptr, nullptr, &err);
    if (err) {
        // return nil, error message
        lua_pushnil(L);
        lua_pushfstring(L, "%s (error code: %d)", err->message, err->code);
        g_error_free(err);
        return 2;
    } else {
        // return 1
        lua_pushinteger(L, 1);
        return 1;
    }
}

/**
 * Exports the current document as a pdf or as a svg or png image
 *
 * The extension of outputFile (.pdf, .svg or .png, in any case) picks the format, any other is an error.
 *
 * @param opts {outputFile:string, range:string, background:string, progressiveMode: boolean, backend: string}
 *
 * Example 1:
 * app.export({["outputFile"] = "Test.pdf", ["range"] = "2-5; 7", ["background"] = "none", ["progressiveMode"] = true})
 * uses progressiveMode, so for each page of the document, instead of rendering one PDF page, the page layers are
 * rendered one by one to produce as many pages as there are layers.
 *
 * Example 2:
 * app.export({["outputFile"] = "Test.svg", ["range"] = "3-", ["background"] = "unruled"})
 *
 * Example 3:
 * app.export({["outputFile"] = "Test.png", ["layerRange"] = "1-2", ["background"] = "all", ["pngWidth"] = 800})
 *
 * Example 4:
 * app.export({["outputFile"] = "Test.pdf", ["backend"] = "cairo"})
 * uses the cairo backend for the PDF export, which has a proper support for cropped pages.
 **/
static int applib_export(lua_State* L) {
    Plugin* plugin = Plugin::getPluginFromLua(L);
    Control* control = plugin->getControl();

    // discard any extra arguments passed in
    lua_settop(L, 1);
    luaL_checktype(L, 1, LUA_TTABLE);

    lua_getfield(L, 1, "backend");
    lua_getfield(L, 1, "outputFile");
    lua_getfield(L, 1, "range");
    lua_getfield(L, 1, "layerRange");
    lua_getfield(L, 1, "background");
    lua_getfield(L, 1, "progressiveMode");
    lua_getfield(L, 1, "pngDpi");
    lua_getfield(L, 1, "pngWidth");
    lua_getfield(L, 1, "pngHeight");

    // stack now has following:
    //    1 = param table
    //   -9 = backend
    //   -8 = outputFile
    //   -7 = range
    //   -6 = layerRange
    //   -5 = background
    //   -4 = progressiveMode
    //   -3 = pngDpi
    //   -2 = pngWidth
    //   -1 = pngHeight

    const char* outputFile = luaL_optstring(L, -8, nullptr);
    const char* range = luaL_optstring(L, -7, nullptr);
    const char* layerRange = luaL_optstring(L, -6, nullptr);
    const char* background = luaL_optstring(L, -5, "all");
    const char* backend = luaL_optstring(L, -9, "default");
    bool progressiveMode = lua_toboolean(L, -4);  // true unless nil or false
    int pngDpi = static_cast<int>(luaL_optinteger(L, -3, -1));
    int pngWidth = static_cast<int>(luaL_optinteger(L, -2, -1));
    int pngHeight = static_cast<int>(luaL_optinteger(L, -1, -1));

    ExportBackgroundType bgType = EXPORT_BACKGROUND_ALL;
    if (strcmp(background, "unruled") == 0) {
        bgType = EXPORT_BACKGROUND_UNRULED;
    } else if (strcmp(background, "none") == 0) {
        bgType = EXPORT_BACKGROUND_NONE;
    }


    /* "backend" selects the PDF export backend ("qpdf" or "cairo").
         The Cairo backend correctly handles cropped PDF pages where the crop box
         origin differs from the media box, avoiding text shifting on export (#7316).
         Defaults to "qpdf" for backwards compatibility. */

    PdfExportBackend backendType = PdfExportBackend::DEFAULT;
    backendType = PdfExportBackend::fromString(backend);

    if (outputFile == nullptr) {
        return luaL_error(L, "Missing output file!");
    }

    bool isPdf = false;
    bool isImage = false;
    {  // luaL_error() leaves the function without running destructors
        const fs::path file = fs::path(outputFile);
        isPdf = StringUtils::toLowerCase(std::string(char_cast(file.extension().u8string()))) == ".pdf";
        isImage = ExportHelper::isImageFileName(file);
    }
    if (!isPdf && !isImage) {
        return luaL_error(L, "Unsupported export format: the output file must end in .pdf, .svg or .png");
    }

    if (control->getExports().isWriting(outputFile)) {
        return luaL_error(L, "Another export is still writing this file");
    }

    try {
        if (isPdf) {
            ExportHelper::exportPdf(control->handToOutput(), outputFile, range, layerRange, bgType, progressiveMode,
                                    backendType);
        } else {
            ExportHelper::exportImg(control->handToOutput(), outputFile, range, layerRange, pngDpi, pngWidth, pngHeight,
                                    bgType);
        }
    } catch (const std::exception& e) {
        return luaL_error(L, "Error exporting document: %s", e.what());
    }

    return 0;
}


/**
 * Opens a file and by default asks the user what to do with the old document.
 * Returns false if the file could not be opened. While the user still has to answer a question, the outcome is not
 * known yet and true is returned.
 *
 * @param path string
 * @param pageNr integer scroll to this page (defaults to 1)
 * @param oldDocument boolean don't ask weather to save the old document? (defaults to false)
 * @return boolean success
 *
 * Example 1: local success = app.openFile("home/username/bg.pdf")
 *            asks what to do with the old document and loads the file afterwards, scrolls to top
 *
 * Example 2: local sucess = app.openFile("home/username/paintings.xopp", 3, true)
 *            opens the file, scrolls to the 3rd page and does not ask to save the old document
 */
static int applib_openFile(lua_State* L) {
    Control* control = controlWithWindow(L);

    const char* filename = luaL_checkstring(L, 1);

    int scrollToPage = 0;  // by default scroll to the same page like last time
    if (lua_isinteger(L, 2)) {
        scrollToPage = static_cast<int>(lua_tointeger(L, 2));
    }

    bool forceOpen = false;  // by default asks the user
    if (lua_isboolean(L, 3)) {
        forceOpen = lua_toboolean(L, 3);
    }

    auto outcome = std::make_shared<std::optional<bool>>();
    control->getDocumentOpener().openFile(
            fs::path(filename), [outcome](bool success) { *outcome = success; }, scrollToPage - 1, forceOpen);
    lua_pushboolean(L, outcome->value_or(true));  // Todo replace with callback
    return 1;
}

/**
 * Get the plugin's folder for writing one of
 * - config files
 * - data files
 * - state files
 * and forces it to exist.
 *
 * @param type string "config", "data" or "state"
 * @return string file path
 *
 * Example 1: local configFolder = app.getFolder("config")
 *
 * Example 2: local stateFolder = app.getFolder("state")
 *
 */
static int applib_getFolder(lua_State* L) {
    Plugin* plugin = Plugin::getPluginFromLua(L);
    auto pluginName = plugin->getName();

    // Discard any extra arguments passed in
    lua_settop(L, 1);
    const char* type = luaL_checkstring(L, 1);
    fs::path p{};
    if (strcmp(type, "config") == 0) {
        p = Util::getConfigSubfolder("plugin-settings");
    } else if (strcmp(type, "state") == 0) {
        p = Util::getStateSubfolder("plugin-state");
    } else if (strcmp(type, "data") == 0) {
        p = Util::getDataSubfolder("plugin-data");
    } else {
        return luaL_error(L, "Unsupported folder type '%s'", type);
    }
    p /= pluginName;
    Util::ensureFolderExists(p);
    lua_pushstring(L, p.string().c_str());
    return 1;
}

const xoj::plugin::api::ApiReg xoj::plugin::api::filesFunctions[] = {
        {"glib_rename", applib_glib_rename, xoj::plugin::Permission::FILES, xoj::plugin::api::NOT_DRAWING},
        {"getFolder", applib_getFolder, xoj::plugin::Permission::FILES, xoj::plugin::api::ApiReg::InEdit::YES,
         xoj::plugin::api::IN_DRAW},
        {"export", applib_export, xoj::plugin::Permission::FILES, xoj::plugin::api::NOT_IN_EDIT},
        {"openFile", applib_openFile, xoj::plugin::Permission::FILES | xoj::plugin::Permission::EDIT,
         xoj::plugin::api::NOT_IN_EDIT},
        {nullptr, nullptr}};

#endif
