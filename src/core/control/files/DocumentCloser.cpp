#include "DocumentCloser.h"

#include <string>   // for string
#include <utility>  // for move, exchange

#include "model/Document.h"        // for Document
#include "model/DocumentWrite.h"   // for DocumentWrite
#include "undo/UndoRedoHandler.h"  // for UndoRedoHandler
#include "util/i18n.h"             // for _

#include "Autosave.h"       // for Autosave
#include "DocumentSaver.h"  // for DocumentSaver
#include "FileDialogs.h"    // for FileDialogs
#include "filesystem.h"     // for path

DocumentCloser::DocumentCloser(Document& doc, UndoRedoHandler& undoRedo, DocumentSaver& saver, Autosave& autosave,
                               FileDialogs& dialogs, Host host):
        doc(&doc), undoRedo(&undoRedo), saver(&saver), autosave(&autosave), dialogs(&dialogs), host(std::move(host)) {}

void DocumentCloser::runWaitingCloses() {
    if (!this->waiting.empty()) {
        // Later, so that the job that just ended is done with the window first
        aliveFlag.post([waiting = std::exchange(this->waiting, {})]() {
            for (const auto& w: waiting) {
                w.run();
            }
        });
    }
}

void DocumentCloser::cancelWaitingCloses() {
    for (auto& w: std::exchange(this->waiting, {})) {
        if (w.cancel) {
            w.cancel();
        } else {
            this->waiting.emplace_back(std::move(w));
        }
    }
}

void DocumentCloser::askWhileBlocked() {
    if (host.askWhileBlocked) {
        host.askWhileBlocked();
    }
}

void DocumentCloser::runWhenFree(std::function<void(bool)> callback) {
    if (host.isBlocked()) {
        withdrawQuestion();  // No second question over the first
        this->waiting.push_back({[this, callback] { runWhenFree(callback); }, [callback] { callback(false); }});
        askWhileBlocked();
        return;
    }
    callback(true);
}

void DocumentCloser::close(std::function<void(bool)> callback, const bool allowDestroy, const bool allowCancel,
                           const bool forceClose) {
    if (!withdrawQuestion()) {
        callback(false);
        return;
    }

    if (host.isBlocked()) {
        // A job is reading the document: closing it now would truncate the job's file, or crash
        this->waiting.push_back({[this, callback, allowDestroy, allowCancel, forceClose] {
                                     close(callback, allowDestroy, allowCancel, forceClose);
                                 },
                                 allowCancel ? std::function<void()>([callback] { callback(false); }) : nullptr});
        askWhileBlocked();
        return;
    }

    host.endEditing();

    host.leaveDocument();

    this->autosave->setRestoredWorkDiscarded(false);

    bool safeToClose = forceClose || !undoRedo->isChanged();
    if (!safeToClose) {
        fs::path path = doc->getFilepath();
        const bool fileRemoved = !path.empty() && !fs::exists(path);
        const auto message = fileRemoved ? _("Document file was removed.") : _("This document is not saved yet.");
        const bool saveAs = fileRemoved || path.empty();
        const auto saveLabel = saveAs ? _("Save As...") : _("Save");

        enum { SAVE = 1, DISCARD, CANCEL };
        std::vector<XojMsgBox::Button> buttons = {{saveLabel, SAVE}, {_("Discard"), DISCARD}};
        if (allowCancel) {
            buttons.emplace_back(_("Cancel"), CANCEL);
        }
        const auto asked = std::make_shared<Question>(Question{callback, [] {}, allowCancel});
        this->question = asked;
        asked->close = dialogs->askUntilClosed(
                message, std::string(), std::move(buttons),
                aliveFlag.bind([self = this, saveAs, allowDestroy, allowCancel, asked, contentId = doc->getContentId(),
                                callback = std::move(callback)](int response) {
                    if (self->question != asked) {
                        return;  // Withdrawn
                    }
                    self->question.reset();
                    if ((response == SAVE || response == DISCARD) &&
                        (self->host.isBlocked() || self->doc->getContentId() != contentId)) {
                        // A job has started since and reads the document, or the answer was about a document which is
                        // gone: the one which is open then has a right to a question of its own
                        self->close(callback, allowDestroy, allowCancel);
                        return;
                    }
                    auto execAfter = [allowDestroy, self, cb = callback](bool saved) {
                        if (saved && allowDestroy) {
                            self->closeDocument();
                        }
                        cb(saved);
                    };
                    if (response == SAVE) {
                        auto afterSave = [self, allowDestroy, allowCancel, contentId, cb = callback,
                                          execAfter = std::move(execAfter)](bool saved) {
                            // The canvas is not blocked while the file is written: finish what was
                            // started meanwhile
                            self->host.endEditing();
                            if (saved && (self->undoRedo->isChanged() || self->doc->getContentId() != contentId)) {
                                // Closing now would lose what was drawn or undone meanwhile, so ask
                                // again
                                self->close(cb, allowDestroy, allowCancel);
                                return;
                            }
                            execAfter(saved);
                        };
                        if (saveAs) {
                            self->saver->saveAs(std::move(afterSave));
                        } else {
                            self->saver->save(std::move(afterSave));
                        }
                        return;
                    }
                    bool safeToClose = response == DISCARD;
                    self->autosave->setRestoredWorkDiscarded(safeToClose);
                    execAfter(safeToClose);
                }),
                SAVE);
    } else {
        if (allowDestroy) {
            this->closeDocument();
        }
        callback(true);
    }
}

auto DocumentCloser::withdrawQuestion() -> bool {
    if (this->question && !this->question->allowCancel) {
        return false;
    }
    if (const auto asked = std::exchange(this->question, nullptr)) {
        aliveFlag.post([callback = asked->callback] { callback(false); });
        asked->close();
    }
    return true;
}

void DocumentCloser::closeDocument() {
    host.beforeClear();

    this->autosave->documentClosed();

    this->undoRedo->clearContents();

    // FIXME: there could potentially be a data race if a job requires the old document but runs after it is closed
    this->doc->clear(DocumentWrite(*this->doc));

    host.afterClear();
}
