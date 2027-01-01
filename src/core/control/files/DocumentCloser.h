/*
 * Xournal++
 *
 * Closes the document, and asks before if it has unsaved changes
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <functional>
#include <memory>
#include <vector>

#include "util/raii/AliveFlag.h"  // for AliveFlag

class Autosave;
class Document;
class DocumentSaver;
class FileDialogs;
class UndoRedoHandler;

class DocumentCloser final {
public:
    struct Host {
        /// A job reads the document. runWaitingCloses() has to be called once it is done
        std::function<bool()> isBlocked;
        /// Gives the document what is held outside of it: gestures, the selection, the text being typed
        std::function<void()> endEditing;
        /// The document is about to be closed, unless the user says no
        std::function<void()> leaveDocument;
        /// The document is closed: nothing may go on with it
        std::function<void()> beforeClear;
        /// There is no document any more
        std::function<void()> afterClear;
        /// A close, or what needs the document free, has to wait. An export may take long: the user is told, and may
        /// stop it
        std::function<void()> askWhileBlocked{};
    };

    DocumentCloser(Document& doc, UndoRedoHandler& undoRedo, DocumentSaver& saver, Autosave& autosave,
                   FileDialogs& dialogs, Host host);

    /**
     * Close the current document, prompting to save unsaved changes. There is one question at a time: if an older close
     * still asks, its question goes, and it gets false from the main loop.
     * Only a question without "Cancel" stays; then the new close gets false.
     *
     * @param callback Called after trying to close the document, with param true in case of success, false otherwise.
     * @param allowDestroy Whether clicking "Discard" should destroy the current document.
     * @param allowCancel Whether the user should be able to cancel closing the document.
     * @param forceClose Whether to skip the save dialog and unconditionally discard unsaved changes.
     * @return true if the user closed the document, otherwise false.
     */
    void close(std::function<void(bool)> callback, bool allowDestroy = false, bool allowCancel = true,
               bool forceClose = false);

    /**
     * "Closes" the document, preparing the editor for a new document.
     */
    void closeDocument();

    /**
     * Calls it with true: at once, or once the job which holds the document is done. With false if that job failed: as
     * with close(), going on would hide its message.
     */
    void runWhenFree(std::function<void(bool isFree)> callback);

    /// The close which asks is not wanted any more: takes its question away. It gets false from the main loop
    /// @return false if it has to be answered: it stays
    bool withdrawQuestion();

    /// The blocking jobs are done: does, from the main loop, what was asked for meanwhile
    void runWaitingCloses();
    /// The blocking job failed: closing the document, if asked for meanwhile, would hide that. Unless it is forced.
    void cancelWaitingCloses();

private:
    Document* doc;
    UndoRedoHandler* undoRedo;
    DocumentSaver* saver;
    Autosave* autosave;
    FileDialogs* dialogs;
    Host host;

    /// What came while a blocking job was running
    struct Waiting {
        std::function<void()> run;     ///< once the job is done
        std::function<void()> cancel;  ///< if the job failed. Empty: it has to be run anyway
    };
    std::vector<Waiting> waiting;

    void askWhileBlocked();

    /// The open question about unsaved changes
    struct Question {
        std::function<void(bool)> callback;
        std::function<void()> close;
        bool allowCancel;
    };
    std::shared_ptr<Question> question;

    xoj::util::AliveFlag aliveFlag;
};
