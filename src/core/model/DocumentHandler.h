/*
 * Xournal++
 *
 * Document handler
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstddef>  // for size_t
#include <list>     // for list
#include <optional>  // for optional

#include "DocumentChangeType.h"  // for DocumentChangeType

class DocumentListener;

class DocumentHandler {
public:
    DocumentHandler() = default;
    /// Listeners may outlive the handler: they forget it
    ~DocumentHandler();

public:
    void fireDocumentChanged(DocumentChangeType type);
    void firePageSizeChanged(size_t page);
    void firePageChanged(size_t page);
    void firePageInserted(size_t page);
    void firePageDeleted(size_t page);
    void firePageMoved(size_t oldPos, size_t newPos);
    // void firePageLoaded(PageRef page);
    void firePageSelected(size_t page);

private:
    /// Tells every listener of a change of the page numbers. A page selected meanwhile names a new number, so it is
    /// announced only once all of them know the new numbers.
    template <class Notification>
    void announcePageStructure(Notification notify);

    void addListener(DocumentListener* l);
    void removeListener(DocumentListener* l);

private:
    std::list<DocumentListener*> listener;
    bool announcing = false;
    std::optional<size_t> pendingSelection;

    friend class DocumentListener;
};
