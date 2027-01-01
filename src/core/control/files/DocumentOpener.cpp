#include "DocumentOpener.h"

#include <algorithm>     // for none_of
#include <exception>     // for exception
#include <string>        // for string
#include <system_error>  // for error_code
#include <utility>       // for move, exchange
#include <variant>       // for get_if
#include <vector>        // for vector

#include "control/importformat/ImportFormatRegistry.h"  // for ImportFormatRegistry
#include "control/importformat/NotebookImport.h"        // for NotebookImport
#include "control/importformat/PdfImport.h"             // for PdfImport
#include "control/settings/PageTemplateSettings.h"      // for PageTemplateSettings
#include "control/xojfile/LoadHandler.h"                // for LoadHandler
#include "model/Document.h"                             // for Document
#include "util/FileFingerprint.h"                       // for FileFingerprint
#include "util/PathUtil.h"                              // for toDisplayName, getCacheSubfolder
#include "util/StringUtils.h"                           // for char_cast
#include "util/XojMsgBox.h"                             // for XojMsgBox::Button
#include "util/i18n.h"                                  // for _, FS, _F

#include "DocumentCloser.h"    // for DocumentCloser
#include "DocumentReplacer.h"  // for DocumentReplacer
#include "FileDialogs.h"       // for FileDialogs

using xoj::importing::ImportCancelled;
using xoj::importing::ImportDone;
using xoj::importing::ImportedNotebook;
using xoj::importing::ImportFailure;
using xoj::importing::ImportFormat;
using xoj::importing::ImportFormatRegistry;
using xoj::importing::ImportResult;

DocumentOpener::DocumentOpener(const ImportFormatRegistry& formats,
                               std::shared_ptr<xoj::importing::NotebookImport> notebooks, DocumentCloser& closer,
                               DocumentReplacer& replacer, FileDialogs& dialogs, Host host):
        formats(&formats),
        notebooks(std::move(notebooks)),
        closer(&closer),
        replacer(&replacer),
        dialogs(&dialogs),
        host(std::move(host)) {}

DocumentOpener::~DocumentOpener() {
    // Nobody hears of it any more
    if (const auto last = std::exchange(this->reading, nullptr)) {
        last->reader->cancel();
    }
}

void DocumentOpener::replaceByNewDocument() {
    this->replacer->replaceDocument(this->replacer->createNewDocument({}), -1);
}

void DocumentOpener::newFile() {
    cancelImport();
    this->closer->close(
            [self = this](bool closed) {
                if (closed) {
                    self->replaceByNewDocument();
                }
            },
            true);
}

/**
 * Check if this is an autosave file, return false in this case and display a user instruction
 */
static auto shouldFileOpen(fs::path const& filepath, FileDialogs& dialogs) -> bool {
    auto basePath = Util::getCacheSubfolder("");
    auto isChild = Util::isChildOrEquivalent(filepath, basePath);
    if (isChild) {
        std::string msg = FS(_F("Do not open Autosave files. They may will be overwritten!\n"
                                "Copy the files to another folder.\n"
                                "Files from Folder {1} cannot be opened.") %
                             basePath.u8string());
        dialogs.showError(msg);
    }
    return !isChild;
}

void DocumentOpener::askToOpenFile() {
    this->dialogs->chooseFileToOpen(this->formats->getFileTypes(), aliveFlag.bind([this](fs::path path) {
        g_message("%s", (_F("file: {1}") % path.string()).c_str());
        openWhenFree(std::make_shared<Opening>(Opening{.file = std::move(path), .callback = [](bool) {}}));
    }));
}

void DocumentOpener::askToAnnotatePdf() {
    this->dialogs->choosePdf(aliveFlag.bind([this](fs::path path, bool) {
        if (!path.empty()) {
            openWhenFree(
                    std::make_shared<Opening>(Opening{.file = std::move(path),
                                                      .callback = [](bool) {},
                                                      .inPlaceOfItsNotebook = true,
                                                      .format = this->formats->find(xoj::importing::PdfImport::ID)}));
        }
    }));
}

void DocumentOpener::openFile(fs::path filepath, std::function<void(bool)> callback, int scrollToPage, bool forceOpen) {
    if (filepath.empty() || (!forceOpen && !shouldFileOpen(filepath, *dialogs))) {
        callback(false);
        return;
    }
    openWhenFree(std::make_shared<Opening>(Opening{.file = std::move(filepath),
                                                   .callback = std::move(callback),
                                                   .scrollToPage = scrollToPage,
                                                   .forceClose = forceOpen}));
}

void DocumentOpener::openFileWithoutSavingTheCurrentDocument(fs::path filepath, bool attachToDocument, int scrollToPage,
                                                             std::function<void(bool)> callback) {
    if (filepath.empty()) {
        cancelImport();
        host.opening(filepath);
        replaceByNewDocument();
        callback(true);
        return;
    }
    open(std::make_shared<Opening>(Opening{.file = std::move(filepath),
                                           .callback = std::move(callback),
                                           .scrollToPage = scrollToPage,
                                           .inPlaceOfItsNotebook = attachToDocument,
                                           .askAboutChanges = false}));
}

void DocumentOpener::openRestoredWork(fs::path filepath, fs::path document, std::function<void(bool)> callback) {
    cancelImport();
    read(std::make_shared<Opening>(Opening{.file = filepath,
                                           .callback = std::move(callback),
                                           .askAboutChanges = false,
                                           .format = this->notebooks,
                                           .reader = this->notebooks,
                                           .read = filepath,
                                           .restoredDocument = std::move(document)}));
}

void DocumentOpener::openWhenFree(std::shared_ptr<Opening> opening) {
    // A job may be writing the very file which is to be read
    this->closer->runWhenFree([this, opening](bool isFree) {
        if (isFree) {
            open(opening);
        } else {
            opening->callback(false);
        }
    });
}

void DocumentOpener::open(const std::shared_ptr<Opening>& opening) {
    cancelImport();
    host.opening(opening->file);

    if (std::error_code err; !fs::exists(opening->file, err)) {
        std::string message = err ? FS(_F("Failed to determine if path exists \"{1}\": {2}") %
                                       Util::toDisplayName(opening->file) % err.message()) :
                                    FS(_F("That file does not exist:\n\"{1}\"") % Util::toDisplayName(opening->file));
        dialogs->showError(message);
        finish(opening, false);
        return;
    }

    if (!opening->format) {
        auto found = this->formats->findFor(opening->file);
        if (found.empty() && !hasUnknownExtension(opening->file)) {
            found.push_back(this->notebooks);  // No extension to go by, or a notebook under another one
        }
        if (found.empty()) {
            showUnknownExtension(opening->file);
            finish(opening, false);
            return;
        }
        if (found.size() > 1) {
            askForFormat(opening, std::move(found));
            return;
        }
        opening->format = std::move(found.front());
    }
    read(opening);
}

void DocumentOpener::askForFormat(const std::shared_ptr<Opening>& opening,
                                  std::vector<std::shared_ptr<ImportFormat>> found) {
    // Buttons which stand below each other begin with the last one
    std::vector<XojMsgBox::Button> buttons = {{_("Cancel"), GTK_RESPONSE_CANCEL}};
    for (size_t i = found.size(); i > 0; --i) {
        buttons.emplace_back(this->formats->getLabel(*found[i - 1]), static_cast<int>(i));
    }
    std::vector<std::string> ids;
    for (const auto& format: found) {
        ids.push_back(format->getId());
    }
    dialogs->ask(FS(_F("Open {1} with") % Util::toDisplayName(opening->file.filename())), {}, buttons,
                 aliveFlag.bind([this, opening, ids = std::move(ids)](int response) {
                     // Found again: its plugin may be switched off by now
                     if (response < 1 || static_cast<size_t>(response) > ids.size() ||
                         !(opening->format = this->formats->find(ids[static_cast<size_t>(response) - 1]))) {
                         finish(opening, false);
                         return;
                     }
                     openWhenFree(opening);
                 }));
    showWhileWaiting(*opening);
}

auto DocumentOpener::getFileToRead(const Opening& opening) const -> fs::path {
    if (!opening.inPlaceOfItsNotebook) {
        if (auto notebook = opening.format->findNotebookOf(opening.file)) {
            return std::move(*notebook);
        }
    }
    return opening.file;
}

void DocumentOpener::read(const std::shared_ptr<Opening>& opening) {
    if (!opening->restoredDocument) {
        opening->read = getFileToRead(*opening);
        opening->reader = opening->read == opening->file ? opening->format : this->notebooks;
    }

    this->reading = opening;
    host.setBusy(true);
    try {
        ImportDone done =
                aliveFlag.bind([this, opening](ImportResult result) { finishReading(opening, std::move(result)); });
        if (opening->restoredDocument) {
            this->notebooks->startRestoring(opening->read, *opening->restoredDocument, std::move(done));
        } else {
            opening->reader->start(opening->read, std::move(done));
        }
    } catch (const std::exception& e) {
        finishReading(opening, ImportFailure{e.what()});
    }
    host.setBusy(false);

    if (this->reading == opening) {
        showWhileWaiting(*opening);
    }
}

void DocumentOpener::showWhileWaiting(Opening& opening) {
    if (!this->replacer->hasDocument()) {
        // At the start of the program, which waits for the callback: it has to work meanwhile, also to save
        replaceByNewDocument();
        std::exchange(opening.callback, [](bool) {})(false);
    }
    if (!opening.restoredDocument) {
        opening.askAboutChanges = true;  // The user may draw meanwhile
    }
}

void DocumentOpener::finishReading(const std::shared_ptr<Opening>& opening, ImportResult result) {
    if (this->reading != opening) {
        return;  // It was cancelled, or has failed already
    }
    this->reading.reset();

    if (auto* notebook = std::get_if<ImportedNotebook>(&result)) {
        if (opening->askAboutChanges) {
            closeAndReplace(opening, std::move(*notebook));
        } else {
            replace(opening, std::move(*notebook));
        }
        return;
    }
    if (const auto* failure = std::get_if<ImportFailure>(&result)) {
        showFailure(*opening, *failure);
    }
    finish(opening, false);
}

void DocumentOpener::closeAndReplace(const std::shared_ptr<Opening>& opening, ImportedNotebook notebook) {
    // Shared: a std::function has to be copyable
    auto next = std::make_shared<ImportedNotebook>(std::move(notebook));
    auto hasWaited = std::make_shared<bool>(false);
    this->closer->close(
            [this, opening, next, hasWaited](bool closed) {
                if (!closed) {
                    finish(opening, false);
                } else if (*hasWaited && isOutdated(*opening, *next->document)) {
                    opening->askAboutChanges = false;  // That was answered just now
                    open(opening);
                } else {
                    replace(opening, std::move(*next));
                }
            },
            false, true, opening->forceClose);
    *hasWaited = true;
}

auto DocumentOpener::isOutdated(const Opening& opening, const Document& doc) const -> bool {
    if (getFileToRead(opening) != opening.read) {
        return true;
    }
    const auto fingerprint = doc.getDiskFingerprint();
    return fingerprint && fingerprint->compare(opening.read).match == Util::FileFingerprint::Match::Changed;
}

void DocumentOpener::replace(const std::shared_ptr<Opening>& opening, ImportedNotebook notebook) {
    // What was made from a file has pages of its own, which the page asked for does not mean
    const int page = notebook.document->getMadeFrom().empty() ? opening->scrollToPage : -1;
    this->replacer->replaceDocument(std::move(notebook.document), page);
    if (notebook.opened) {
        notebook.opened();
    }
    if (opening->reader == this->notebooks && !opening->restoredDocument) {
        host.opened(opening->read);
    }
    finish(opening, true);
}

void DocumentOpener::finish(const std::shared_ptr<Opening>& opening, bool opened) {
    // Only at the start of the program there is no document: never stay in that state
    if (!opened && !this->replacer->hasDocument()) {
        replaceByNewDocument();
    }
    opening->callback(opened);
}

void DocumentOpener::cancelImport() {
    if (const auto opening = this->reading) {
        opening->reader->cancel();
        // If the format does not say so itself
        finishReading(opening, ImportCancelled{});
    }
}

auto DocumentOpener::getImportedFile() const -> fs::path { return this->reading ? this->reading->file : fs::path{}; }

/// Under a name which says nothing of it, such as "notes.bak"
static bool isNotebookByItsContent(const fs::path& filepath) {
    std::error_code ec;
    return fs::is_regular_file(filepath, ec) && LoadHandler::isNotebook(filepath);
}

auto DocumentOpener::isOpenedByADrop(const fs::path& filepath) const -> bool {
    const auto found = this->formats->findFor(filepath);
    if (found.empty()) {
        return isNotebookByItsContent(filepath);
    }
    return std::ranges::none_of(found, [](const auto& format) { return format->isPutOnThePageByADrop(); });
}

auto DocumentOpener::hasUnknownExtension(const fs::path& filepath) const -> bool {
    return !ImportFormatRegistry::extensionOf(filepath).empty() && this->formats->findFor(filepath).empty() &&
           !isNotebookByItsContent(filepath);
}

void DocumentOpener::showUnknownExtension(const fs::path& filepath) {
    const std::string heading = FS(_F("Cannot open {1}") % Util::toDisplayName(filepath.filename()));
    const std::string extension = Util::toDisplayName(filepath.extension());
    g_warning("%s: unknown extension", heading.c_str());
    enum { PLUGINS = 1 };
    if (!host.showPlugins) {
        dialogs->ask(
                heading, FS(_F("Xournal++ does not know files which end in \"{1}\".") % extension),
                {{_("Close"), GTK_RESPONSE_CANCEL}}, [](int) {}, GTK_RESPONSE_CANCEL);
        return;
    }
    dialogs->ask(heading,
                 FS(_F("Xournal++ does not know files which end in \"{1}\". A plugin may open them: look whether it is "
                       "switched on.") %
                    extension),
                 {{_("Close"), GTK_RESPONSE_CANCEL}, {_("Plugins…"), PLUGINS}}, aliveFlag.bind([this](int response) {
                     if (response == PLUGINS) {
                         host.showPlugins();
                     }
                 }),
                 PLUGINS);
}

void DocumentOpener::showFailure(const Opening& opening, const ImportFailure& failure) {
    const std::string plugin = opening.reader->getPlugin();
    if (plugin.empty()) {
        if (failure.isMarkup) {
            dialogs->showMarkup(failure.words, GTK_MESSAGE_ERROR);
        } else {
            dialogs->showError(failure.words);
        }
        return;
    }
    // The first line is always ours: one must know who speaks
    dialogs->ask(
            FS(_F("Cannot open {1}") % Util::toDisplayName(opening.file.filename())),
            failure.words + "\n\n" + FS(_F("Read by the plugin \"{1}\"") % plugin), {{_("Close"), GTK_RESPONSE_CANCEL}},
            [](int) {}, GTK_RESPONSE_CANCEL);
}
