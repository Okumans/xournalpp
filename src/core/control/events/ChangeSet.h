/*
 * Xournal++
 *
 * What happened to the document and the window since the last delivery of events
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstddef>  // for size_t
#include <string>   // for string
#include <vector>   // for vector

#include "model/PageRef.h"  // for PageRef

namespace xoj::events {

/// The kinds of change. Their order is the order in which one delivery tells about them
enum class Event : size_t { DOCUMENT_REPLACED, PAGE_LIST, PAGES_EDITED, SELECTION, CURRENT_PAGE, TOOL, SAVED };
inline constexpr size_t EVENT_COUNT = 7;

struct ChangeSet {
    bool documentReplaced = false;  ///< opened, closed, new
    bool pageList = false;          ///< inserted, deleted, moved
    /// In the order of their first edit. A page may have left the document since
    std::vector<PageRef> editedPages;
    bool selection = false;
    bool currentPage = false;
    bool tool = false;
    bool saved = false;
    /// The plugin whose edits these are; empty: the user, or several
    std::string origin;

    bool has(Event e) const {
        switch (e) {
            case Event::DOCUMENT_REPLACED:
                return documentReplaced;
            case Event::PAGE_LIST:
                return pageList;
            case Event::PAGES_EDITED:
                return !editedPages.empty();
            case Event::SELECTION:
                return selection;
            case Event::CURRENT_PAGE:
                return currentPage;
            case Event::TOOL:
                return tool;
            case Event::SAVED:
                return saved;
        }
        return false;
    }
};

}  // namespace xoj::events
