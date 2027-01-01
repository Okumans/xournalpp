#include "ScriptDocuments.h"

#include "config-features.h"  // for ENABLE_PLUGINS

#ifdef ENABLE_PLUGINS

#include "util/Assert.h"  // for xoj_assert

namespace xoj::plugin {

namespace {
constexpr const char* REGISTRY_KEY = "Xournalpp_Documents";
}

ScriptDocuments* ScriptDocuments::of(lua_State* L) {
    lua_getfield(L, LUA_REGISTRYINDEX, REGISTRY_KEY);
    auto* self = static_cast<ScriptDocuments*>(lua_touserdata(L, -1));
    lua_pop(L, 1);
    return self;
}

void ScriptDocuments::setFor(lua_State* L, ScriptDocuments* documents) {
    if (documents) {
        lua_pushlightuserdata(L, documents);
    } else {
        lua_pushnil(L);
    }
    lua_setfield(L, LUA_REGISTRYINDEX, REGISTRY_KEY);
}

ScriptDocument* ScriptDocuments::find(DocumentNumber number) const {
    if (number == this->open.getNumber()) {
        return &this->open;
    }
    const auto it = this->others->find(number);
    return it == this->others->end() ? nullptr : it->second;
}

xoj::util::Registration ScriptDocuments::add(ScriptDocument& document) {
    xoj_assert(document.isShared());
    const DocumentNumber number = document.getNumber();
    [[maybe_unused]] const bool isNew = this->others->emplace(number, &document).second;
    xoj_assert(isNew && &document != &this->open);
    return xoj::util::Registration([others = std::weak_ptr(this->others), number] {
        if (const auto all = others.lock()) {
            all->erase(number);
        }
    });
}

}  // namespace xoj::plugin

#endif
