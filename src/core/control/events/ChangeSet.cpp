#include "ChangeSet.h"

#include <unordered_set>  // for unordered_set

namespace xoj::events {

void ChangeSet::add(const ChangeSet& later) {
    documentReplaced |= later.documentReplaced;
    pageList |= later.pageList;
    selection |= later.selection;
    currentPage |= later.currentPage;
    tool |= later.tool;
    saved |= later.saved;
    std::unordered_set<PageRef> known(editedPages.begin(), editedPages.end());
    for (const PageRef& page: later.editedPages) {
        if (known.insert(page).second) {
            editedPages.push_back(page);
        }
    }
    for (const auto& [plugin, changes]: later.settings) {
        const auto [mine, isFirst] = settings.try_emplace(plugin, changes);
        if (!isFirst) {
            mine->second.names.insert(changes.names.begin(), changes.names.end());
            if (mine->second.origin != changes.origin) {
                mine->second.origin.clear();
            }
        }
    }
    if (origin != later.origin) {
        origin.clear();
    }
}

}  // namespace xoj::events
