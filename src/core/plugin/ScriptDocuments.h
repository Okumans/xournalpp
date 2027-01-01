/*
 * Xournal++
 *
 * The documents which the script of one plugin works with: the open one, and for a while others, such as the new one of
 * an import
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include "config-features.h"  // for ENABLE_PLUGINS

#ifdef ENABLE_PLUGINS

#include <memory>         // for shared_ptr
#include <unordered_map>  // for unordered_map

#include "util/Registration.h"  // for Registration

#include "ScriptDocument.h"  // for ScriptDocument, DocumentNumber

extern "C" {
#include <lua.h>  // for lua_State
}

namespace xoj::plugin {

/**
 * The script keeps the number of a document, never a pointer: what it still has of one which is gone finds nothing.
 * For the thread of the script only.
 */
class ScriptDocuments {
public:
    /// @param open the document in the window, which is there as long as this object
    explicit ScriptDocuments(ScriptDocument& open): open(open) {}
    ScriptDocuments(const ScriptDocuments&) = delete;
    ScriptDocuments& operator=(const ScriptDocuments&) = delete;

    /// Those of this script, or nullptr
    static ScriptDocuments* of(lua_State* L);
    /// For the functions of the script. It has to live until the state is closed, or until setFor(L, nullptr)
    static void setFor(lua_State* L, ScriptDocuments* documents);

    ScriptDocument& getOpen() const { return open; }
    /// nullptr if it is gone, or belongs to another script
    ScriptDocument* find(DocumentNumber number) const;

    /**
     * The script finds the document until the registration goes. That has to be before the document, and not while a
     * function of the script works with it. It may be after this object.
     * @param document of a Document which is shared already: a change without its lock would not change its version,
     * and the script would go on with layers and elements which are gone
     */
    [[nodiscard]] xoj::util::Registration add(ScriptDocument& document);

private:
    using Others = std::unordered_map<DocumentNumber, ScriptDocument*>;

    ScriptDocument& open;
    std::shared_ptr<Others> others = std::make_shared<Others>();
};

}  // namespace xoj::plugin

#endif
