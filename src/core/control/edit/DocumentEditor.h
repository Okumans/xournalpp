/*
 * Xournal++
 *
 * The door for whoever wants to change the document: all of it or nothing
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <functional>  // for function
#include <string>      // for string

#include "Transaction.h"  // for Transaction

class Document;
class UndoRedoHandler;

namespace xoj::edit {

class WorkInProgress;

enum class EditResult {
    DONE,
    NOTHING,    ///< The function has changed nothing: no undo step
    CANCELLED,  ///< It has returned false
    BUSY,       ///< A gesture has elements of the document, or the user has opened one of them in the text editor
    NESTED,     ///< Another edit is not finished yet
    DOCUMENT_CHANGED,  ///< Somebody else has changed the document while the function ran
};

/**
 * Gestures which show what they do while they do it use an EditRecorder. Every other change is made here.
 *
 * Only the thread which made the document may use it.
 */
class DocumentEditor {
public:
    DocumentEditor(Document& doc, UndoRedoHandler& undoRedo, WorkInProgress& work);

    using Edit = std::function<bool(Transaction&)>;
    /**
     * Runs `fn` with no lock held. If it returns true, everything which it changed is exchanged under one lock and is
     * one undo step, and then the listeners are told. If it returns false or throws, or with any other result than
     * DONE, nothing has happened: the document, the undo history and the listeners know nothing of it.
     */
    EditResult edit(std::string undoText, const Edit& fn);

private:
    EditResult commit(Transaction& transaction);

    Document& doc;
    UndoRedoHandler& undoRedo;
    WorkInProgress& work;
    bool running = false;
};

}  // namespace xoj::edit
