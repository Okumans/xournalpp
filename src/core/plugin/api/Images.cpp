/*
 * Xournal++
 *
 * Lua API, xoj.image: the bytes of a picture file, for previews of tools and new elements
 *
 * @license GNU GPLv2 or later
 */

#include "config-features.h"  // for ENABLE_PLUGINS

#ifdef ENABLE_PLUGINS

#include <cstring>  // for strcmp
#include <fstream>  // for ifstream
#include <memory>   // for make_shared, shared_ptr
#include <new>      // for placement new
#include <string>   // for string
#include <string_view>

#include <cairo.h>

#include "model/Drawing.h"             // for Drawing
#include "model/ImageCodec.h"          // for pixelCountOfHeader
#include "plugin/Plugin.h"             // for Plugin
#include "plugin/PluginPermissions.h"  // for resolveInsidePluginFolder
#include "util/PathUtil.h"             // for fromGFilename

#include "Common.h"
#include "Tables.h"

namespace {

using xoj::plugin::ScriptError;
using xoj::plugin::api::ScriptImage;

constexpr const char* METATABLE = "xoj.Image";

fs::path findPicture(const Plugin& plugin, const std::string& name) {
    const fs::path given = Util::fromGFilename(name.c_str());
    if (plugin.hasPermission(xoj::plugin::Permission::FILES)) {
        return given.is_absolute() ? given : plugin.getPath() / given;
    }
    if (const auto picked = plugin.findPickedPicture(name)) {
        return *picked;
    }
    xoj::plugin::PathCheck check = xoj::plugin::PathCheck::MISSING;
    auto inside = xoj::plugin::resolveInsidePluginFolder(plugin.getPath(), given, &check, true);
    if (check == xoj::plugin::PathCheck::OUTSIDE) {
        throw ScriptError("\"" + name +
                          "\" is outside of the plugin's folder: that needs the permission \"files\" (add "
                          "permissions=files under [plugin] in plugin.ini), or a "
                          "field of the kind \"file\" in which the user chooses the picture");
    }
    return inside.value_or(fs::path());
}

/// The file as it is
std::shared_ptr<const std::string> readBytes(const fs::path& file, const std::string& name) {
    std::error_code error;
    if (file.empty() || !fs::is_regular_file(file, error)) {
        throw ScriptError("there is no picture \"" + name + "\"");
    }
    const auto size = fs::file_size(file, error);
    if (error || size > Drawing::MAX_IMAGE_BYTES) {
        throw ScriptError("\"" + name + "\" cannot be used: a picture file has at most 16 MiB");
    }
    std::string bytes(static_cast<size_t>(size), '\0');
    std::ifstream in(file, std::ios::binary);
    if (!in.read(bytes.data(), static_cast<std::streamsize>(size))) {
        throw ScriptError("\"" + name + "\" cannot be read");
    }
    return std::make_shared<const std::string>(std::move(bytes));
}

}  // namespace

/**
 * Reads a picture, a PNG or JPEG file: one in the folder of the plugin, one which the user chose in a field of the kind
 * "file" (see xoj.dialog and xoj.settings.add), or with the permission "files" any. Load it once, at the top of the
 * script, and use it in every preview and new element. Its fields `width` and `height` are its pixels.
 *
 * @param name string the file, such as "stamp.png"
 * @return Image
 *
 * Example: local stamp = xoj.image("stamp.png")
 */
static int applib_image(lua_State* L) {
    const char* name = luaL_checkstring(L, 1);
    auto* image = new (lua_newuserdata(L, sizeof(ScriptImage))) ScriptImage;
    luaL_setmetatable(L, METATABLE);

    Plugin* plugin = Plugin::getPluginFromLua(L);
    // How long a picture takes is not up to the script
    const ScriptClock::Uncounted reading(plugin->getClock());
    image->bytes = readBytes(findPicture(*plugin, name), name);

    // Before anything is decoded, and not by a loader: see pixelCountOfHeader()
    if (const auto pixels = xoj::media::pixelCountOfHeader(*image->bytes);
        pixels && *pixels > Drawing::MAX_IMAGE_PIXELS) {
        throw ScriptError("\"" + std::string(name) + "\" cannot be used: a picture has at most 16 megapixels");
    }

    // Unpacked now, so that a broken picture is an error here, and once: a drawing which holds it keeps it
    DrawingItem item;
    item.type = DrawingItem::Type::Image;
    item.box = {0, 0, 1, 1};
    item.image = image->bytes;
    Drawing::Problem problem;
    image->unpacked = Drawing::make({item}, problem);
    if (!image->unpacked) {
        // Without the place in the drawing which was made to try it
        throw ScriptError("\"" + std::string(name) + "\": " + problem.what);
    }
    cairo_surface_t* surface = image->unpacked->imageOf(0);
    image->width = cairo_image_surface_get_width(surface);
    image->height = cairo_image_surface_get_height(surface);
    return 1;
}

static int applib_imageIndex(lua_State* L) {
    const auto* image = static_cast<const ScriptImage*>(luaL_checkudata(L, 1, METATABLE));
    const char* field = lua_tostring(L, 2);
    if (field && std::strcmp(field, "width") == 0) {
        lua_pushinteger(L, image->width);
    } else if (field && std::strcmp(field, "height") == 0) {
        lua_pushinteger(L, image->height);
    } else {
        lua_pushnil(L);
    }
    return 1;
}

static int applib_imageGc(lua_State* L) {
    static_cast<ScriptImage*>(luaL_checkudata(L, 1, METATABLE))->~ScriptImage();
    return 0;
}

namespace xoj::plugin::api {

void openImages(lua_State* L) {
    luaL_newmetatable(L, METATABLE);
    pushGuarded(L, applib_imageIndex);
    lua_setfield(L, -2, "__index");
    lua_pushcfunction(L, applib_imageGc);
    lua_setfield(L, -2, "__gc");
    lua_pushliteral(L, "xoj.Image");  // the script cannot take the metatable and call __gc itself
    lua_setfield(L, -2, "__metatable");
    lua_pop(L, 1);
}

const ScriptImage* toImage(lua_State* L, int index) {
    return static_cast<const ScriptImage*>(luaL_testudata(L, index, METATABLE));
}

const ApiReg imageFunctions[] = {{"image", applib_image, xoj::plugin::Permission::NONE,
                                  xoj::plugin::api::ApiReg::InEdit::YES, xoj::plugin::api::IN_DRAW},
                                 {nullptr, nullptr}};

}  // namespace xoj::plugin::api

#endif
