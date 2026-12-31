#include "PopplerGlibPageBookmarkIterator.h"

#include <utility>  // for move

#include <poppler-action.h>    // for poppler_action_free
#include <poppler-document.h>  // for poppler_index_iter_free

#include "pdf/popplerapi/PopplerGlibAction.h"  // for PopplerGlibAction
#include "pdf/popplerapi/PopplerRelease.h"     // for releaseLater

class XojPdfAction;

PopplerGlibPageBookmarkIterator::PopplerGlibPageBookmarkIterator(PopplerIndexIter* iter,
                                                                 std::shared_ptr<PopplerDocument> document,
                                                                 std::shared_ptr<std::mutex> mutex):
        iter(iter,
             [mutex](PopplerIndexIter* i) {
                 xoj::popplerapi::releaseLater([i] { poppler_index_iter_free(i); }, mutex);
             }),
        document(std::move(document)),
        mutex(std::move(mutex)) {}

auto PopplerGlibPageBookmarkIterator::next() -> bool {
    std::lock_guard lock(*this->mutex);
    return poppler_index_iter_next(iter.get());
}

auto PopplerGlibPageBookmarkIterator::isOpen() -> bool {
    std::lock_guard lock(*this->mutex);
    return poppler_index_iter_is_open(iter.get());
}

auto PopplerGlibPageBookmarkIterator::getChildIter() -> XojPdfBookmarkIterator* {
    std::lock_guard lock(*this->mutex);
    PopplerIndexIter* child = poppler_index_iter_get_child(iter.get());
    if (child == nullptr) {
        return nullptr;
    }

    return new PopplerGlibPageBookmarkIterator(child, document, mutex);
}

auto PopplerGlibPageBookmarkIterator::getAction() -> XojPdfAction* {
    std::lock_guard lock(*this->mutex);
    PopplerAction* action = poppler_index_iter_get_action(iter.get());

    if (action == nullptr) {
        return nullptr;
    }

    XojPdfAction* result = new PopplerGlibAction(action, document.get(), mutex, true);
    poppler_action_free(action);  // XojPdfAction does not own action.

    return result;
}
