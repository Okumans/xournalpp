/*
 * Xournal++
 *
 * Lua API, xoj.image: the bytes of a picture file, for previews of tools and new elements, and those of an element
 *
 * @license GNU GPLv2 or later
 */

#include "config-features.h"  // for ENABLE_PLUGINS

#ifdef ENABLE_PLUGINS

#include <algorithm>  // for max
#include <cmath>      // for lround
#include <fstream>  // for ifstream
#include <memory>   // for make_shared, shared_ptr
#include <new>      // for placement new
#include <string>   // for string
#include <string_view>  // for string_view
#include <utility>      // for move

#include "model/Drawing.h"             // for Drawing
#include "model/Image.h"               // for Image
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

/// @param name how the script knows the picture, in quotes
void checkFileSize(size_t size, const std::string& name) {
    if (size > Drawing::MAX_IMAGE_BYTES) {
        throw ScriptError(name + " cannot be used: a picture file has at most 16 MiB");
    }
}

/// The file as it is
std::shared_ptr<const std::string> readBytes(const fs::path& file, const std::string& name) {
    std::error_code error;
    if (file.empty() || !fs::is_regular_file(file, error)) {
        throw ScriptError("there is no picture \"" + name + "\"");
    }
    const auto size = fs::file_size(file, error);
    if (error) {
        throw ScriptError("\"" + name + "\" cannot be read");
    }
    checkFileSize(size, "\"" + name + "\"");
    std::string bytes(static_cast<size_t>(size), '\0');
    std::ifstream in(file, std::ios::binary);
    if (!in.read(bytes.data(), static_cast<std::streamsize>(size))) {
        throw ScriptError("\"" + name + "\" cannot be read");
    }
    return std::make_shared<const std::string>(std::move(bytes));
}

/**
 * Looks whether the bytes are a picture which can be used, and begins to unpack it beside the main thread.
 * @param name how the script knows it, in quotes
 */
std::shared_ptr<PictureDecoding> startDecoding(lua_State* L, const std::shared_ptr<const std::string>& bytes,
                                               const std::string& name) {
    const auto fail = [&](const char* what) { return ScriptError(name + what); };
    checkFileSize(bytes->size(), name);
    // Before anything is decoded, and not by a loader: see pixelCountOfHeader()
    if (const auto pixels = xoj::media::pixelCountOfHeader(*bytes); pixels && *pixels > Drawing::MAX_IMAGE_PIXELS) {
        throw fail(" cannot be used: a picture has at most 16 megapixels");
    }
    const auto format = xoj::media::probeEncodedImage(*bytes).format;
    if (format != xoj::media::ImageFormat::Png && format != xoj::media::ImageFormat::Jpeg) {
        throw fail(": only PNG and JPEG pictures can be used");
    }
    const auto header = xoj::media::inspectPicture(*bytes);
    if (!header) {
        throw fail(": the picture cannot be read");
    }
    if (header->size.width > MAX_SIDE || header->size.height > MAX_SIDE) {
        throw fail(" cannot be used: a picture is at most 32767 pixels wide and high");
    }

    const auto& held = Plugin::getPluginFromLua(L)->getPictureAllowance();
    const size_t wanted = PictureDecoding::costOf(*bytes, header->size);
    if (*held + wanted > MAX_HELD_PIXELS) {
        // Those which the script has let go: Lua sees a few bytes of each and does not hurry
        lua_gc(L, LUA_GCCOLLECT, 0);
        if (*held + wanted > MAX_HELD_PIXELS) {
            throw ScriptError("the plugin holds too many pictures: at most 100 megapixels together. Keep only those "
                              "which are needed");
        }
    }

    // Once: a drawing which holds the same bytes uses it
    auto decoding = PictureDecoding::start(bytes, header->size, held);
    if (!header->sureSize && !decoding->wait()) {
        throw fail(": the picture cannot be read");
    }
    return decoding;
}

ScriptImage& newImage(lua_State* L) {
    auto* image = new (lua_newuserdata(L, sizeof(ScriptImage))) ScriptImage;
    luaL_setmetatable(L, METATABLE);
    return *image;
}

/// The table { bytes = } at index 1. Pushes the bytes. May raise a Lua error
void pushGivenBytes(lua_State* L) {
    lua_pushnil(L);
    while (lua_next(L, 1) != 0) {
        lua_pop(L, 1);
        if (lua_type(L, -1) != LUA_TSTRING || std::string_view(lua_tostring(L, -1)) != "bytes") {
            luaL_error(L, "xoj.image: there is no option \"%s\" beside \"bytes\"",
                       lua_type(L, -1) == LUA_TSTRING ? lua_tostring(L, -1) : luaL_typename(L, -1));
        }
    }
    lua_pushliteral(L, "bytes");
    if (lua_rawget(L, 1) != LUA_TSTRING) {
        luaL_error(L, "xoj.image: \"bytes\" must be a text, the content of a picture file");
    }
}

}  // namespace

/**
 * Reads a picture, a PNG or JPEG file: one in the folder of the plugin, one which the user chose in a field of the kind
 * "file" (see xoj.dialog and xoj.settings.add), or with the permission "files" any. Load it once, at the top of the
 * script, and use it in every preview and new element. Its fields `width` and `height` are its pixels.
 *
 * Or one which the script has made or got itself: `xoj.image{ bytes = data }`, where `data` is the content of such a
 * file. The same rules hold for it. The picture of an element is Element.image.
 *
 * Reading the file does not wait for the picture to be unpacked, which takes long for a large one. An error at once:
 * there is no such file, it may not be read, it has more than 16 MiB or 16 megapixels or a side of more than 32767
 * pixels, it is not a PNG or JPEG picture, it is a PNG which ends too soon or lacks a part, or a JPEG which ends before
 * its pixels begin. A JPEG which is cut off within its pixels is shown as far as it goes. Damaged pixels show only when
 * the picture is unpacked: then `onReady` is told, a panel shows the label in its place, and a preview or
 * layer:insert() is an error.
 *
 * The pictures which a plugin holds have at most 100 megapixels together: those which the script or a panel still has.
 * A file with more bytes than four for each pixel counts as if it had a pixel for each four bytes.
 *
 * @param name string|{bytes:string} the file, such as "stamp.png", or the content of one
 * @param opts? {onReady:fun(ok:boolean, message:string|nil)} onReady: called once, from the main loop, when the picture
 *                                is unpacked: with true, or with false and what is wrong. Not after the plugin was
 *                                switched off or loaded again
 * @return Image
 *
 * Example: local stamp = xoj.image("stamp.png", { onReady = function(ok, why) print(ok, why) end })
 */
static int applib_image(lua_State* L) {
    lua_settop(L, 2);
    // A Lua error skips destructors: the arguments are checked before there are objects
    const bool isFile = lua_type(L, 1) != LUA_TTABLE;
    const char* name = isFile ? luaL_checkstring(L, 1) : nullptr;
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
    if (!isFile) {
        pushGivenBytes(L);
    }
    const int given = lua_gettop(L);
    ScriptImage* image = &newImage(L);

    Plugin* plugin = Plugin::getPluginFromLua(L);
    // How long a picture takes is not up to the script
    const ScriptClock::Uncounted reading(plugin->getClock());
    const std::string shownName = isFile ? "\"" + std::string(name) + "\"" : "\"bytes\"";
    if (isFile) {
        image->bytes = readBytes(findPicture(*plugin, name), name);
    } else {
        size_t size = 0;
        const char* bytes = lua_tolstring(L, given, &size);
        checkFileSize(size, shownName);
        image->bytes = std::make_shared<const std::string>(bytes, size);
    }
    image->decoding = startDecoding(L, image->bytes, shownName);
    const auto size = image->decoding->size();
    image->width = size.width;
    image->height = size.height;
    image->format = xoj::media::probeEncodedImage(*image->bytes).formatName;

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
    const std::string_view field = lua_type(L, 2) == LUA_TSTRING ? lua_tostring(L, 2) : "";
    if (field == "width") {
        lua_pushinteger(L, image->width);
    } else if (field == "height") {
        lua_pushinteger(L, image->height);
    } else if (field == "bytes") {
        lua_pushlstring(L, image->bytes->data(), image->bytes->size());
    } else if (field == "format" && !image->format.empty()) {
        lua_pushlstring(L, image->format.data(), image->format.size());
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

ScriptImage imageOf(const Image& element) {
    const auto& size = element.getNaturalSize();
    return {.bytes = element.getSharedData(),
            .decoding = nullptr,
            .width = std::max(1, static_cast<int>(std::lround(size.width))),
            .height = std::max(1, static_cast<int>(std::lround(size.height))),
            .format = element.getImageFormatName(),
            .ofElement = true};
}

void pushImage(lua_State* L, ScriptImage image) { newImage(L) = std::move(image); }

void putInto(lua_State* L, Image& element, ScriptImage& image) {
    if (!image.ofElement) {
        needPixels(L, image);
    }
    element.setImage(image.bytes);
    // Known already: the element need not unpack it
    element.setNaturalSize({static_cast<double>(image.width), static_cast<double>(image.height)});
}

std::shared_ptr<PictureDecoding> decodingOf(lua_State* L, ScriptImage& image) {
    if (!image.decoding) {
        const ScriptClock::Uncounted waiting(Plugin::getPluginFromLua(L)->getClock());
        image.decoding = startDecoding(L, image.bytes, "the picture of this element");
    }
    return image.decoding;
}

void needPixels(lua_State* L, ScriptImage& image) {
    // How long a picture takes is not up to the script
    const ScriptClock::Uncounted waiting(Plugin::getPluginFromLua(L)->getClock());
    if (!decodingOf(L, image)->wait()) {
        throw ScriptError("the picture cannot be read");
    }
}

ScriptImage* toImage(lua_State* L, int index) { return static_cast<ScriptImage*>(luaL_testudata(L, index, METATABLE)); }

const ApiReg imageFunctions[] = {{"image", applib_image, xoj::plugin::Permission::NONE,
                                  xoj::plugin::api::ApiReg::InEdit::YES, xoj::plugin::api::IN_DRAW},
                                 {nullptr, nullptr}};

}  // namespace xoj::plugin::api

#endif
