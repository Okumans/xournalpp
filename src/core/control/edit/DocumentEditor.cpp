#include "DocumentEditor.h"

#include <utility>  // for move

#include "model/Document.h"         // for Document
#include "model/DocumentHandler.h"  // for DocumentHandler
#include "undo/EditRecorder.h"      // for EditRecorder
#include "undo/UndoAction.h"        // for UndoAction, UndoActionPtr
#include "undo/UndoRedoHandler.h"   // for UndoRedoHandler

#include "WorkInProgress.h"  // for WorkInProgress

namespace xoj::edit {

DocumentEditor::DocumentEditor(Document& doc, UndoRedoHandler& undoRedo, WorkInProgress& work):
        doc(doc), undoRedo(undoRedo), work(work) {}

auto DocumentEditor::edit(std::string undoText, const Edit& fn) -> EditResult {
    if (this->running) {
        return EditResult::NESTED;
    }
    // Listeners who know the numbers of the pages from before may be asked while a page comes or goes
    const DocumentHandler* events = this->doc.getHandler();
    if (this->work.isGestureHoldingElements() || (events && events->isAnnouncingPages())) {
        return EditResult::BUSY;
    }
    // Until all is told: a listener does not begin another edit in the middle of this one
    struct Running {
        explicit Running(bool& flag): flag(flag) { flag = true; }
        ~Running() { flag = false; }
        bool& flag;
    } const running(this->running);

    Transaction transaction(this->doc, this->work, std::move(undoText));
    if (!fn(transaction)) {
        return EditResult::CANCELLED;
    }
    return commit(transaction);
}

auto DocumentEditor::commit(Transaction& transaction) -> EditResult {
    // The function may have run a main loop
    if (!transaction.isDocumentUnchanged()) {
        return EditResult::DOCUMENT_CHANGED;
    }
    if (!transaction.reduce()) {
        return EditResult::NOTHING;
    }
    if (this->work.isGestureHoldingElements() || transaction.concernsOpenText(this->work)) {
        return EditResult::BUSY;
    }

    const auto selectAgain = this->work.keepSelection(transaction.getPagesOfElements());
    EditRecorder edit(this->doc);
    {
        const EditRecorder::Together together(edit);
        transaction.apply(edit);
    }
    // The step is in the history before anybody hears of the change
    auto arrows = edit.takeMovedArrows();
    UndoActionPtr step = edit.finish(std::move(transaction.undoText));
    UndoAction& told = *step;
    this->undoRedo.addUndoAction(std::move(step));
    told.tell(nullptr);
    xoj::undo::tell(std::move(arrows));
    if (selectAgain) {
        selectAgain();
    }
    return EditResult::DONE;
}

}  // namespace xoj::edit
