#include "DocumentCloser.h"

#include <cstdint>  // for uint64_t
#include <string>   // for string
#include <utility>  // for move, exchange
#include <vector>   // for vector

#include <glib.h>  // for g_timeout_add_full

#include "model/Document.h"        // for Document
#include "model/DocumentWrite.h"   // for DocumentWrite
#include "undo/UndoRedoHandler.h"  // for UndoRedoHandler
#include "util/i18n.h"             // for _

#include "Autosave.h"       // for Autosave
#include "DocumentSaver.h"  // for DocumentSaver
#include "FileDialogs.h"    // for FileDialogs
#include "filesystem.h"     // for path

namespace {
enum Answer { SAVE = 1, DISCARD, CANCEL };
}

struct DocumentCloser::Request {
    std::function<void(bool)> callback;
    const void* owner = nullptr;
    bool isClose = true;  ///< Else it is done once the document is free
    bool allowDestroy = false;
    bool allowCancel = true;
    bool forceClose = false;

    bool isWaiting = false;  ///< For a job, or for its turn in the main loop after one. Else it asks or saves
    uint64_t contentId = 0;  ///< Of the document which the question is about
    bool savesAs = false;    ///< What "Save" means for that document
    std::function<void()> closeQuestion;  ///< While it asks
};

DocumentCloser::DocumentCloser(Document& doc, UndoRedoHandler& undoRedo, DocumentSaver& saver, Autosave& autosave,
                               FileDialogs& dialogs, Host host):
        doc(&doc), undoRedo(&undoRedo), saver(&saver), autosave(&autosave), dialogs(&dialogs), host(std::move(host)) {}

DocumentCloser::~DocumentCloser() = default;

void DocumentCloser::close(std::function<void(bool)> callback, const bool allowDestroy, const bool allowCancel,
                           const bool forceClose, const void* owner) {
    begin(std::make_shared<Request>(Request{.callback = std::move(callback),
                                            .owner = owner,
                                            .allowDestroy = allowDestroy,
                                            .allowCancel = allowCancel,
                                            .forceClose = forceClose}));
}

void DocumentCloser::runWhenFree(std::function<void(bool)> callback, const void* owner) {
    begin(std::make_shared<Request>(Request{.callback = std::move(callback), .owner = owner, .isClose = false}));
}

void DocumentCloser::begin(std::shared_ptr<Request> request) {
    if (!supersede()) {
        request->callback(false);
        return;
    }
    this->pending = request;
    goOn(request);
}

auto DocumentCloser::supersede() -> bool {
    if (this->stopped || (this->pending && !this->pending->allowCancel)) {
        return false;
    }
    drop();
    return true;
}

void DocumentCloser::withdraw(const void* owner) {
    if (hasRequestOf(owner)) {
        drop();
    }
}

void DocumentCloser::stop() {
    this->stopped = true;
    drop();
}

void DocumentCloser::drop() {
    const auto dropped = std::exchange(this->pending, nullptr);
    if (!dropped) {
        return;
    }
    aliveFlag.post([dropped] { dropped->callback(false); });
    tellRequestEnd();
    if (const auto close = std::exchange(dropped->closeQuestion, nullptr)) {
        close();
    }
}

auto DocumentCloser::isWaiting() const -> bool { return this->pending && this->pending->isWaiting; }

auto DocumentCloser::hasRequestOf(const void* owner) const -> bool {
    return this->pending && this->pending->owner == owner;
}

auto DocumentCloser::mayCancel() const -> bool { return this->pending && this->pending->allowCancel; }

void DocumentCloser::remind() {
    if (isWaiting() && host.askWhileBlocked) {
        host.askWhileBlocked(this->pending->allowCancel);
    }
}

void DocumentCloser::runWaitingCloses() {
    if (isWaiting()) {
        // Later, as in goOnLater()
        aliveFlag.post([this, request = this->pending] { goOnWhenUserIsReady(request); });
    }
}

void DocumentCloser::goOnWhenUserIsReady(const std::shared_ptr<Request>& request) {
    if (this->pending != request || !request->isWaiting) {
        return;
    }
    // What may not be cancelled does not wait: the system ends the program
    if (!request->allowCancel || request->forceClose || !host.isUserBusy || !host.isUserBusy()) {
        goOn(request);
        return;
    }
    constexpr unsigned RETRY_MS = 100;
    retry = g_timeout_add_full(
            G_PRIORITY_DEFAULT, RETRY_MS,
            +[](gpointer data) -> gboolean {
                auto* self = static_cast<DocumentCloser*>(data);
                self->retry.consume();
                if (self->pending) {
                    self->goOnWhenUserIsReady(self->pending);
                }
                return G_SOURCE_REMOVE;
            },
            this, nullptr);
}

void DocumentCloser::goOnLater(const std::shared_ptr<Request>& request) {
    request->isWaiting = true;  // Until then a failed job calls it off
    // Later, so that the job that just ended is done with the window first, and has let the document go
    aliveFlag.post([this, request] {
        if (request->isWaiting) {
            goOn(request);
        }
    });
}

void DocumentCloser::cancelWaitingCloses() {
    if (isWaiting() && this->pending->allowCancel) {
        end(this->pending, false);
    }
}

void DocumentCloser::goOn(const std::shared_ptr<Request>& request) {
    if (this->pending != request) {
        return;
    }
    if (host.isBlocked()) {
        // A job is reading the document: closing it now would truncate the job's file, or crash
        request->isWaiting = true;
        remind();
        return;
    }
    request->isWaiting = false;
    if (!request->isClose) {
        end(request, true);
        return;
    }

    host.endEditing();

    host.leaveDocument();

    this->autosave->setRestoredWorkDiscarded(false);

    if (!request->forceClose && undoRedo->isChanged()) {
        ask(request);
    } else {
        end(request, true);
    }
}

void DocumentCloser::ask(const std::shared_ptr<Request>& request) {
    const fs::path path = doc->getFilepath();
    const bool fileRemoved = !path.empty() && !fs::exists(path);
    const auto message = fileRemoved ? _("Document file was removed.") : _("This document is not saved yet.");
    request->contentId = doc->getContentId();
    request->savesAs = fileRemoved || path.empty();

    std::vector<XojMsgBox::Button> buttons = {{request->savesAs ? _("Save As...") : _("Save"), SAVE},
                                              {_("Discard"), DISCARD}};
    if (request->allowCancel) {
        buttons.emplace_back(_("Cancel"), CANCEL);
    }
    request->closeQuestion = dialogs->askUntilClosed(
            message, std::string(), buttons,
            aliveFlag.bind([this, request](int response) { answered(request, response); }), SAVE);
}

void DocumentCloser::answered(const std::shared_ptr<Request>& request, int response) {
    if (this->pending != request) {
        return;
    }
    request->closeQuestion = nullptr;
    if (response != SAVE && response != DISCARD) {
        end(request, false);
        return;
    }
    if (host.isBlocked() || this->doc->getContentId() != request->contentId) {
        // A job has started since and reads the document, or the answer was about a document which is gone: the one
        // which is open then has a right to a question of its own
        goOn(request);
        return;
    }
    if (response == DISCARD) {
        this->autosave->setRestoredWorkDiscarded(true);
        end(request, true);
        return;
    }
    auto afterSave = aliveFlag.bind([this, request](bool ok) { saved(request, ok); });
    if (request->savesAs) {
        this->saver->saveAs(std::move(afterSave));
    } else {
        this->saver->save(std::move(afterSave));
    }
}

void DocumentCloser::saved(const std::shared_ptr<Request>& request, bool ok) {
    if (this->pending != request) {
        return;
    }
    if (!ok) {
        end(request, false);
        return;
    }
    // The job which has saved lets go after this: that is nothing to ask the user about. Closing at once would also
    // lose what was drawn or undone meanwhile: goOn() asks again then
    goOnLater(request);
}

void DocumentCloser::end(const std::shared_ptr<Request>& request, bool ok) {
    // By value: `request` may be the member
    const auto ended = request;
    this->pending.reset();
    if (ok && ended->isClose && ended->allowDestroy) {
        closeDocument();
    }
    tellRequestEnd();
    ended->callback(ok);  // Last: this may be gone afterwards
}

void DocumentCloser::tellRequestEnd() {
    aliveFlag.post([this] {
        if (!isWaiting() && host.nobodyWaits) {
            host.nobodyWaits();
        }
        if (onRequestEnd) {
            onRequestEnd();
        }
    });
}

void DocumentCloser::closeDocument() {
    host.beforeClear();

    this->autosave->documentClosed();

    this->undoRedo->clearContents();

    // FIXME: there could potentially be a data race if a job requires the old document but runs after it is closed
    this->doc->clear(DocumentWrite(*this->doc));

    host.afterClear();
}
