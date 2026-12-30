#include "ScriptRows.h"

#ifdef ENABLE_PLUGINS

#include <optional>  // for optional
#include <utility>   // for move

#include "control/Control.h"        // for Control
#include "control/ScrollHandler.h"  // for ScrollHandler
#include "pdf/base/XojPdfPage.h"    // for XojPdfRectangle
#include "util/i18n.h"              // for _

#include "Plugin.h"          // for Plugin, LuaFunction
#include "ScriptDocument.h"  // for ScriptDocument

namespace xoj::plugin {

namespace {
struct Place {
    size_t page;
    XojPdfRectangle box{0, 0, -1, -1};  ///< The whole page
};

std::optional<Place> placeOf(ScriptDocument& doc, PageId id) {
    const auto page = doc.getPage(id);
    return page ? std::optional(Place{page->number}) : std::nullopt;
}
std::optional<Place> placeOf(ScriptDocument& doc, LayerId id) {
    const auto layer = doc.getLayer(id);
    return layer ? placeOf(doc, layer->page) : std::nullopt;
}
std::optional<Place> placeOf(ScriptDocument& doc, ElementId id) {
    auto place = placeOf(doc, doc.getLayerOf(id));
    const bool found = place && doc.read(id, [&](const Element& e) {
        const auto& box = e.getBoundingBox();
        place->box = {box.x, box.y, box.x + box.width, box.y + box.height};
    });
    return found ? place : std::nullopt;
}
std::optional<Place> placeOf(ScriptDocument&, std::monostate) { return std::nullopt; }
}  // namespace

ScriptRows::ScriptRows(Plugin& plugin, std::weak_ptr<const void> owner, ListFunctions functions,
                       const std::vector<std::string>& ids, std::vector<DocumentTarget> targets,
                       std::shared_ptr<const LuaFunction> tables):
        plugin(plugin),
        owner(std::move(owner)),
        functions(std::move(functions)),
        targets(std::move(targets)),
        tables(std::move(tables)) {
    for (size_t i = 0; i < ids.size(); ++i) {
        places.emplace(ids[i], i);
    }
}

void ScriptRows::pushRow(lua_State* L, const std::string& id) const {
    const auto place = places.find(id);
    if (place == places.end()) {
        lua_pushnil(L);
        return;
    }
    tables->push(L);
    lua_rawgeti(L, -1, static_cast<lua_Integer>(place->second + 1));
    lua_remove(L, -2);
}

void ScriptRows::run(const std::string& id) const {
    const auto place = places.find(id);
    if (place == places.end() || owner.expired()) {
        return;
    }
    Control* control = plugin.getControl();
    if (const DocumentTarget target = targets[place->second]; !std::holds_alternative<std::monostate>(target)) {
        ScriptDocument* doc = plugin.getScriptDocument();
        const auto there = doc ? std::visit([doc](const auto& id) { return placeOf(*doc, id); }, target) : std::nullopt;
        if (!there) {
            plugin.showToast(_("This is not in the document any more"));
            return;
        }
        control->getScrollHandler()->jumpToPage(there->page, there->box);
    }
    if (functions.run) {
        // Held: the function may take the panel away, or set other rows
        const auto self = shared_from_this();
        plugin.callForUser(functions.run, [self, id](lua_State* L) {
            self->pushRow(L, id);
            return 1;
        });
    }
}

void ScriptRows::toggle(const std::string& id, bool on) const {
    if (!functions.toggle || !places.contains(id) || owner.expired()) {
        return;
    }
    const auto self = shared_from_this();
    plugin.callForUser(functions.toggle, [self, id, on](lua_State* L) {
        self->pushRow(L, id);
        lua_pushboolean(L, on);
        return 2;
    });
}

}  // namespace xoj::plugin

#endif
