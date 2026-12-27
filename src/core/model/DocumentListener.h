/*
 * Xournal++
 *
 * Document listener
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstddef>  // for size_t

#include "DocumentChangeType.h"  // for DocumentChangeType
#include "PageRef.h"             // for PageRef

class DocumentHandler;

/// The number of the page that had the number `page` before the page at oldPos moved to newPos
constexpr size_t pageNumberAfterMove(size_t page, size_t oldPos, size_t newPos) {
    if (page == oldPos) {
        return newPos;
    }
    if (oldPos < newPos && page > oldPos && page <= newPos) {
        return page - 1;
    }
    if (newPos < oldPos && page >= newPos && page < oldPos) {
        return page + 1;
    }
    return page;
}

class DocumentListener {
    friend class DocumentHandler;

public:
    DocumentListener();
    virtual ~DocumentListener();

public:
    void registerListener(DocumentHandler* handler);
    void unregisterListener();

    virtual void documentChanged(DocumentChangeType type);
    virtual void pageSizeChanged(size_t page);
    virtual void pageChanged(size_t page);
    virtual void pageInserted(size_t number, const PageRef& page);
    virtual void pageDeleted(size_t page);
    virtual void pageMoved(size_t oldPos, size_t newPos);
    /// After these three, once every listener knows the new page numbers, and the current page is settled
    virtual void pageListChanged();
    virtual void pageSelected(size_t page);

private:
    DocumentHandler* handler = nullptr;
};
