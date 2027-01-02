/*
 * Xournal++
 *
 * Closes the document, and asks before if it has unsaved changes.
 *
 * There is at most one request at a time: a close(), or a runWhenFree(). It waits for a job, asks the user or saves,
 * and stays the same request all the while. The newest one counts. The one before gets false from the main loop, its
 * question goes, and nothing of it comes later. Only what it has begun to save is still saved.
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <functional>
#include <memory>

#include "util/raii/AliveFlag.h"    // for AliveFlag
#include "util/raii/GSourceURef.h"  // for GSourceURef

class Autosave;
class Document;
class DocumentSaver;
class FileDialogs;
class UndoRedoHandler;

class DocumentCloser final {
public:
    struct Host {
        /// A job reads the document, or an export is not done. runWaitingCloses() has to be called once neither is so
        std::function<bool()> isBlocked;
        /// Gives the document what is held outside of it: gestures, the selection, the text being typed
        std::function<void()> endEditing;
        /// The document is about to be closed, unless the user says no
        std::function<void()> leaveDocument;
        /// The document is closed: nothing may go on with it
        std::function<void()> beforeClear;
        /// There is no document any more
        std::function<void()> afterClear;
        /// A request has to wait. An export may take long: the user is told, and may stop it, or give up the request if
        /// that may be cancelled
        std::function<void(bool allowCancel)> askWhileBlocked{};
        /// No request waits any more: what askWhileBlocked() asked has no meaning
        std::function<void()> nobodyWaits{};
        /// Whether the user is in the middle of something which is in no step of undo yet: a stroke under the pen, a
        /// dialog with something typed. A request which has waited for an export comes at a moment they did not choose
        std::function<bool()> isUserBusy{};
    };

    DocumentCloser(Document& doc, UndoRedoHandler& undoRedo, DocumentSaver& saver, Autosave& autosave,
                   FileDialogs& dialogs, Host host);
    ~DocumentCloser();

    /**
     * Close the current document, prompting to save unsaved changes.
     *
     * @param callback Called once, after trying to close the document, with param true in case of success, false
     * otherwise.
     * @param allowDestroy Whether clicking "Discard" should destroy the current document.
     * @param allowCancel Whether the user should be able to cancel closing the document. If not, newer requests do not
     * count: they get false at once.
     * @param forceClose Whether to skip the save dialog and unconditionally discard unsaved changes.
     * @param owner See withdraw()
     */
    void close(std::function<void(bool)> callback, bool allowDestroy = false, bool allowCancel = true,
               bool forceClose = false, const void* owner = nullptr);

    /**
     * "Closes" the document, preparing the editor for a new document.
     */
    void closeDocument();

    /**
     * Calls it with true: at once, or once the job which holds the document is done. With false if that job failed: as
     * with close(), going on would hide its message.
     * @param owner See withdraw()
     */
    void runWhenFree(std::function<void(bool isFree)> callback, const void* owner = nullptr);

    /// The request of this owner is not wanted any more, whatever it is at. Nothing happens if it has ended, or if the
    /// request is that of somebody else. It gets false from the main loop
    void withdraw(const void* owner);

    /// The document is free: does, from the main loop, what was asked for meanwhile
    void runWaitingCloses();
    /// The blocking job failed: closing the document, if asked for meanwhile, would hide that. Unless it is forced.
    void cancelWaitingCloses();

    /// The program ends: all requests get false from now on
    void stop();
    bool isStopped() const { return stopped; }

    bool hasRequest() const { return pending != nullptr; }
    /// The request cannot go on before a job is done
    bool isWaiting() const;
    /// Whether the request is of this owner, see withdraw()
    bool hasRequestOf(const void* owner) const;
    /// Whether there is a request, and a newer one may take its place
    bool mayCancel() const;
    /// The user asks for the same again: if it waits, tells once more what for
    void remind();
    /// Called from the main loop after a request has ended
    void setRequestEndHandler(std::function<void()> handler) { onRequestEnd = std::move(handler); }

private:
    struct Request;

    void begin(std::shared_ptr<Request> request);
    /// Makes room for a new request. @return false if there is none
    bool supersede();
    /// Takes the pending request away
    void drop();

    /// The next step: waits if the document is not free, asks if there is something to ask about, else ends. Every
    /// step comes back here, so that whatever happened meanwhile is seen
    void goOn(const std::shared_ptr<Request>& request);
    /// From the main loop, unless it is called off until then
    void goOnLater(const std::shared_ptr<Request>& request);
    /// goOn() once the user is not in the middle of something, see Host::isUserBusy
    void goOnWhenUserIsReady(const std::shared_ptr<Request>& request);
    void ask(const std::shared_ptr<Request>& request);
    void answered(const std::shared_ptr<Request>& request, int response);
    void saved(const std::shared_ptr<Request>& request, bool ok);
    void end(const std::shared_ptr<Request>& request, bool ok);
    /// From the main loop: to the host if nobody waits any more, and to the handler
    void tellRequestEnd();

    Document* doc;
    UndoRedoHandler* undoRedo;
    DocumentSaver* saver;
    Autosave* autosave;
    FileDialogs* dialogs;
    Host host;

    std::shared_ptr<Request> pending;
    bool stopped = false;
    std::function<void()> onRequestEnd;
    xoj::util::GSourceURef retry;  ///< Of goOnWhenUserIsReady()

    xoj::util::AliveFlag aliveFlag;
};
