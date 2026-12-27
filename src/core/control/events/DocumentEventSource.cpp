#include "DocumentEventSource.h"

#include <utility>  // for exchange

#include "model/Document.h"  // for Document

#include "AppEvents.h"

using namespace xoj::events;

DocumentEventSource::DocumentEventSource(AppEvents& events, Document& doc):
        events(events), doc(doc), contentId(doc.getContentId()) {}

void DocumentEventSource::documentChanged(DocumentChangeType type) {
    if (type != DOCUMENT_CHANGE_COMPLETE && type != DOCUMENT_CHANGE_PDF_UPDATED) {
        return;
    }
    const bool replaced = contentId != doc.getContentId();
    contentId = doc.getContentId();
    if (replaced) {
        events.note(Event::DOCUMENT_REPLACED);
    } else if (type == DOCUMENT_CHANGE_PDF_UPDATED) {
        return;  // The undo step tells which pages
    }
    // Opening a document counts as an edit of all its pages
    for (size_t i = 0; i < doc.getPageCount(); ++i) {
        editedNumber(i);
    }
}

void DocumentEventSource::pageSizeChanged(size_t page) { editedNumber(page); }

void DocumentEventSource::pageChanged(size_t page) { editedNumber(page); }

void DocumentEventSource::pageInserted(size_t, const PageRef&) { events.note(Event::PAGE_LIST); }

void DocumentEventSource::pageDeleted(size_t) { events.note(Event::PAGE_LIST); }

void DocumentEventSource::pageMoved(size_t, size_t) { events.note(Event::PAGE_LIST); }

void DocumentEventSource::pageSelected(size_t) { events.note(Event::CURRENT_PAGE); }

void DocumentEventSource::editedNumber(size_t page) {
    if (page < doc.getPageCount()) {
        events.noteEdited(doc.getPage(page));
    }
}
