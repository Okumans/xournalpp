#include "ScriptList.h"

#ifdef ENABLE_PLUGINS

#include <optional>  // for optional
#include <utility>   // for move

#include "control/Control.h"        // for Control
#include "control/ScrollHandler.h"  // for ScrollHandler
#include "gui/MainWindow.h"
#include "gui/XournalView.h"
#include "gui/widgets/ListContents.h"  // for ListContents, ListRow
#include "gui/widgets/RowList.h"       // for RowList, RowListSpec
#include "pdf/base/XojPdfPage.h"       // for XojPdfRectangle
#include "util/i18n.h"                 // for _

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

ScriptList::ScriptList(Plugin& plugin, ListDefinition definition):
        plugin(plugin), def(std::move(definition)), contents(std::make_shared<gui::ListContents>()) {}

std::function<std::unique_ptr<gui::RowList>()> ScriptList::widgetMaker() {
    gui::RowListSpec spec;
    spec.name = def.name;
    spec.empty = def.empty;
    spec.run = [weak = weak_from_this()](const std::string& id) {
        if (const auto self = weak.lock()) {
            self->run(id);
        }
    };
    spec.toggle = [weak = weak_from_this()](const std::string& id, bool on) {
        if (const auto self = weak.lock()) {
            self->toggle(id, on);
        }
    };
    spec.leave = [control = plugin.getControl()]() {
        gtk_widget_grab_focus(control->getWindow()->getXournal()->getWidget());
    };
    return [contents = this->contents, spec = std::move(spec)]() {
        return std::make_unique<gui::RowList>(contents, spec);
    };
}

void ScriptList::setRows(std::vector<gui::ListRow> rows, std::vector<DocumentTarget> newTargets,
                         std::shared_ptr<const LuaFunction> newTables, size_t notShown) {
    targets = std::move(newTargets);
    tables = std::move(newTables);
    contents->setRows(std::move(rows), notShown);
}

void ScriptList::pushRow(lua_State* L, const std::string& id) const {
    const auto place = contents->find(id);
    if (!place) {
        lua_pushnil(L);
        return;
    }
    tables->push(L);
    lua_rawgeti(L, -1, static_cast<lua_Integer>(*place + 1));
    lua_remove(L, -2);
}

void ScriptList::run(const std::string& id) {
    const auto place = contents->find(id);
    if (!place) {
        return;
    }
    Control* control = plugin.getControl();
    if (const DocumentTarget target = targets[*place]; !std::holds_alternative<std::monostate>(target)) {
        ScriptDocument* doc = plugin.getScriptDocument();
        const auto there = doc ? std::visit([doc](const auto& id) { return placeOf(*doc, id); }, target) : std::nullopt;
        if (!there) {
            plugin.showToast(_("This is not in the document any more"));
            return;
        }
        control->getScrollHandler()->jumpToPage(there->page, there->box);
    }
    if (def.run) {
        // Held: the function may take the panel away, or set other rows
        const auto self = shared_from_this();
        plugin.callForUser(def.run, [self, id](lua_State* L) {
            self->pushRow(L, id);
            return 1;
        });
    }
}

void ScriptList::toggle(const std::string& id, bool on) {
    if (!def.toggle || !contents->find(id)) {
        return;
    }
    const auto self = shared_from_this();
    plugin.callForUser(def.toggle, [self, id, on](lua_State* L) {
        self->pushRow(L, id);
        lua_pushboolean(L, on);
        return 2;
    });
}

}  // namespace xoj::plugin

#endif
