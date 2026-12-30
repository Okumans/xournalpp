#include "DocumentHandler.h"

#include <utility>  // for exchange

#include "model/DocumentChangeType.h"  // for DocumentChangeType

#include "DocumentListener.h"  // for DocumentListener

DocumentHandler::~DocumentHandler() {
    this->listeners.tell([](DocumentListener& dl) { dl.handler = nullptr; });
}

void DocumentHandler::addListener(DocumentListener* l) { this->listeners.add(l); }

void DocumentHandler::removeListener(DocumentListener* l) { this->listeners.remove(l); }

void DocumentHandler::fireDocumentChanged(DocumentChangeType type) {
    this->listeners.tell([type](DocumentListener& dl) { dl.documentChanged(type); });
}

void DocumentHandler::firePageSizeChanged(size_t page) {
    this->listeners.tell([page](DocumentListener& dl) { dl.pageSizeChanged(page); });
}

void DocumentHandler::firePageChanged(size_t page) {
    this->listeners.tell([page](DocumentListener& dl) { dl.pageChanged(page); });
}

template <class Notification>
void DocumentHandler::announcePageStructure(Notification notify) {
    const bool outer = std::exchange(this->announcing, true);
    this->listeners.tell([&](DocumentListener& dl) { notify(dl); });
    this->announcing = outer;
    if (outer) {
        return;
    }
    if (this->pendingSelection) {
        firePageSelected(*std::exchange(this->pendingSelection, std::nullopt));
    }
    firePageListChanged();
}

void DocumentHandler::firePageListChanged() {
    if (this->announcingTogether) {
        this->pageListChanged = true;
        return;
    }
    this->listeners.tell([](DocumentListener& dl) { dl.pageListChanged(); });
}

void DocumentHandler::announceTogether(const std::function<void()>& announcements) {
    this->announcingTogether = true;
    announcements();
    this->announcingTogether = false;
    if (std::exchange(this->pageListChanged, false)) {
        firePageListChanged();
    }
}

void DocumentHandler::firePageInserted(size_t number, const PageRef& page) {
    announcePageStructure([&](DocumentListener& dl) { dl.pageInserted(number, page); });
}

void DocumentHandler::firePageDeleted(size_t page) {
    announcePageStructure([page](DocumentListener& dl) { dl.pageDeleted(page); });
}

void DocumentHandler::firePageMoved(size_t oldPos, size_t newPos) {
    announcePageStructure([oldPos, newPos](DocumentListener& dl) { dl.pageMoved(oldPos, newPos); });
}

void DocumentHandler::firePageSelected(size_t page) {
    if (this->announcing) {
        this->pendingSelection = page;
        return;
    }
    this->listeners.tell([page](DocumentListener& dl) { dl.pageSelected(page); });
}
