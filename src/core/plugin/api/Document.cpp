/*
 * Xournal++
 *
 * Lua API, module xoj.document: pages, layers and elements by handles, and edits
 *
 * A handle is a userdata with the id of the thing and the number of its document, and nothing else. All that can be
 * wrong is thrown as a C++ exception (ScriptError), which applib_guarded() turns into a Lua error: so there may be
 * objects alive.
 *
 * @license GNU GPLv2 or later
 */

#include "config-features.h"  // for ENABLE_PLUGINS

#ifdef ENABLE_PLUGINS

#include <algorithm>         // for find, min
#include <array>             // for array
#include <cstdint>           // for uint64_t
#include <initializer_list>  // for initializer_list
#include <memory>            // for make_shared, make_unique
#include <optional>          // for optional
#include <span>              // for span
#include <string>            // for string
#include <string_view>       // for string_view
#include <utility>           // for move, pair
#include <vector>            // for vector

#include <glib.h>  // for g_ascii_iscntrl

#include "control/edit/DocumentEditor.h"       // for EditResult
#include "control/edit/Transaction.h"          // for Transaction, Refusal
#include "model/Image.h"                       // for Image
#include "model/Layer.h"                       // for Layer
#include "model/LinkTarget.h"                  // for LinkTarget, LinkNavigator, PageNumbers
#include "model/PageBackground.h"              // for PageBackground
#include "model/PluginData.h"                  // for PluginData
#include "model/XojPage.h"                     // for XojPage
#include "model/kinds/ElementKind.h"           // for kindOf, findKind, makeElement
#include "plugin/DocumentValues.h"             // for pushValue, readValue
#include "plugin/LuaJson.h"                    // for toJson, pushJson
#include "plugin/ScriptDocument.h"             // for ScriptDocument, DocumentNumber, DocumentWindow
#include "plugin/ScriptDocuments.h"            // for ScriptDocuments
#include "util/Json.h"                         // for parse
#include "util/Util.h"                         // for npos
#include "view/background/PagePattern.h"       // for findPagePattern

#include "Common.h"
#include "Tables.h"

namespace {

using xoj::edit::EditResult;
using xoj::edit::Refusal;
using xoj::edit::Transaction;
using xoj::kinds::ElementKind;
using xoj::kinds::Property;
using xoj::kinds::PropertyValue;
using xoj::plugin::DocumentNumber;
using xoj::plugin::DocumentWindow;
using xoj::plugin::EditRefused;
using xoj::plugin::ScriptDocument;
using xoj::plugin::ScriptDocuments;
using xoj::plugin::ScriptError;

// The errors which edit() turns into a result. Without a place in the script: they are compared
constexpr const char* BUSY = "busy: the user has this text open in the text editor";
constexpr const char* CHANGED = "changed: the document was changed by somebody else during the edit";

// ---- Handles

template <class Id>
constexpr const char* METATABLE = nullptr;
template <>
constexpr const char* METATABLE<PageId> = "xoj.Page";
template <>
constexpr const char* METATABLE<LayerId> = "xoj.Layer";
template <>
constexpr const char* METATABLE<ElementId> = "xoj.Element";

template <class Id>
constexpr const char* THING = nullptr;
template <>
constexpr const char* THING<PageId> = "page";
template <>
constexpr const char* THING<LayerId> = "layer";
template <>
constexpr const char* THING<ElementId> = "element";
/// In the place of an id, for what is kept on the document itself
using WholeDocument = ScriptDocument::WholeDocument;
template <>
constexpr const char* THING<WholeDocument> = "document";

/// What a script holds. The id alone would not do: a copy of a document has the same ones for all that is in it
template <class Id>
struct Handle {
    DocumentNumber document;
    Id id;
    bool operator==(const Handle&) const = default;
};

template <class Id>
void pushHandle(lua_State* L, const ScriptDocument& doc, Id id) {
    *static_cast<Handle<Id>*>(lua_newuserdata(L, sizeof(Handle<Id>))) = {doc.getNumber(), id};
    luaL_setmetatable(L, METATABLE<Id>);
}

/// nullptr if there is something else
template <class Id>
const Handle<Id>* testHandle(lua_State* L, int index) {
    return static_cast<const Handle<Id>*>(luaL_testudata(L, index, METATABLE<Id>));
}

template <class Id>
const Handle<Id>& readHandle(lua_State* L, int index) {
    return *static_cast<const Handle<Id>*>(luaL_checkudata(L, index, METATABLE<Id>));
}

/// The id of the thing on which a function is called
template <class Id>
Id checkHandle(lua_State* L) {
    return readHandle<Id>(L, 1).id;
}

template <class Id>
void pushHandles(lua_State* L, const ScriptDocument& doc, const std::vector<Id>& ids) {
    lua_createtable(L, static_cast<int>(ids.size()), 0);
    lua_Integer n = 0;
    for (const Id id: ids) {
        pushHandle(L, doc, id);
        lua_rawseti(L, -2, ++n);
    }
}

/// The one in the window, which is that of the functions of xoj.document
ScriptDocument& openDocument(lua_State* L) {
    ScriptDocument* document = ScriptDocument::of(L);
    if (!document) {
        throw ScriptError("there is no document");
    }
    return *document;
}

/// The one of the handle on which a function is called. nullptr if it is gone
template <class Id>
ScriptDocument* findDocument(lua_State* L) {
    const ScriptDocuments* all = ScriptDocuments::of(L);
    return all ? all->find(readHandle<Id>(L, 1).document) : nullptr;
}
template <class Id>
ScriptDocument& documentOf(lua_State* L) {
    ScriptDocument* document = findDocument<Id>(L);
    if (!document) {
        // All but the open one are there for a job
        throw ScriptError("this job has ended");
    }
    return *document;
}

/// The id of another handle which a function gets. It has to be of the same document: in `doc` its id could be that of
/// another thing
template <class Id>
Id idIn(const ScriptDocument& doc, const Handle<Id>& handle) {
    if (handle.document != doc.getNumber()) {
        throw ScriptError(std::string("the ") + THING<Id> + " is of another document");
    }
    return handle.id;
}

/// `id` was not found
template <class Id>
[[noreturn]] void throwGone(ScriptDocument& doc, Id) {
    const Transaction* edit = doc.getEdit();
    if (edit && edit->whyNot() == Refusal::DOCUMENT_CHANGED) {
        throw EditRefused(CHANGED);
    }
    throw ScriptError(std::string("this ") + THING<Id> + " is not in the document (any more)");
}

/// The edit has refused something with `id`
template <class Id>
[[noreturn]] void throwRefused(ScriptDocument& doc, Id id, const char* notPossible = "this is not possible") {
    switch (doc.getEdit()->whyNot()) {
        case Refusal::BUSY:
            throw EditRefused(BUSY);
        case Refusal::NOT_POSSIBLE:
            throw ScriptError(notPossible);
        default:
            throwGone(doc, id);
    }
}

Transaction& editOf(lua_State* L, ScriptDocument& doc) {
    if (!doc.getEdit()) {
        if (&doc != ScriptDocument::of(L)) {
            throw ScriptError("these pages cannot be changed: an export works on a copy");
        }
        throw ScriptError("changes are made inside of xoj.document.edit(text, function() ... end)");
    }
    return *doc.getEdit();
}

auto pageInfo(ScriptDocument& doc, PageId id) -> ScriptDocument::PageInfo {
    auto info = doc.getPage(id);
    if (!info) {
        throwGone(doc, id);
    }
    return *std::move(info);
}
auto layerInfo(ScriptDocument& doc, LayerId id) -> ScriptDocument::LayerInfo {
    auto info = doc.getLayer(id);
    if (!info) {
        throwGone(doc, id);
    }
    return *std::move(info);
}
LayerId layerOf(ScriptDocument& doc, ElementId id) {
    const LayerId layer = doc.getLayerOf(id);
    if (layer == LayerId::NONE) {
        throwGone(doc, id);
    }
    return layer;
}

// ---- Arguments

std::string inQuotes(std::string_view text) { return "\"" + std::string(text) + "\""; }

/// Says which one is wrong
template <class Read>
auto named(std::string_view name, Read read) {
    try {
        return read();
    } catch (const ScriptError& e) {
        throw ScriptError(inQuotes(name) + ": " + e.what());
    }
}

/// The table at `index` may be left out. It has no other names than these: a wrong one would do something else than
/// what the author wants, and nobody would know
void checkOptions(lua_State* L, int index, std::initializer_list<std::string_view> names) {
    if (lua_isnoneornil(L, index)) {
        return;
    }
    if (!lua_istable(L, index)) {
        throw ScriptError("the options must be a table");
    }
    lua_pushnil(L);
    while (lua_next(L, index) != 0) {
        const std::string name = lua_type(L, -2) == LUA_TSTRING ? lua_tostring(L, -2) : "(not a text)";
        if (std::find(names.begin(), names.end(), name) == names.end()) {
            throw ScriptError("there is no option " + inQuotes(name));
        }
        lua_pop(L, 1);
    }
}

/// Pushes the option, or nil
bool option(lua_State* L, int index, const char* name) {
    if (lua_isnoneornil(L, index)) {
        lua_pushnil(L);
        return false;
    }
    lua_pushstring(L, name);
    return lua_rawget(L, index) != LUA_TNIL;
}

/// A number which counts from 1, as one which counts from 0. `npos` if it is left out
size_t readPlace(lua_State* L, int index) {
    if (lua_isnoneornil(L, index)) {
        return npos;
    }
    int isInteger = 0;
    const lua_Integer place = lua_type(L, index) == LUA_TNUMBER ? lua_tointegerx(L, index, &isInteger) : 0;
    if (!isInteger || place < 1) {
        throw ScriptError("numbers of pages, layers and places are whole numbers and count from 1");
    }
    return static_cast<size_t>(place) - 1;
}
Element::Index readPosition(lua_State* L, int index) {
    const size_t place = readPlace(L, index);
    return place == npos ? Transaction::ON_TOP : static_cast<Element::Index>(place);
}

const ElementKind* readKind(lua_State* L, int options) {
    const ElementKind* kind = nullptr;
    if (option(L, options, "kind")) {
        const std::string id = named("kind", [&] { return xoj::plugin::readText(L, -1); });
        kind = xoj::kinds::findKind(id);
        if (!kind) {
            throw ScriptError("there is no kind of element " + inQuotes(id));
        }
    }
    lua_pop(L, 1);
    return kind;
}

ScriptDocument::Wanted readWanted(lua_State* L, int options) {
    ScriptDocument::Wanted wanted{readKind(L, options), {}};
    if (option(L, options, "hasData")) {
        if (!lua_isboolean(L, -1)) {
            throw ScriptError("\"hasData\" is true or false");
        }
        wanted.hasData = lua_toboolean(L, -1) != 0;
    }
    lua_pop(L, 1);
    return wanted;
}

// ---- Backgrounds

/// ":pdf" and ":image" are "pdf" and "image" for scripts
std::string nameOf(const PageType& type) {
    std::string name = xoj::view::shownPageStyle(type);
    return name.starts_with(':') ? name.substr(1) : name;
}

PageType readPaper(lua_State* L, int index) {
    const std::string name = xoj::plugin::readText(L, index);
    if (!xoj::view::findPagePattern(name)) {
        throw ScriptError(inQuotes(name) + " is no paper which a script can choose");
    }
    return PageType(name);
}

double readLength(lua_State* L, int index) {
    const double length = xoj::plugin::readNumber(L, index);
    if (length <= 0) {
        throw ScriptError("must be a number above 0");
    }
    return length;
}

// ---- What the plugin keeps in the document

template <class Id>
void pushData(lua_State* L, ScriptDocument& doc, Id id) {
    const auto [exists, text] = doc.getData(id);
    if (!exists) {
        throwGone(doc, id);
    }
    if (!text) {
        lua_pushnil(L);
        return;
    }
    std::string problem;
    const auto value = xoj::json::parse(*text, &problem);
    if (!value) {
        // Not nil: the plugin would write over it
        throw ScriptError("\"data\": what is stored is broken: " + problem + ". Set it to something else, or to nil");
    }
    if (!lua_checkstack(L, xoj::plugin::JSON_STACK)) {
        throw ScriptError("\"data\": there is no memory left");
    }
    xoj::plugin::pushJson(L, *value);
}

/// The value at `index` as it is stored
std::optional<std::string> readData(lua_State* L, int index) {
    if (lua_isnil(L, index)) {
        return std::nullopt;
    }
    std::string problem;
    auto text = xoj::plugin::toJson(L, index, xoj::PluginData::MAX_VALUE_BYTES, problem);
    if (!text) {
        throw ScriptError(problem);
    }
    return text;
}

/// Throws if it was not set. @return whether the edit has refused it
bool checkSet(ScriptDocument::DataSet result) {
    using enum ScriptDocument::DataSet;
    switch (result) {
        case DONE:
            return false;
        case REFUSED:
            return true;
        case TOO_LARGE:
            throw ScriptError("one value may take 64 KB, and all data of a plugin in a document 1 MB");
        case TOO_MANY:
            throw ScriptError("there is data of too many plugins");
        case BAD_ID:
            break;
    }
    throw ScriptError("the plugin needs an id of its own to keep data in a document: give it another \"id=\" in its "
                      "plugin.ini");
}

template <class Id>
void setData(lua_State* L, ScriptDocument& doc, Transaction&, Id id) {
    if (checkSet(doc.setData(id, readData(L, 3)))) {
        throwRefused(doc, id);
    }
}

// ---- Where an element leads

/// Where a link leads, as a script gets it
class LinkReader final: public LinkNavigator {
public:
    void openUrl(const std::string& url) override { address = url; }
    void showPage(PageId id) override { page = id; }
    void showPdfDestination(const LinkDestination&) override {}  // Only links of a PDF lead there
    std::optional<std::string> address;
    std::optional<PageId> page;
};

/// The pages as they are in the edit
class ScriptPageNumbers final: public PageNumbers {
public:
    explicit ScriptPageNumbers(ScriptDocument& doc): pages(doc.getPages()) {}
    std::optional<size_t> numberOf(PageId page) const override {
        const auto it = std::find(pages.begin(), pages.end(), page);
        return it == pages.end() ? std::nullopt : std::optional(static_cast<size_t>(it - pages.begin()));
    }
    std::optional<PageId> pageAt(size_t number) const override {
        return number < pages.size() ? std::optional(pages[number]) : std::nullopt;
    }
    std::optional<size_t> numberOfPdfPage(size_t) const override { return std::nullopt; }

private:
    std::vector<PageId> pages;
};

void pushLink(lua_State* L, ScriptDocument& doc, ElementId id) {
    LinkTargetPtr target;
    if (!doc.read(id, [&](const Element& e) { target = e.getLink(); })) {
        throwGone(doc, id);
    }
    LinkReader link;
    if (target) {
        target->follow(link);
    }
    if (link.page) {
        pushHandle(L, doc, *link.page);
    } else if (link.address) {
        lua_pushlstring(L, link.address->data(), link.address->size());
    } else {
        lua_pushboolean(L, false);
    }
}

/// More than any browser needs. The window shows addresses to the user
constexpr size_t MAX_ADDRESS_BYTES = 8000;

/// An address, a page, or false
LinkTargetPtr readLink(lua_State* L, ScriptDocument& doc, int index) {
    if (lua_isboolean(L, index) && !lua_toboolean(L, index)) {
        return nullptr;
    }
    if (const auto* page = testHandle<PageId>(L, index)) {
        const PageId id = idIn(doc, *page);
        pageInfo(doc, id);
        return std::make_shared<PageTarget>(id);
    }
    if (lua_type(L, index) != LUA_TSTRING) {
        throw ScriptError("must be an address, a page, or false: no link");
    }
    const std::string address = xoj::plugin::readText(L, index);
    if (address.empty() || std::any_of(address.begin(), address.end(), [](char c) { return g_ascii_iscntrl(c); })) {
        throw ScriptError("an address is not empty and has no line breaks or control characters. (\"None\" is false)");
    }
    if (address.size() > MAX_ADDRESS_BYTES) {
        throw ScriptError("an address has at most " + std::to_string(MAX_ADDRESS_BYTES) + " bytes");
    }
    // "#page=5" is the fifth page in the file and for the user, too
    const ScriptPageNumbers pages(doc);
    auto target = linkFromAddress(address, pages);
    if (!target->isWithin(pages)) {
        throw ScriptError("there is no page for " + inQuotes(address));
    }
    return target;
}

// ---- Fields which are no properties of a kind. All that is here cannot be the name of a property: see the test
// DocumentApiTest.noPropertyHasTheNameOfAField

template <class Id>
struct Field {
    std::string_view name;
    void (*push)(lua_State* L, ScriptDocument& doc, Id id);
    /// The value is at index 3. nullptr: it can only be read
    void (*set)(lua_State* L, ScriptDocument& doc, Transaction& edit, Id id) = nullptr;
};

template <class Id>
void pushId(lua_State* L, ScriptDocument&, Id id) {
    lua_pushinteger(L, static_cast<lua_Integer>(static_cast<uint64_t>(id)));
}
void pushPlace(lua_State* L, size_t place) { lua_pushinteger(L, static_cast<lua_Integer>(place) + 1); }

template <double xoj::PageSize::* side>
void setPageSide(lua_State* L, ScriptDocument& doc, Transaction& edit, PageId id) {
    xoj::PageSize size = pageInfo(doc, id).size;
    size.*side = readLength(L, 3);
    if (!edit.setPageSize(id, size)) {
        throwRefused(doc, id);
    }
}
void setBackground(ScriptDocument& doc, Transaction& edit, PageId id, PageBackground background) {
    if (!edit.setBackground(id, std::move(background))) {
        throwRefused(doc, id);
    }
}

constexpr Field<PageId> PAGE_FIELDS[] = {
        {"id", pushId<PageId>},
        {"number", [](lua_State* L, ScriptDocument& doc, PageId id) { pushPlace(L, pageInfo(doc, id).number); }},
        {"width", [](lua_State* L, ScriptDocument& doc, PageId id) { lua_pushnumber(L, pageInfo(doc, id).size.width); },
         setPageSide<&xoj::PageSize::width>},
        {"height",
         [](lua_State* L, ScriptDocument& doc, PageId id) { lua_pushnumber(L, pageInfo(doc, id).size.height); },
         setPageSide<&xoj::PageSize::height>},
        {"background",
         [](lua_State* L, ScriptDocument& doc, PageId id) {
             lua_pushstring(L, nameOf(pageInfo(doc, id).background.type).c_str());
         },
         [](lua_State* L, ScriptDocument& doc, Transaction& edit, PageId id) {
             PageBackground background;
             background.color = pageInfo(doc, id).background.color;
             background.type = readPaper(L, 3);
             setBackground(doc, edit, id, std::move(background));
         }},
        {"backgroundColor",
         [](lua_State* L, ScriptDocument& doc, PageId id) {
             xoj::plugin::pushColor(L, pageInfo(doc, id).background.color);
         },
         [](lua_State* L, ScriptDocument& doc, Transaction& edit, PageId id) {
             PageBackground background = pageInfo(doc, id).background;
             background.color = xoj::plugin::readColor(L, 3, background.color.alpha);
             setBackground(doc, edit, id, std::move(background));
         }},
        {"pdfPage",
         [](lua_State* L, ScriptDocument& doc, PageId id) {
             const auto background = pageInfo(doc, id).background;
             if (background.type.isPdfPage() && background.pdfPage != npos) {
                 pushPlace(L, background.pdfPage);
             } else {
                 lua_pushnil(L);
             }
         }},
        {"layerInUse",
         [](lua_State* L, ScriptDocument& doc, PageId id) {
             if (const LayerId used = pageInfo(doc, id).layerInUse; used != LayerId::NONE) {
                 pushHandle(L, doc, used);
             } else {
                 lua_pushnil(L);
             }
         }},
        {"revision", [](lua_State* L, ScriptDocument& doc,
                        PageId id) { lua_pushinteger(L, static_cast<lua_Integer>(pageInfo(doc, id).revision)); }},
        {"data", pushData<PageId>, setData<PageId>},
};

constexpr Field<LayerId> LAYER_FIELDS[] = {
        {"id", pushId<LayerId>},
        {"number", [](lua_State* L, ScriptDocument& doc, LayerId id) { pushPlace(L, layerInfo(doc, id).number); }},
        {"page", [](lua_State* L, ScriptDocument& doc, LayerId id) { pushHandle(L, doc, layerInfo(doc, id).page); }},
        {"name",
         [](lua_State* L, ScriptDocument& doc, LayerId id) { lua_pushstring(L, layerInfo(doc, id).name.c_str()); }},
        {"visible",
         [](lua_State* L, ScriptDocument& doc, LayerId id) { lua_pushboolean(L, layerInfo(doc, id).visible); }},
        {"data", pushData<LayerId>, setData<LayerId>},
};

using Box = xoj::util::Rectangle<double>;

/// Of the box around the element
template <double (*get)(const Box&)>
void pushBoxField(lua_State* L, ScriptDocument& doc, ElementId id) {
    double value = 0;
    if (!doc.read(id, [&](const Element& e) { value = get(e.getSnappedBounds()); })) {
        throwGone(doc, id);
    }
    lua_pushnumber(L, value);
}

Element& changeElement(ScriptDocument& doc, Transaction& edit, ElementId id) {
    Element* e = edit.change(id);
    if (!e) {
        throwRefused(doc, id);
    }
    return *e;
}

void pushPicture(lua_State* L, ScriptDocument& doc, ElementId id) {
    std::optional<xoj::plugin::api::ScriptImage> picture;
    {
        // Its size may be known only when it is unpacked
        const ScriptClock::Uncounted reading(Plugin::getPluginFromLua(L)->getClock());
        const bool found = doc.read(id, [&](const Element& e) {
            if (const auto* image = dynamic_cast<const Image*>(&e)) {
                picture = xoj::plugin::api::imageOf(*image);
            }
        });
        if (!found) {
            throwGone(doc, id);
        }
    }
    if (picture) {
        xoj::plugin::api::pushImage(L, *std::move(picture));
    } else {
        lua_pushnil(L);
    }
}

/// The new one is stretched into the place of the old one
void setPicture(lua_State* L, ScriptDocument& doc, Transaction& edit, ElementId id) {
    const Element* now = edit.find(id);
    if (!now) {
        throwRefused(doc, id);
    }
    if (!dynamic_cast<const Image*>(now)) {
        throw ScriptError("this " + std::string(xoj::kinds::kindOf(*now).id()) + " has none");
    }
    auto* picture = xoj::plugin::api::toImage(L, 3);
    if (!picture) {
        throw ScriptError("must be a picture, from xoj.image() or of an element");
    }
    auto& image = static_cast<Image&>(changeElement(doc, edit, id));
    const xoj::util::Size<double> old = image.getNaturalSize();
    xoj::plugin::api::putInto(L, image, *picture);
    image.setTransformation(image.getTransformation().scale(old.width / picture->width, old.height / picture->height));
}

constexpr Field<ElementId> ELEMENT_FIELDS[] = {
        {"id", pushId<ElementId>},
        {"kind",
         [](lua_State* L, ScriptDocument& doc, ElementId id) {
             std::string_view kind;
             if (!doc.read(id, [&](const Element& e) { kind = xoj::kinds::kindOf(e).id(); })) {
                 throwGone(doc, id);
             }
             lua_pushlstring(L, kind.data(), kind.size());
         }},
        {"page", [](lua_State* L, ScriptDocument& doc,
                    ElementId id) { pushHandle(L, doc, layerInfo(doc, layerOf(doc, id)).page); }},
        {"layer", [](lua_State* L, ScriptDocument& doc, ElementId id) { pushHandle(L, doc, layerOf(doc, id)); }},
        {"x", pushBoxField<[](const Box& b) { return b.x; }>,
         [](lua_State* L, ScriptDocument& doc, Transaction& edit, ElementId id) {
             const double x = xoj::plugin::readNumber(L, 3);
             Element& e = changeElement(doc, edit, id);
             e.move(x - e.getSnappedBounds().x, 0);
         }},
        {"y", pushBoxField<[](const Box& b) { return b.y; }>,
         [](lua_State* L, ScriptDocument& doc, Transaction& edit, ElementId id) {
             const double y = xoj::plugin::readNumber(L, 3);
             Element& e = changeElement(doc, edit, id);
             e.move(0, y - e.getSnappedBounds().y);
         }},
        {"width", pushBoxField<[](const Box& b) { return b.width; }>},
        {"height", pushBoxField<[](const Box& b) { return b.height; }>},
        {"link", pushLink,
         [](lua_State* L, ScriptDocument& doc, Transaction& edit, ElementId id) {
             auto target = readLink(L, doc, 3);
             changeElement(doc, edit, id).setLink(std::move(target));
         }},
        {"image", pushPicture, setPicture},
        {"data", pushData<ElementId>, setData<ElementId>},
};

template <class Id>
constexpr std::span<const Field<Id>> FIELDS;
template <>
constexpr std::span<const Field<PageId>> FIELDS<PageId> = PAGE_FIELDS;
template <>
constexpr std::span<const Field<LayerId>> FIELDS<LayerId> = LAYER_FIELDS;
template <>
constexpr std::span<const Field<ElementId>> FIELDS<ElementId> = ELEMENT_FIELDS;

template <class Id>
const Field<Id>* findField(std::string_view name) {
    const auto it = std::find_if(FIELDS<Id>.begin(), FIELDS<Id>.end(), [&](const auto& f) { return f.name == name; });
    return it == FIELDS<Id>.end() ? nullptr : &*it;
}

/// Pushes the function of the handles of this type, or nil. The table of them was put aside by openDocumentHandles()
template <class Id>
bool pushMethod(lua_State* L, int name) {
    luaL_getmetafield(L, 1, "__methods");
    lua_pushvalue(L, name);
    const bool found = lua_rawget(L, -2) != LUA_TNIL;
    lua_remove(L, -2);
    return found;
}

// ---- What an element has beside: the properties of its kind

template <class Id>
void pushOther(lua_State* L, ScriptDocument&, Id, std::string_view) {
    lua_pushnil(L);
}
template <>
void pushOther(lua_State* L, ScriptDocument& doc, ElementId id, std::string_view name) {
    std::optional<PropertyValue> value;
    if (!doc.read(id, [&](const Element& e) { value = xoj::kinds::getProperty(e, name); })) {
        throwGone(doc, id);
    }
    if (value) {
        xoj::plugin::pushValue(L, *value);
    } else {
        lua_pushnil(L);
    }
}

template <class Id>
void setOther(lua_State*, ScriptDocument&, Transaction&, Id, std::string_view name) {
    throw ScriptError(std::string("a ") + THING<Id> + " has no " + inQuotes(name));
}
template <>
void setOther(lua_State* L, ScriptDocument& doc, Transaction& edit, ElementId id, std::string_view name) {
    const Element* now = edit.find(id);
    if (!now) {
        throwRefused(doc, id);
    }
    const ElementKind& kind = xoj::kinds::kindOf(*now);
    const Property* p = xoj::kinds::PropertyLookup(name).in(kind, *now);
    const std::string label = inQuotes(name) + " of this " + std::string(kind.id());
    if (!p) {
        throw ScriptError("this " + std::string(kind.id()) + " has no " + inQuotes(name));
    }
    if (!p->set) {
        throw ScriptError(
                label + (p->change == xoj::kinds::Change::NO ? " can only be read" : " cannot be changed by a script"));
    }
    if (lua_touserdata(L, 3)) {
        throw ScriptError(label + ": \"mixed\" and handles are no values to set");
    }
    const PropertyValue value = named(name, [&] { return xoj::plugin::readValue(L, 3, p->type, p->get(*now)); });
    if (!p->set(changeElement(doc, edit, id), value)) {
        if (lua_istable(L, 3)) {
            throw ScriptError(label + " cannot be set to this table");
        }
        throw ScriptError(label + " cannot be " + luaL_tolstring(L, 3, nullptr));
    }
}

// ---- The metamethods, for all three types of handles

template <class Id>
int applib_index(lua_State* L) {
    const Id id = checkHandle<Id>(L);
    if (lua_type(L, 2) != LUA_TSTRING) {
        lua_pushnil(L);
        return 1;
    }
    if (pushMethod<Id>(L, 2)) {
        return 1;
    }
    lua_pop(L, 1);
    ScriptDocument& doc = documentOf<Id>(L);
    size_t length = 0;
    const char* text = lua_tolstring(L, 2, &length);
    const std::string_view name(text, length);
    if (const Field<Id>* field = findField<Id>(name)) {
        field->push(L, doc, id);
    } else {
        pushOther(L, doc, id, name);
    }
    return 1;
}

template <class Id>
int applib_newindex(lua_State* L) {
    const Id id = checkHandle<Id>(L);
    lua_settop(L, 3);
    size_t length = 0;
    const char* text = luaL_checklstring(L, 2, &length);
    const std::string_view name(text, length);
    const Field<Id>* field = findField<Id>(name);
    if ((field && !field->set) || pushMethod<Id>(L, 2)) {
        throw ScriptError(inQuotes(name) + " of this " + THING<Id> + " can only be read");
    }
    lua_settop(L, 3);
    ScriptDocument& doc = documentOf<Id>(L);
    Transaction& edit = editOf(L, doc);
    if (field) {
        named(name, [&] { field->set(L, doc, edit, id); });
    } else {
        setOther(L, doc, edit, id, name);
    }
    return 0;
}

template <class Id>
int applib_equal(lua_State* L) {
    const auto* a = testHandle<Id>(L, 1);
    const auto* b = testHandle<Id>(L, 2);
    lua_pushboolean(L, a && b && *a == *b);
    return 1;
}

template <class Id>
int applib_toString(lua_State* L) {
    const auto id = static_cast<lua_Integer>(checkHandle<Id>(L));
    lua_pushfstring(L, "%s %I", THING<Id>, static_cast<LUAI_UACINT>(id));
    return 1;
}

template <class Id>
void openHandle(lua_State* L) {
    luaL_getmetatable(L, METATABLE<Id>);
    // The functions are there already. They are asked first, and then the fields
    lua_getfield(L, -1, "__index");
    lua_setfield(L, -2, "__methods");
    pushReader(L, applib_index<Id>);
    lua_setfield(L, -2, "__index");
    pushGuarded(L, applib_newindex<Id>);
    lua_setfield(L, -2, "__newindex");
    pushReader(L, applib_equal<Id>);
    lua_setfield(L, -2, "__eq");
    pushReader(L, applib_toString<Id>);
    lua_setfield(L, -2, "__tostring");
    lua_pop(L, 1);
}

// ---- Shared by the functions below

int pushElements(lua_State* L, ScriptDocument& doc, const std::vector<LayerId>& layers,
                 const ScriptDocument::Wanted& wanted) {
    std::vector<ElementId> ids;
    for (const LayerId layer: layers) {
        doc.listElements(layer, wanted, ids);
    }
    if (const Transaction* edit = doc.getEdit(); edit && edit->whyNot() == Refusal::DOCUMENT_CHANGED) {
        throw EditRefused(CHANGED);
    }
    pushHandles(L, doc, ids);
    return 1;
}

int pushFromList(lua_State* L, const ScriptDocument& doc, const auto& ids, size_t place) {
    if (place < ids.size()) {
        pushHandle(L, doc, ids[place]);
    } else {
        lua_pushnil(L);
    }
    return 1;
}

int pushExists(lua_State* L, bool exists) {
    lua_pushboolean(L, exists);
    return 1;
}

DocumentWindow& windowOf(ScriptDocument& doc) {
    if (!doc.getWindow() || doc.getWindow()->getCurrentPage() == PageId::NONE) {
        throw ScriptError("this function needs the application window: it cannot be called while the plugin is loaded "
                          "or from initUi()");
    }
    return *doc.getWindow();
}

}  // namespace

void xoj::plugin::api::openDocumentHandles(lua_State* L) {
    openHandle<PageId>(L);
    openHandle<LayerId>(L);
    openHandle<ElementId>(L);
    pushMixed(L);
}

/// xoj.document.data: the only field of a table which has functions else
static int applib_moduleIndex(lua_State* L) {
    if (lua_type(L, 2) == LUA_TSTRING && std::string_view(lua_tostring(L, 2)) == "data") {
        pushData(L, openDocument(L), WholeDocument{});
    } else {
        lua_pushnil(L);
    }
    return 1;
}
static int applib_moduleNewIndex(lua_State* L) {
    lua_settop(L, 3);
    if (lua_type(L, 2) == LUA_TSTRING && std::string_view(lua_tostring(L, 2)) == "data") {
        ScriptDocument& doc = openDocument(L);
        named("data", [&] { setData(L, doc, editOf(L, doc), WholeDocument{}); });
    } else {
        lua_rawset(L, 1);
    }
    return 0;
}

void xoj::plugin::api::pushPageHandle(lua_State* L, const ScriptDocument& doc, PageId id) { pushHandle(L, doc, id); }
void xoj::plugin::api::pushLayerHandle(lua_State* L, const ScriptDocument& doc, LayerId id) { pushHandle(L, doc, id); }

auto xoj::plugin::api::toDocumentTarget(lua_State* L, int index) -> DocumentTarget {
    DocumentTarget target;
    const auto readAs = [&]<class Id>(Id) {
        if (const auto* handle = testHandle<Id>(L, index)) {
            target = idIn(openDocument(L), *handle);
        }
    };
    readAs(PageId{});
    readAs(LayerId{});
    readAs(ElementId{});
    return target;
}

void xoj::plugin::api::openDocumentFields(lua_State* L) {
    lua_createtable(L, 0, 2);
    pushReader(L, applib_moduleIndex);
    lua_setfield(L, -2, "__index");
    pushGuarded(L, applib_moduleNewIndex);
    lua_setfield(L, -2, "__newindex");
    lua_setmetatable(L, -2);
}

/**
 * Changes the document. All that the function changes is one undo step. If it raises an error, runs out of time or
 * returns false, nothing has happened, and the error goes on to the caller.
 *
 * The function sees its own changes at once, all others only when it has returned. The functions of xoj.document are
 * the same inside and outside. Not inside: another edit, commands and actions, and the functions of app which change
 * the document or open or export a file.
 *
 * Outside of a command which the user has chosen (in an event, a timer, or at the end of a process) this needs the
 * permission "edit".
 *
 * @param text string what the undo menu says, such as "Replace text"
 * @param run function gets nothing
 * @return boolean|nil true if the document has changed; false if the function returned false or has changed nothing;
 * nil and a reason if it cannot be changed now
 * @return string|nil "busy": the user is changing it, or writes in a text which would be changed; try again later.
 * "changed": somebody else changed it while the function ran
 *
 * Example:
 * xoj.document.edit("Replace text", function()
 *     for _, e in ipairs(xoj.document.elements()) do e:replaceText("colour", "color") end
 * end)
 */
static int applib_documentEdit(lua_State* L) {
    lua_settop(L, 2);
    luaL_checktype(L, 1, LUA_TSTRING);
    luaL_checktype(L, 2, LUA_TFUNCTION);
    int status = LUA_OK;
    EditResult result = EditResult::CANCELLED;
    {
        ScriptDocument& doc = openDocument(L);
        std::string text = xoj::plugin::readText(L, 1);
        if (text.empty()) {
            throw ScriptError("an edit needs a text for the undo menu");
        }
        // Applying the edit takes as long as the document makes it take: that is no time of the script
        std::optional<ScriptClock::Uncounted> applying;
        result = doc.edit(std::move(text), [&] {
            lua_pushvalue(L, 2);
            status = lua_pcall(L, 0, 1, 0);
            applying.emplace(Plugin::getPluginFromLua(L)->getClock());
            return status == LUA_OK && !(lua_isboolean(L, -1) && !lua_toboolean(L, -1));
        });
    }
    if (status != LUA_OK) {
        const std::string_view error = lua_type(L, -1) == LUA_TSTRING ? lua_tostring(L, -1) : "";
        if (error != BUSY && error != CHANGED) {
            return lua_error(L);
        }
        result = error == BUSY ? EditResult::BUSY : EditResult::DOCUMENT_CHANGED;
    }
    switch (result) {
        case EditResult::DONE:
            lua_pushboolean(L, true);
            return 1;
        case EditResult::NOTHING:
        case EditResult::CANCELLED:
            lua_pushboolean(L, false);
            return 1;
        case EditResult::BUSY:
        case EditResult::NESTED:  // of another plugin: its own is an error
            lua_pushnil(L);
            lua_pushliteral(L, "busy");
            return 2;
        case EditResult::DOCUMENT_CHANGED:
            break;
    }
    lua_pushnil(L);
    lua_pushliteral(L, "changed");
    return 2;
}

/**
 * All pages, the first one first.
 *
 * @return Page[]
 *
 * Example: for _, page in ipairs(xoj.document.pages()) do print(page.number, page.width) end
 */
static int applib_documentPages(lua_State* L) {
    ScriptDocument& doc = openDocument(L);
    pushHandles(L, doc, doc.getPages());
    return 1;
}

/**
 * The page with this number.
 *
 * @param number integer the first one is 1
 * @return Page|nil nil if there is none
 *
 * Example: local first = xoj.document.page(1)
 */
static int applib_documentPage(lua_State* L) {
    luaL_checkinteger(L, 1);
    ScriptDocument& doc = openDocument(L);
    return pushFromList(L, doc, doc.getPages(), readPlace(L, 1));
}

/**
 * How many pages there are.
 *
 * @return integer
 *
 * Example: print(xoj.document.pageCount())
 */
static int applib_documentPageCount(lua_State* L) {
    lua_pushinteger(L, static_cast<lua_Integer>(openDocument(L).getPages().size()));
    return 1;
}

/**
 * The page which the user is on.
 *
 * @return Page
 *
 * Example: print(xoj.document.currentPage().number)
 */
static int applib_documentCurrentPage(lua_State* L) {
    ScriptDocument& doc = openDocument(L);
    pushHandle(L, doc, windowOf(doc).getCurrentPage());
    return 1;
}

/**
 * The pages which the user has chosen in the sidebar, in their order. If none are chosen, a table with the current
 * page. These are the pages on which the commands of the page menu work.
 *
 * @return Page[]
 *
 * Example: for _, page in ipairs(xoj.document.selectedPages()) do print(page.number) end
 */
static int applib_documentSelectedPages(lua_State* L) {
    ScriptDocument& doc = openDocument(L);
    pushHandles(L, doc, windowOf(doc).getSelectedPages());
    return 1;
}

/**
 * The elements of all pages and layers, the lowest ones of the first page first.
 *
 * @param options {kind:string, hasData:boolean}|nil only elements of this kind: "stroke", "shape", "text", "formula",
 * "image", "link"; or only those on which this plugin keeps data (true) or does not (false), see Element.data
 * @return Element[]
 *
 * Example: for _, e in ipairs(xoj.document.elements{ kind = "text" }) do print(e.text) end
 */
static int applib_documentElements(lua_State* L) {
    ScriptDocument& doc = openDocument(L);
    checkOptions(L, 1, {"kind", "hasData"});
    const auto wanted = readWanted(L, 1);
    std::vector<LayerId> layers;
    for (const PageId page: doc.getPages()) {
        for (const LayerId layer: doc.getLayers(page)) {
            layers.push_back(layer);
        }
    }
    return pushElements(L, doc, layers, wanted);
}

/**
 * Inserts an empty page, with one layer. Only inside of xoj.document.edit.
 *
 * What is left out is as on the page before it. If that shows a page of a PDF or a picture, the new one is plain.
 *
 * @param number integer|nil the number which it gets, default: after the last one
 * @param options {width:number, height:number, background:string, backgroundColor:integer}|nil
 * @return Page
 *
 * Example: local page = xoj.document.insertPage(1, { background = "graph" })
 */
static int applib_documentInsertPage(lua_State* L) {
    lua_settop(L, 2);
    ScriptDocument& doc = openDocument(L);
    Transaction& edit = editOf(L, doc);
    checkOptions(L, 2, {"width", "height", "background", "backgroundColor"});
    const std::vector<PageId> pages = doc.getPages();
    const size_t number = std::min(readPlace(L, 1), pages.size());

    xoj::PageSize size{595.275591, 841.889764};  // A4, if there is no page yet
    PageBackground background{PageType(PageType::PLAIN)};
    if (!pages.empty()) {
        auto before = pageInfo(doc, pages[number == 0 ? 0 : number - 1]);
        size = before.size;
        background.color = before.background.color;
        if (!before.background.type.isSpecial()) {
            background.type = before.background.type;
        }
    }
    if (option(L, 2, "width")) {
        size.width = named("width", [&] { return readLength(L, -1); });
    }
    if (option(L, 2, "height")) {
        size.height = named("height", [&] { return readLength(L, -1); });
    }
    if (option(L, 2, "background")) {
        background.type = named("background", [&] { return readPaper(L, -1); });
    }
    if (option(L, 2, "backgroundColor")) {
        background.color = named("backgroundColor", [&] { return xoj::plugin::readColor(L, -1); });
    }
    const PageId id =
            edit.insertPage(std::make_shared<XojPage>(size.width, size.height, std::move(background)), number);
    if (id == PageId::NONE) {
        throwRefused(doc, id);
    }
    pushHandle(L, doc, id);
    return 1;
}

/**
 * What the user has selected, the lowest one first. An empty table if nothing is.
 *
 * @return Element[]
 *
 * Example: for _, e in ipairs(xoj.document.selection()) do print(e.kind) end
 */
static int applib_documentSelection(lua_State* L) {
    ScriptDocument& doc = openDocument(L);
    pushHandles(L, doc, windowOf(doc).getSelection());
    return 1;
}

/**
 * Selects these elements and no others. All of them must be on one layer, which is in use on its page. Not inside of
 * xoj.document.edit. Outside of a command which the user has chosen this needs the permission "edit".
 *
 * @param elements Element[] an empty table ends the selection
 * @return boolean|nil true, or nil and "busy" while the user does something with the elements or writes a text
 * @return string|nil
 *
 * Example: xoj.document.select(page.layerInUse:elements{ kind = "text" })
 */
static int applib_documentSelect(lua_State* L) {
    lua_settop(L, 1);
    luaL_checktype(L, 1, LUA_TTABLE);
    ScriptDocument& doc = openDocument(L);
    DocumentWindow& window = windowOf(doc);
    std::vector<ElementId> ids;
    LayerId layer = LayerId::NONE;
    for (lua_Integer i = 1; lua_rawgeti(L, 1, i) != LUA_TNIL; ++i) {
        const auto* handle = testHandle<ElementId>(L, -1);
        if (!handle) {
            throw ScriptError("only elements can be selected");
        }
        const ElementId id = idIn(doc, *handle);
        const LayerId its = layerOf(doc, id);
        if (layer != LayerId::NONE && layer != its) {
            throw ScriptError("the elements must be on the same layer to be selected");
        }
        layer = its;
        ids.push_back(id);
        lua_pop(L, 1);
    }
    switch (window.select(ids.empty() ? PageId::NONE : layerInfo(doc, layer).page, layer, ids)) {
        case DocumentWindow::Selected::DONE:
            lua_pushboolean(L, true);
            return 1;
        case DocumentWindow::Selected::BUSY:
            lua_pushnil(L);
            lua_pushliteral(L, "busy");
            return 2;
        case DocumentWindow::Selected::NOT_IN_USE:
            break;
    }
    throw ScriptError("the elements must be on the layer which is in use on their page to be selected");
}

/**
 * Whether the page is in the document. It is not after it was deleted or another document was opened, and is again when
 * undo brings it back. All other functions and fields raise an error while it is not.
 *
 * @return boolean
 *
 * Example: if page:exists() then print(page.number) end
 */
static int applib_pageExists(lua_State* L) {
    const PageId id = checkHandle<PageId>(L);
    ScriptDocument* doc = findDocument<PageId>(L);
    return pushExists(L, doc && doc->hasPage(id));
}

/**
 * The layers of the page, the lowest one first.
 *
 * @return Layer[]
 *
 * Example: for _, layer in ipairs(page:layers()) do print(layer.name) end
 */
static int applib_pageLayers(lua_State* L) {
    const PageId id = checkHandle<PageId>(L);
    ScriptDocument& doc = documentOf<PageId>(L);
    pageInfo(doc, id);
    pushHandles(L, doc, doc.getLayers(id));
    return 1;
}

/**
 * The layer with this number.
 *
 * @param number integer the lowest one is 1
 * @return Layer|nil nil if there is none
 *
 * Example: local lowest = page:layer(1)
 */
static int applib_pageLayer(lua_State* L) {
    const PageId id = checkHandle<PageId>(L);
    luaL_checkinteger(L, 2);
    ScriptDocument& doc = documentOf<PageId>(L);
    pageInfo(doc, id);
    return pushFromList(L, doc, doc.getLayers(id), readPlace(L, 2));
}

/**
 * The elements of the page, the lowest one first.
 *
 * @param options {kind:string, hasData:boolean, layer:Layer|integer}|nil see xoj.document.elements; or on this layer
 * @return Element[]
 *
 * Example: for _, e in ipairs(page:elements{ kind = "stroke", layer = 1 }) do print(e.lineWidth) end
 */
static int applib_pageElements(lua_State* L) {
    const PageId id = checkHandle<PageId>(L);
    lua_settop(L, 2);
    ScriptDocument& doc = documentOf<PageId>(L);
    pageInfo(doc, id);
    checkOptions(L, 2, {"kind", "layer", "hasData"});
    const auto wanted = readWanted(L, 2);
    std::vector<LayerId> layers = doc.getLayers(id);
    if (option(L, 2, "layer")) {
        LayerId layer = LayerId::NONE;
        if (const auto* handle = testHandle<LayerId>(L, -1)) {
            layer = idIn(doc, *handle);
        } else if (const size_t number = readPlace(L, -1); number < layers.size()) {
            layer = layers[number];
        }
        if (std::find(layers.begin(), layers.end(), layer) == layers.end()) {
            throw ScriptError("the page has no such layer");
        }
        layers = {layer};
    }
    return pushElements(L, doc, layers, wanted);
}

/**
 * Inserts an empty layer. The one in use stays in use. Only inside of xoj.document.edit.
 *
 * @param number integer|nil the number which it gets, default: on top of the others
 * @param options {name:string}|nil
 * @return Layer
 *
 * Example: local layer = page:insertLayer(nil, { name = "Notes" })
 */
static int applib_pageInsertLayer(lua_State* L) {
    const PageId id = checkHandle<PageId>(L);
    lua_settop(L, 3);
    ScriptDocument& doc = documentOf<PageId>(L);
    Transaction& edit = editOf(L, doc);
    checkOptions(L, 3, {"name"});
    const size_t number = readPlace(L, 2);
    auto layer = option(L, 3, "name") ?
                         std::make_unique<Layer>(named("name", [&] { return xoj::plugin::readText(L, -1); })) :
                         std::make_unique<Layer>();
    const LayerId made = edit.insertLayer(id, std::move(layer), number);
    if (made == LayerId::NONE) {
        throwRefused(doc, id);
    }
    pushHandle(L, doc, made);
    return 1;
}

/**
 * Moves the page. Only inside of xoj.document.edit.
 *
 * @param number integer the number which it gets
 *
 * Example: page:move(1)
 */
static int applib_pageMove(lua_State* L) {
    const PageId id = checkHandle<PageId>(L);
    luaL_checkinteger(L, 2);
    ScriptDocument& doc = documentOf<PageId>(L);
    Transaction& edit = editOf(L, doc);
    const size_t to = readPlace(L, 2);
    const size_t from = pageInfo(doc, id).number;
    if (!edit.movePages({id}, to <= from ? to : to + 1)) {
        throwRefused(doc, id);
    }
    return 0;
}

/**
 * Deletes the page. The last one cannot be deleted. Only inside of xoj.document.edit.
 *
 * Example: if #page:elements() == 0 then page:remove() end
 */
static int applib_pageRemove(lua_State* L) {
    const PageId id = checkHandle<PageId>(L);
    ScriptDocument& doc = documentOf<PageId>(L);
    if (!editOf(L, doc).removePages({id})) {
        throwRefused(doc, id, "the last page cannot be deleted: a document needs one");
    }
    return 0;
}

const xoj::plugin::api::ApiReg xoj::plugin::api::documentFunctions[] = {
        {"edit", applib_documentEdit, xoj::plugin::Permission::EDIT, NOT_IN_EDIT},
        {"pages", applib_documentPages, xoj::plugin::Permission::NONE, xoj::plugin::api::ApiReg::InEdit::YES,
         xoj::plugin::api::IN_DRAW},
        {"page", applib_documentPage, xoj::plugin::Permission::NONE, xoj::plugin::api::ApiReg::InEdit::YES,
         xoj::plugin::api::IN_DRAW},
        {"pageCount", applib_documentPageCount, xoj::plugin::Permission::NONE, xoj::plugin::api::ApiReg::InEdit::YES,
         xoj::plugin::api::IN_DRAW},
        {"currentPage", applib_documentCurrentPage, xoj::plugin::Permission::NONE,
         xoj::plugin::api::ApiReg::InEdit::YES, xoj::plugin::api::IN_DRAW},
        {"selectedPages", applib_documentSelectedPages, xoj::plugin::Permission::NONE,
         xoj::plugin::api::ApiReg::InEdit::YES, xoj::plugin::api::IN_DRAW},
        {"elements", applib_documentElements, xoj::plugin::Permission::NONE, xoj::plugin::api::ApiReg::InEdit::YES,
         xoj::plugin::api::IN_DRAW},
        {"insertPage", applib_documentInsertPage},
        {"selection", applib_documentSelection, xoj::plugin::Permission::NONE, xoj::plugin::api::ApiReg::InEdit::YES,
         xoj::plugin::api::IN_DRAW},
        {"select", applib_documentSelect, xoj::plugin::Permission::EDIT, NOT_IN_EDIT},
        {nullptr, nullptr}};

const xoj::plugin::api::ApiReg xoj::plugin::api::pageMethods[] = {
        {"exists", applib_pageExists, xoj::plugin::Permission::NONE, xoj::plugin::api::ApiReg::InEdit::YES,
         xoj::plugin::api::IN_DRAW},
        {"layers", applib_pageLayers, xoj::plugin::Permission::NONE, xoj::plugin::api::ApiReg::InEdit::YES,
         xoj::plugin::api::IN_DRAW},
        {"layer", applib_pageLayer, xoj::plugin::Permission::NONE, xoj::plugin::api::ApiReg::InEdit::YES,
         xoj::plugin::api::IN_DRAW},
        {"elements", applib_pageElements, xoj::plugin::Permission::NONE, xoj::plugin::api::ApiReg::InEdit::YES,
         xoj::plugin::api::IN_DRAW},
        {"insertLayer", applib_pageInsertLayer},
        {"move", applib_pageMove},
        {"remove", applib_pageRemove},
        {nullptr, nullptr}};

/**
 * Whether the layer is in the document, see Page:exists.
 *
 * @return boolean
 *
 * Example: if layer:exists() then print(layer.name) end
 */
static int applib_layerExists(lua_State* L) {
    const LayerId id = checkHandle<LayerId>(L);
    ScriptDocument* doc = findDocument<LayerId>(L);
    return pushExists(L, doc && doc->hasLayer(id));
}

/**
 * The elements of the layer, the lowest one first.
 *
 * @param options {kind:string, hasData:boolean}|nil see xoj.document.elements
 * @return Element[]
 *
 * Example: print(#layer:elements{ kind = "image" })
 */
static int applib_layerElements(lua_State* L) {
    const LayerId id = checkHandle<LayerId>(L);
    ScriptDocument& doc = documentOf<LayerId>(L);
    layerInfo(doc, id);
    checkOptions(L, 2, {"kind", "hasData"});
    return pushElements(L, doc, {id}, readWanted(L, 2));
}

// ---- New elements

namespace {
ElementPtr readPicture(lua_State* L, int index) {
    auto img = std::make_unique<Image>();
    double box[4] = {};
    constexpr std::array<const char*, 4> names = {"x", "y", "width", "height"};
    lua_pushnil(L);
    while (lua_next(L, index) != 0) {
        const std::string name = lua_type(L, -2) == LUA_TSTRING ? lua_tostring(L, -2) : "(not a text)";
        if (name != "kind" && name != "data" && name != "link" && name != "image" &&
            std::find(names.begin(), names.end(), name) == names.end()) {
            throw ScriptError("a new image has no " + inQuotes(name) + " which could be set");
        }
        lua_pop(L, 1);
    }
    option(L, index, "image");
    auto* picture = xoj::plugin::api::toImage(L, -1);
    if (!picture) {
        throw ScriptError("a new image needs \"image\", from xoj.image()");
    }
    xoj::plugin::api::putInto(L, *img, *picture);
    const double width = picture->width;
    const double height = picture->height;
    lua_pop(L, 1);
    for (size_t i = 0; i < names.size(); ++i) {
        if (!option(L, index, names[i])) {
            throw ScriptError("a new image needs numbers for \"x\", \"y\", \"width\" and \"height\"");
        }
        box[i] = named(names[i], [&] { return xoj::plugin::readNumber(L, -1); });
        if (i > 1 && box[i] <= 0) {
            throw ScriptError("the width and height of an image are positive");
        }
        lua_pop(L, 1);
    }
    img->setTransformation({box[2] / width, 0, 0, box[3] / height, {box[0], box[1]}});
    return img;
}
}  // namespace

ElementPtr xoj::plugin::api::readNewElement(lua_State* L, int index) {
    index = lua_absindex(L, index);
    const int top = lua_gettop(L);
    const ElementKind* kind = readKind(L, index);
    if (!kind) {
        throw ScriptError("a new element needs a \"kind\", such as \"stroke\"");
    }
    if (kind->id() == "image") {
        ElementPtr picture = readPicture(L, index);
        lua_settop(L, top);
        return picture;
    }
    xoj::kinds::Values values;
    lua_pushnil(L);
    while (lua_next(L, index) != 0) {
        if (lua_type(L, -2) != LUA_TSTRING) {
            throw ScriptError("the properties of an element have names");
        }
        const std::string name = lua_tostring(L, -2);
        if (name != "kind" && name != "data" && name != "link") {
            const bool isBox = name == "x" || name == "y" || name == "width" || name == "height";
            const Property* p = kind->find(name);
            if (!p && !isBox) {
                throw ScriptError("a " + std::string(kind->id()) + " has no " + inQuotes(name));
            }
            values.emplace(name, named(name, [&] {
                               return xoj::plugin::readValue(L, -1, p ? p->type : xoj::kinds::ValueType::NUMBER);
                           }));
        }
        lua_pop(L, 1);
    }
    std::string problem;
    ElementPtr e = xoj::kinds::makeElement(*kind, std::move(values), problem);
    if (!e) {
        throw ScriptError(problem);
    }
    lua_settop(L, top);
    return e;
}

/**
 * Makes a new element. Only inside of xoj.document.edit.
 *
 * Beside the kind the table has the properties of the element. Needed are
 *  - for a "stroke": points. `tool` is "pen" (default), "highlighter" or "eraser"
 *  - for a "text": text. `x` and `y` are its upper left corner
 *  - for a "shape": `shape`, and for "rectangle", "diamond" and "ellipse" x, y, width and height, for "line" and
 *    "arrow" points
 *  - for an "image": `image`, from xoj.image() or of another element, and x, y, width and height, which it is
 *    stretched into
 * Formulas cannot be made in this way. `data` is what the plugin keeps on it, see Element.data, and `link` where a
 * click on it leads, see Element.link.
 *
 * @param element table
 * @param position integer|nil its place, 1 is the lowest. Default: on top
 * @return Element
 *
 * Example:
 * layer:insert{ kind = "text", text = "Title", x = 50, y = 50, font = { name = "Sans", size = 24 } }
 */
static int applib_layerInsert(lua_State* L) {
    const LayerId id = checkHandle<LayerId>(L);
    luaL_checktype(L, 2, LUA_TTABLE);
    lua_settop(L, 3);
    ScriptDocument& doc = documentOf<LayerId>(L);
    Transaction& edit = editOf(L, doc);
    const Element::Index position = readPosition(L, 3);
    ElementPtr e = xoj::plugin::api::readNewElement(L, 2);
    const std::optional<std::string> data =
            option(L, 2, "data") ? named("data", [&] { return readData(L, -1); }) : std::nullopt;
    lua_settop(L, 3);
    if (data) {
        named("data", [&] { checkSet(doc.setData(*e, data)); });
    }
    if (option(L, 2, "link")) {
        named("link", [&] { e->setLink(readLink(L, doc, -1)); });
    }
    lua_settop(L, 3);
    const ElementId made = edit.insert(id, std::move(e), position);
    if (made == ElementId::NONE) {
        throwRefused(doc, id);
    }
    pushHandle(L, doc, made);
    return 1;
}

/**
 * Moves the layer on its page. Only inside of xoj.document.edit.
 *
 * @param number integer the number which it gets, 1 is the lowest
 *
 * Example: layer:move(1)
 */
static int applib_layerMove(lua_State* L) {
    const LayerId id = checkHandle<LayerId>(L);
    luaL_checkinteger(L, 2);
    ScriptDocument& doc = documentOf<LayerId>(L);
    if (!editOf(L, doc).moveLayer(id, readPlace(L, 2))) {
        throwRefused(doc, id);
    }
    return 0;
}

/**
 * Deletes the layer with its elements. An empty one takes the place of the last one. Only inside of xoj.document.edit.
 *
 * Example: layer:remove()
 */
static int applib_layerRemove(lua_State* L) {
    const LayerId id = checkHandle<LayerId>(L);
    ScriptDocument& doc = documentOf<LayerId>(L);
    if (!editOf(L, doc).removeLayer(id)) {
        throwRefused(doc, id);
    }
    return 0;
}

const xoj::plugin::api::ApiReg xoj::plugin::api::layerMethods[] = {
        {"exists", applib_layerExists, xoj::plugin::Permission::NONE, xoj::plugin::api::ApiReg::InEdit::YES,
         xoj::plugin::api::IN_DRAW},
        {"elements", applib_layerElements, xoj::plugin::Permission::NONE, xoj::plugin::api::ApiReg::InEdit::YES,
         xoj::plugin::api::IN_DRAW},
        {"insert", applib_layerInsert},
        {"move", applib_layerMove},
        {"remove", applib_layerRemove},
        {nullptr, nullptr}};

/**
 * Whether the element is in the document, see Page:exists.
 *
 * @return boolean
 *
 * Example: if e:exists() then print(e.kind) end
 */
static int applib_elementExists(lua_State* L) {
    const ElementId id = checkHandle<ElementId>(L);
    ScriptDocument* doc = findDocument<ElementId>(L);
    return pushExists(L, doc && doc->read(id, [](const Element&) {}));
}

/**
 * The place of the element on its layer.
 *
 * @return integer 1 is the lowest
 *
 * Example: print(e:position())
 */
static int applib_elementPosition(lua_State* L) {
    const ElementId id = checkHandle<ElementId>(L);
    ScriptDocument& doc = documentOf<ElementId>(L);
    const auto position = doc.getPosition(id);
    if (!position) {
        throwGone(doc, id);
    }
    pushPlace(L, *position);
    return 1;
}

/**
 * All properties which the element has, by their names.
 *
 * @return table<string, any>
 *
 * Example: for name, value in pairs(e:properties()) do print(name, value) end
 */
static int applib_elementProperties(lua_State* L) {
    const ElementId id = checkHandle<ElementId>(L);
    ScriptDocument& doc = documentOf<ElementId>(L);
    std::vector<std::pair<std::string_view, PropertyValue>> values;
    const bool found = doc.read(id, [&](const Element& e) {
        for (const Property& p: xoj::kinds::kindOf(e).properties()) {
            if (!p.applies || p.applies(e)) {
                values.emplace_back(p.name, p.get(e));
            }
        }
    });
    if (!found) {
        throwGone(doc, id);
    }
    lua_newtable(L);
    for (const auto& [name, value]: values) {
        lua_pushlstring(L, name.data(), name.size());
        xoj::plugin::pushValue(L, value);
        lua_rawset(L, -3);
    }
    return 1;
}

/**
 * Moves the element on its page. Only inside of xoj.document.edit.
 *
 * @param dx number to the right, in points
 * @param dy number down
 *
 * Example: e:move(0, 20)
 */
static int applib_elementMove(lua_State* L) {
    const ElementId id = checkHandle<ElementId>(L);
    ScriptDocument& doc = documentOf<ElementId>(L);
    Transaction& edit = editOf(L, doc);
    const double dx = named("dx", [&] { return xoj::plugin::readNumber(L, 2); });
    const double dy = named("dy", [&] { return xoj::plugin::readNumber(L, 3); });
    changeElement(doc, edit, id).move(dx, dy);
    return 0;
}

/**
 * Takes the element to a layer of any page, or to another place on its own. It stays the same element, and where it was
 * on the page. Only inside of xoj.document.edit.
 *
 * @param layer Layer
 * @param position integer|nil its place there, 1 is the lowest. Default: on top
 *
 * Example: e:moveTo(e.layer, 1)
 */
static int applib_elementMoveTo(lua_State* L) {
    const ElementId id = checkHandle<ElementId>(L);
    const auto& to = readHandle<LayerId>(L, 2);
    ScriptDocument& doc = documentOf<ElementId>(L);
    const LayerId layer = idIn(doc, to);
    Transaction& edit = editOf(L, doc);
    const Element::Index position = readPosition(L, 3);
    layerInfo(doc, layer);
    if (!edit.move(id, layer, position)) {
        throwRefused(doc, id);
    }
    return 0;
}

/**
 * Puts other words in the place of some, wherever they are found in a text or in the label of a shape. The new ones
 * look like the first letter which they replace, and all others stay as they are, links too. If no word is left, the
 * text or the label is removed. Only inside of xoj.document.edit.
 *
 * @param old string as it is written, no pattern
 * @param new string
 * @return integer how often it was found. 0 also for elements which have no words, or whose words cannot be changed
 *
 * Example: local n = e:replaceText("colour", "color")
 */
static int applib_elementReplaceText(lua_State* L) {
    const ElementId id = checkHandle<ElementId>(L);
    ScriptDocument& doc = documentOf<ElementId>(L);
    Transaction& edit = editOf(L, doc);
    const std::string search = named("old", [&] { return xoj::plugin::readText(L, 2); });
    const std::string replacement = named("new", [&] { return xoj::plugin::readText(L, 3); });
    if (search.empty()) {
        throw ScriptError("\"old\" must not be empty");
    }
    const Element* now = edit.find(id);
    if (!now) {
        throwRefused(doc, id);
    }
    const ElementKind& kind = xoj::kinds::kindOf(*now);
    size_t count = 0;
    // Most elements do not have it: they need no copy
    if (kind.searchText(*now).find(search) != std::string::npos) {
        const auto replaced = kind.replaceText(changeElement(doc, edit, id), search, replacement);
        count = replaced.count;
        if (replaced.nothingLeft) {
            edit.remove(id);
        }
    }
    lua_pushinteger(L, static_cast<lua_Integer>(count));
    return 1;
}

/**
 * Deletes the element. Only inside of xoj.document.edit.
 *
 * Example: e:remove()
 */
static int applib_elementRemove(lua_State* L) {
    const ElementId id = checkHandle<ElementId>(L);
    ScriptDocument& doc = documentOf<ElementId>(L);
    if (!editOf(L, doc).remove(id)) {
        throwRefused(doc, id);
    }
    return 0;
}

const xoj::plugin::api::ApiReg xoj::plugin::api::elementMethods[] = {
        {"exists", applib_elementExists, xoj::plugin::Permission::NONE, xoj::plugin::api::ApiReg::InEdit::YES,
         xoj::plugin::api::IN_DRAW},
        {"position", applib_elementPosition, xoj::plugin::Permission::NONE, xoj::plugin::api::ApiReg::InEdit::YES,
         xoj::plugin::api::IN_DRAW},
        {"properties", applib_elementProperties, xoj::plugin::Permission::NONE, xoj::plugin::api::ApiReg::InEdit::YES,
         xoj::plugin::api::IN_DRAW},
        {"move", applib_elementMove},
        {"moveTo", applib_elementMoveTo},
        {"replaceText", applib_elementReplaceText},
        {"remove", applib_elementRemove},
        {nullptr, nullptr}};

#endif
