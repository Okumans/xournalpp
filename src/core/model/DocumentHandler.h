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

#include <cstddef>     // for size_t
#include <functional>  // for function
#include <optional>    // for optional

#include "util/ListenerList.h"  // for ListenerList

#include "DocumentChangeType.h"  // for DocumentChangeType
#include "PageRef.h"             // for PageRef

class DocumentListener;

/// Listeners may come and go while they are told something, see ListenerList
class DocumentHandler {
public:
    DocumentHandler() = default;
    /// Listeners may outlive the handler: they forget it
    ~DocumentHandler();

public:
    void fireDocumentChanged(DocumentChangeType type);
    void firePageSizeChanged(size_t page);
    void firePageChanged(size_t page);
    /**
     * The changes of the list of pages are announced one by one, in the order in which they were made. The document may
     * be further than that: whoever keeps a list of the pages changes it by what it is told, and does not look the page
     * up by its number.
     */
    void firePageInserted(size_t number, const PageRef& page);
    void firePageDeleted(size_t page);
    void firePageMoved(size_t oldPos, size_t newPos);
    // void firePageLoaded(PageRef page);
    /// The listeners hear only once, at the end, that the list of pages has changed
    void announceTogether(const std::function<void()>& announcements);
    void firePageSelected(size_t page);

    /// Some listeners know the new page numbers, others do not yet: not the moment to change pages
    bool isAnnouncingPages() const { return announcing || announcingTogether; }

private:
    /// Tells every listener of a change of the page numbers. A page selected meanwhile names a new number, so it is
    /// announced only once all of them know the new numbers.
    template <class Notification>
    void announcePageStructure(Notification notify);

    void firePageListChanged();

    void addListener(DocumentListener* l);
    void removeListener(DocumentListener* l);

private:
    xoj::util::ListenerList<DocumentListener> listeners;
    bool announcing = false;
    bool announcingTogether = false;
    bool pageListChanged = false;  ///< meanwhile
    std::optional<size_t> pendingSelection;

    friend class DocumentListener;
};
