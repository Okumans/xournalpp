#include "DocumentHandler.h"

#include <utility>  // for exchange

#include "model/DocumentChangeType.h"  // for DocumentChangeType

#include "DocumentListener.h"  // for DocumentListener

DocumentHandler::~DocumentHandler() {
    for (DocumentListener* dl: this->listener) {
        dl->handler = nullptr;
    }
}

void DocumentHandler::addListener(DocumentListener* l) { this->listener.push_back(l); }

void DocumentHandler::removeListener(DocumentListener* l) { this->listener.remove(l); }

void DocumentHandler::fireDocumentChanged(DocumentChangeType type) {
    for (DocumentListener* dl: this->listener) { dl->documentChanged(type); }
}

void DocumentHandler::firePageSizeChanged(size_t page) {
    for (DocumentListener* dl: this->listener) { dl->pageSizeChanged(page); }
}

void DocumentHandler::firePageChanged(size_t page) {
    for (DocumentListener* dl: this->listener) { dl->pageChanged(page); }
}

template <class Notification>
void DocumentHandler::announcePageStructure(Notification notify) {
    const bool outer = std::exchange(this->announcing, true);
    for (DocumentListener* dl: this->listener) {
        notify(dl);
    }
    this->announcing = outer;
    if (!outer && this->pendingSelection) {
        firePageSelected(*std::exchange(this->pendingSelection, std::nullopt));
    }
}

void DocumentHandler::firePageInserted(size_t page) {
    announcePageStructure([page](DocumentListener* dl) { dl->pageInserted(page); });
}

void DocumentHandler::firePageDeleted(size_t page) {
    announcePageStructure([page](DocumentListener* dl) { dl->pageDeleted(page); });
}

void DocumentHandler::firePageMoved(size_t oldPos, size_t newPos) {
    announcePageStructure([oldPos, newPos](DocumentListener* dl) { dl->pageMoved(oldPos, newPos); });
}

void DocumentHandler::firePageSelected(size_t page) {
    if (this->announcing) {
        this->pendingSelection = page;
        return;
    }
    for (DocumentListener* dl: this->listener) { dl->pageSelected(page); }
}
