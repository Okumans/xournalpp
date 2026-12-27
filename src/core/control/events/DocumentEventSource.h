/*
 * Xournal++
 *
 * Notes what the document tells its listeners
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstddef>  // for size_t
#include <cstdint>  // for uint64_t

#include "model/DocumentChangeType.h"  // for DocumentChangeType
#include "model/DocumentListener.h"    // for DocumentListener

class Document;

namespace xoj::events {
class AppEvents;

class DocumentEventSource final: public DocumentListener {
public:
    DocumentEventSource(AppEvents& events, Document& doc);

    void documentChanged(DocumentChangeType type) override;
    void pageSizeChanged(size_t page) override;
    void pageChanged(size_t page) override;
    void pageInserted(size_t number, const PageRef& page) override;
    void pageDeleted(size_t page) override;
    void pageMoved(size_t oldPos, size_t newPos) override;
    void pageSelected(size_t page) override;

private:
    void editedNumber(size_t page);

    AppEvents& events;
    Document& doc;
    uint64_t contentId;  ///< Of the document which was last seen
};

}  // namespace xoj::events
