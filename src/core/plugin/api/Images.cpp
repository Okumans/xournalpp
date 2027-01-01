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
#include "model/ImageCodec.h"          // for pixelCountOfHeader, inspectPicture
#include "model/PictureDecoding.h"     // for PictureDecoding
#include "plugin/Plugin.h"             // for Plugin
#include "plugin/PluginPermissions.h"  // for resolveInsidePluginFolder
#include "util/PathUtil.h"             // for fromGFilename

#include "Common.h"
#include "Tables.h"

namespace {

using xoj::plugin::ScriptError;
using xoj::plugin::api::ScriptImage;

constexpr const char* METATABLE = "xoj.Image";
/// The most one side of a picture may have: cairo holds no more
constexpr int MAX_SIDE = 32767;
/// The most pixels which the pictures of a plugin may have together, while it holds them
constexpr size_t MAX_HELD_PIXELS = 100'000'000;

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
 * Reading the file does not wait for the picture to be unpacked, which takes long for a large one. An error at once:
 * there is no such file, it may not be read, it has more than 16 MiB or 16 megapixels or a side of more than 32767
 * pixels, it is not a PNG or JPEG picture, it is a PNG which ends too soon or lacks a part, or a JPEG which ends before
 * its pixels begin. A JPEG which is cut off within its pixels is shown as far as it goes. Damaged pixels show only when
 * the picture is unpacked: then `onReady` is told, a panel shows the label in its place, and a preview or
 * layer:insert() is an error.
 *
 * The pictures which a plugin holds have at most 100 megapixels together: those which the script or a panel still has.
 *
 * @param name string the file, such as "stamp.png"
 * @param opts? {onReady:fun(ok:boolean, message:string|nil)} onReady: called once, from the main loop, when the picture
 *                                is unpacked: with true, or with false and what is wrong. Not after the plugin was
 *                                switched off or loaded again
 * @return Image
 *
 * Example: local stamp = xoj.image("stamp.png", { onReady = function(ok, why) print(ok, why) end })
 */
static int applib_image(lua_State* L) {
    lua_settop(L, 2);
    const char* name = luaL_checkstring(L, 1);
    // A Lua error skips destructors: the arguments are checked before there are objects
    int onReadyType = LUA_TNIL;
    if (!lua_isnil(L, 2)) {
        luaL_checktype(L, 2, LUA_TTABLE);
        onReadyType = lua_getfield(L, 2, "onReady");
        if (onReadyType != LUA_TNIL && onReadyType != LUA_TFUNCTION) {
            return luaL_error(L, "\"onReady\" must be a function");
        }
        // It would be called later, and could then do what draw cannot
        if (onReadyType == LUA_TFUNCTION && Plugin::getPluginFromLua(L)->isDrawing()) {
            return luaL_error(L, "xoj.image: \"onReady\" cannot be used while a drawing is drawn");
        }
    } else {
        lua_pushnil(L);
    }
    const int onReady = lua_gettop(L);
    auto* image = new (lua_newuserdata(L, sizeof(ScriptImage))) ScriptImage;
    luaL_setmetatable(L, METATABLE);

    Plugin* plugin = Plugin::getPluginFromLua(L);
    // How long a picture takes is not up to the script
    const ScriptClock::Uncounted reading(plugin->getClock());
    image->bytes = readBytes(findPicture(*plugin, name), name);
    const auto fail = [name](const char* what) { return ScriptError("\"" + std::string(name) + "\"" + what); };

    // Before anything is decoded, and not by a loader: see pixelCountOfHeader()
    if (const auto pixels = xoj::media::pixelCountOfHeader(*image->bytes);
        pixels && *pixels > Drawing::MAX_IMAGE_PIXELS) {
        throw fail(" cannot be used: a picture has at most 16 megapixels");
    }
    const auto format = xoj::media::probeEncodedImage(*image->bytes).format;
    if (format != xoj::media::ImageFormat::Png && format != xoj::media::ImageFormat::Jpeg) {
        throw fail(": only PNG and JPEG pictures can be used");
    }
    const auto header = xoj::media::inspectPicture(*image->bytes);
    if (!header) {
        throw fail(": the picture cannot be read");
    }
    if (header->size.width > MAX_SIDE || header->size.height > MAX_SIDE) {
        throw fail(" cannot be used: a picture is at most 32767 pixels wide and high");
    }

    const auto& held = plugin->getPictureAllowance();
    const size_t wanted = static_cast<size_t>(header->size.width) * static_cast<size_t>(header->size.height);
    if (*held + wanted > MAX_HELD_PIXELS) {
        // Those which the script has let go: Lua sees a few bytes of each and does not hurry
        lua_gc(L, LUA_GCCOLLECT, 0);
        if (*held + wanted > MAX_HELD_PIXELS) {
            throw ScriptError("the plugin holds too many pictures: at most 100 megapixels together. Keep only those "
                              "which are needed");
        }
    }

    // Unpacked beside the main thread, once: a drawing which holds the same bytes uses it
    image->decoding = PictureDecoding::start(image->bytes, header->size, held);
    if (!header->sureSize && !image->decoding->wait()) {
        throw fail(": the picture cannot be read");
    }
    const auto size = image->decoding->size();
    image->width = size.width;
    image->height = size.height;

    if (onReadyType == LUA_TFUNCTION) {
        lua_pushvalue(L, onReady);
        auto run = std::make_shared<const LuaFunction>(*plugin, L);  // takes it off the stack
        // Not the picture itself: it would keep itself
        image->decoding->unpackInAnyCase();
        image->decoding->whenDone(
                plugin->bind([plugin, run = std::move(run)](bool readable) { plugin->tellPicture(run, readable); }));
    }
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
    pushReader(L, applib_imageIndex);
    lua_setfield(L, -2, "__index");
    lua_pushcfunction(L, applib_imageGc);
    lua_setfield(L, -2, "__gc");
    lua_pushliteral(L, "xoj.Image");  // the script cannot take the metatable and call __gc itself
    lua_setfield(L, -2, "__metatable");
    lua_pop(L, 1);
}

void needPixels(lua_State* L, const ScriptImage& image) {
    // How long a picture takes is not up to the script
    const ScriptClock::Uncounted waiting(Plugin::getPluginFromLua(L)->getClock());
    if (!image.decoding->wait()) {
        throw ScriptError("the picture cannot be read");
    }
}

const ScriptImage* toImage(lua_State* L, int index) {
    return static_cast<const ScriptImage*>(luaL_testudata(L, index, METATABLE));
}

const ApiReg imageFunctions[] = {{"image", applib_image, xoj::plugin::Permission::NONE,
                                  xoj::plugin::api::ApiReg::InEdit::YES, xoj::plugin::api::IN_DRAW},
                                 {nullptr, nullptr}};

}  // namespace xoj::plugin::api

#endif
