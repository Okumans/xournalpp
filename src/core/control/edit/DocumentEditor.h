/*
 * Xournal++
 *
 * The door for whoever wants to change the document: all of it or nothing
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <functional>  // for function
#include <memory>      // for unique_ptr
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

    /// An edit which has begun. Whoever lets go of it without finish() gives it up: then nothing has happened. Not to
    /// be kept longer than the document and its editor
    class OpenEdit {
    public:
        Transaction& getTransaction() { return transaction; }

    private:
        friend class DocumentEditor;
        OpenEdit(DocumentEditor& editor, std::string undoText);

        struct Running {
            explicit Running(bool& flag): flag(flag) { flag = true; }
            ~Running() { flag = false; }
            Running(const Running&) = delete;
            Running& operator=(const Running&) = delete;
            bool& flag;
        } running;  ///< The last thing to go
        Transaction transaction;
    };

    /**
     * edit() in two halves, for who cannot do it in one function, as the import of a file which works in slices. Until
     * it is finished or given up, every other edit is NESTED. So it is for a document which nobody else has: in the
     * one of the window the user changes something meanwhile, and it ends as DOCUMENT_CHANGED.
     * @param result DONE if it has begun, else why not
     * @return nullptr if it could not begin
     */
    [[nodiscard]] std::unique_ptr<OpenEdit> begin(std::string undoText, EditResult& result);
    /// As when the function of edit() has returned true
    EditResult finish(std::unique_ptr<OpenEdit> open);

private:
    /// The document cannot be changed now
    bool isBusy() const;
    EditResult commit(Transaction& transaction);

    Document& doc;
    UndoRedoHandler& undoRedo;
    WorkInProgress& work;
    bool running = false;
};

}  // namespace xoj::edit
