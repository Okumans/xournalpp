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

DocumentEditor::OpenEdit::OpenEdit(DocumentEditor& editor, std::string undoText):
        running(editor.running), transaction(editor.doc, editor.work, std::move(undoText)) {}

auto DocumentEditor::edit(std::string undoText, const Edit& fn) -> EditResult {
    EditResult result = EditResult::DONE;
    auto open = begin(std::move(undoText), result);
    if (!open) {
        return result;
    }
    if (!fn(open->transaction)) {
        return EditResult::CANCELLED;
    }
    return finish(std::move(open));
}

auto DocumentEditor::begin(std::string undoText, EditResult& result) -> std::unique_ptr<OpenEdit> {
    result = this->running ? EditResult::NESTED : isBusy() ? EditResult::BUSY : EditResult::DONE;
    return result == EditResult::DONE ? std::unique_ptr<OpenEdit>(new OpenEdit(*this, std::move(undoText))) : nullptr;
}

// `open` goes when all is told: a listener does not begin another edit in the middle of this one
auto DocumentEditor::finish(std::unique_ptr<OpenEdit> open) -> EditResult { return commit(open->transaction); }

bool DocumentEditor::isBusy() const {
    // Listeners who know the numbers of the pages from before may be asked while a page comes or goes
    const DocumentHandler* events = this->doc.getHandler();
    return this->work.isGestureHoldingElements() || (events && events->isAnnouncingPages());
}

auto DocumentEditor::commit(Transaction& transaction) -> EditResult {
    // The function may have run a main loop
    if (!transaction.isDocumentUnchanged()) {
        return EditResult::DOCUMENT_CHANGED;
    }
    if (!transaction.reduce()) {
        return EditResult::NOTHING;
    }
    if (isBusy() || transaction.concernsOpenText(this->work)) {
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
