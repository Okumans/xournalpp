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

DocumentOpener::DocumentOpener(ImportFormatRegistry& formats, std::shared_ptr<xoj::importing::NotebookImport> notebooks,
                               DocumentCloser& closer, DocumentReplacer& replacer, FileDialogs& dialogs, Host host):
        formats(&formats),
        notebooks(std::move(notebooks)),
        closer(&closer),
        replacer(&replacer),
        dialogs(&dialogs),
        host(std::move(host)) {
    formats.setRemovalHandler(aliveFlag.bind([this](const ImportFormat& format) {
        if (this->current && this->current->readNumber != 0 && this->current->reader.get() == &format) {
            // The registry cancels it after this: what it answers then is too late
            this->current->readNumber = 0;
            cancelImport();
        }
    }));
    closer.setRequestEndHandler(aliveFlag.bind([this] { runIfIdle(); }));
}

DocumentOpener::~DocumentOpener() {
    // Nobody hears of it any more
    if (const auto last = std::exchange(this->current, nullptr)) {
        stop(*last);
    }
}

void DocumentOpener::replaceByNewDocument() {
    this->replacer->replaceDocument(this->replacer->createNewDocument({}), -1);
}

void DocumentOpener::newFile() {
    if (!cancelImport()) {
        return;
    }
    this->closer->close(aliveFlag.bind([this](bool closed) {
        if (closed) {
            replaceByNewDocument();
        }
    }),
                        true);
}

/// For those who only ask whether it is open
static auto tellWhetherOpened(std::function<void(bool)> callback) -> std::function<void(DocumentOpener::Outcome)> {
    return [callback = std::move(callback)](DocumentOpener::Outcome outcome) {
        callback(outcome == DocumentOpener::Outcome::OPENED);
    };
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
        if (path.empty()) {
            this->dialogs->showError(
                    _("This file is not on this computer. Copy it to a folder here, and open the copy."));
            return;
        }
        begin(std::make_shared<Opening>(Opening{.file = std::move(path)}));
    }));
}

void DocumentOpener::askToAnnotatePdf() {
    this->dialogs->choosePdf(aliveFlag.bind([this](fs::path path, bool) {
        if (!path.empty()) {
            begin(std::make_shared<Opening>(Opening{.file = std::move(path),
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
    begin(std::make_shared<Opening>(Opening{.file = std::move(filepath),
                                            .callback = tellWhetherOpened(std::move(callback)),
                                            .scrollToPage = scrollToPage,
                                            .forceClose = forceOpen}));
}

void DocumentOpener::openFileWithoutSavingTheCurrentDocument(fs::path filepath, bool attachToDocument, int scrollToPage,
                                                             std::function<void(bool)> callback) {
    if (filepath.empty()) {
        if (!cancelImport()) {
            callback(false);
            return;
        }
        this->closer->runWhenFree(aliveFlag.bind([this, callback = std::move(callback)](bool isFree) {
            if (isFree) {
                host.opening({});
                replaceByNewDocument();
            }
            callback(isFree);
        }));
        return;
    }
    begin(std::make_shared<Opening>(Opening{.file = std::move(filepath),
                                            .callback = tellWhetherOpened(std::move(callback)),
                                            .scrollToPage = scrollToPage,
                                            .inPlaceOfItsNotebook = attachToDocument,
                                            .askAboutChanges = false}));
}

void DocumentOpener::openRestoredWork(fs::path filepath, fs::path document, std::function<void(Outcome)> callback) {
    const auto opening = std::make_shared<Opening>(Opening{.file = std::move(filepath),
                                                           .callback = std::move(callback),
                                                           .askAboutChanges = false,
                                                           .format = this->notebooks,
                                                           .restoredDocument = std::move(document)});
    if (overtake(opening)) {
        whenFree(opening, [this, opening] { read(opening); });
    }
}

auto DocumentOpener::overtake(const std::shared_ptr<Opening>& opening) -> bool {
    const auto alive = aliveFlag.token();
    if (const auto last = std::exchange(this->current, opening)) {
        drop(*last);
    }
    return alive && this->current == opening;  // Who heard of the end of the last one may have opened something else
}

void DocumentOpener::stop(Opening& opening) {
    // First, so that whatever the format answers now is too late
    if (std::exchange(opening.readNumber, 0) != 0) {
        opening.reader->cancel();
    }
    if (const auto close = std::exchange(opening.closeQuestion, nullptr)) {
        close();
    }
}

void DocumentOpener::drop(Opening& opening) {
    const auto alive = aliveFlag.token();
    stop(opening);
    if (!alive) {
        return;  // Ended by the format
    }
    this->closer->withdraw(&opening);
    aliveFlag.post([this] { runIfIdle(); });
    if (const auto callback = std::exchange(opening.callback, nullptr)) {
        callback(Outcome::CANCELLED);
    }
}

void DocumentOpener::begin(const std::shared_ptr<Opening>& opening) {
    if (overtake(opening)) {
        openWhenFree(opening);
    }
}

void DocumentOpener::whenFree(const std::shared_ptr<Opening>& opening, std::function<void()> next) {
    this->closer->runWhenFree(aliveFlag.bind([this, opening, next = std::move(next)](bool isFree) {
        if (this->current != opening) {
            return;  // Dropped, and told so
        }
        if (isFree) {
            next();
        } else {
            finish(opening, Outcome::CANCELLED);
        }
    }),
                              opening.get());
    // If it waits: whatever was answered or asked for before, the document may change meanwhile
    opening->askAboutChanges = true;
    opening->forceClose = false;
}

void DocumentOpener::openWhenFree(const std::shared_ptr<Opening>& opening) {
    // A job may be writing the very file which is to be read
    whenFree(opening, [this, opening] { open(opening); });
}

void DocumentOpener::open(const std::shared_ptr<Opening>& opening) {
    host.opening(opening->file);

    if (std::error_code err; !fs::exists(opening->file, err)) {
        std::string message = err ? FS(_F("Failed to determine if path exists \"{1}\": {2}") %
                                       Util::toDisplayName(opening->file) % err.message()) :
                                    FS(_F("That file does not exist:\n\"{1}\"") % Util::toDisplayName(opening->file));
        dialogs->showError(message);
        finish(opening, Outcome::FAILED);
        return;
    }

    if (opening->format && this->formats->find(opening->format->getId()) != opening->format) {
        opening->format.reset();  // Its plugin was switched off since
    }
    if (!opening->format) {
        auto found = this->formats->findFor(opening->file);
        if (found.empty() && !hasUnknownExtension(opening->file)) {
            found.push_back(this->notebooks);  // No extension to go by, or a notebook under another one
        }
        if (found.empty()) {
            showUnknownExtension(opening->file);
            finish(opening, Outcome::FAILED);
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
    opening->closeQuestion = dialogs->askUntilClosed(
            FS(_F("Open {1} with") % Util::toDisplayName(opening->file.filename())), {}, buttons,
            aliveFlag.bind([this, opening, ids = std::move(ids)](int response) {
                if (this->current != opening) {
                    return;
                }
                opening->closeQuestion = nullptr;
                // Found again: its plugin may be switched off by now
                if (response < 1 || static_cast<size_t>(response) > ids.size() ||
                    !(opening->format = this->formats->find(ids[static_cast<size_t>(response) - 1]))) {
                    finish(opening, Outcome::CANCELLED);
                    return;
                }
                openWhenFree(opening);
            }),
            1);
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
    opening->read = getFileToRead(*opening);
    opening->reader = opening->read == opening->file ? opening->format : this->notebooks;

    const auto number = opening->readNumber = ++this->lastReadNumber;
    const auto alive = aliveFlag.token();
    opening->stamp = Stamp::of(opening->read);  // Before: what is written while it is read counts as a change
    host.setBusy(true);
    try {
        ImportDone done = alive.bind(
                [this, opening, number](ImportResult result) { finishReading(opening, number, std::move(result)); });
        if (opening->restoredDocument) {
            this->notebooks->startRestoring(opening->read, *opening->restoredDocument, std::move(done));
        } else {
            opening->reader->start(opening->read, std::move(done));
        }
    } catch (const std::exception& e) {
        if (alive) {
            finishReading(opening, number, ImportFailure{e.what()});
        }
    }
    if (!alive) {
        return;  // Ended by one who heard of the opening
    }
    host.setBusy(false);

    if (opening->readNumber == number) {
        showWhileWaiting(*opening);
    }
}

void DocumentOpener::showWhileWaiting(Opening& opening) {
    if (!this->replacer->hasDocument()) {
        // At the start of the program, which waits for the callback: it has to work meanwhile, also to save
        replaceByNewDocument();
        if (const auto callback = std::exchange(opening.callback, nullptr)) {
            callback(Outcome::CANCELLED);
        }
    }
    // The user may draw meanwhile: whatever was answered or asked for before does not count for that
    opening.askAboutChanges = true;
    opening.forceClose = false;
}

void DocumentOpener::finishReading(const std::shared_ptr<Opening>& opening, uint64_t number, ImportResult result) {
    if (opening->readNumber != number) {
        return;  // It was cancelled, or has failed already
    }
    opening->readNumber = 0;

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
        finish(opening, Outcome::FAILED);
        return;
    }
    finish(opening, Outcome::CANCELLED);
}

void DocumentOpener::closeAndReplace(const std::shared_ptr<Opening>& opening, ImportedNotebook notebook) {
    // Shared: a std::function has to be copyable
    auto next = std::make_shared<ImportedNotebook>(std::move(notebook));
    auto hasWaited = std::make_shared<bool>(false);
    auto afterClosed = aliveFlag.bind([this, opening, next, hasWaited](bool closed) {
        if (this->current != opening) {
            return;
        }
        if (!closed) {
            finish(opening, Outcome::CANCELLED);
        } else if (*hasWaited && isOutdated(*opening)) {
            opening->askAboutChanges = false;  // That was answered just now
            openWhenFree(opening);
        } else {
            replace(opening, std::move(*next));
        }
    });
    this->closer->close(std::move(afterClosed), false, true, opening->forceClose, opening.get());
    *hasWaited = true;
}

auto DocumentOpener::Stamp::of(const fs::path& file) -> std::optional<Stamp> {
    std::error_code ec;
    const auto time = fs::last_write_time(file, ec);
    const auto size = ec ? 0 : fs::file_size(file, ec);
    return ec ? std::nullopt : std::optional(Stamp{time, size});
}

auto DocumentOpener::isOutdated(const Opening& opening) const -> bool {
    return !opening.stamp || opening.stamp != Stamp::of(opening.read) || getFileToRead(opening) != opening.read;
}

void DocumentOpener::replace(const std::shared_ptr<Opening>& opening, ImportedNotebook notebook) {
    // What was made from a file has pages of its own, which the page asked for does not mean
    const int page = notebook.document->getMadeFrom().empty() ? opening->scrollToPage : -1;
    this->replacer->replaceDocument(std::move(notebook.document), page);
    this->current.reset();  // It is open. Whoever hears of that may open the next one, or end the program
    const auto alive = aliveFlag.token();
    if (notebook.opened) {
        notebook.opened();
    }
    if (!alive) {
        return;
    }
    if (!this->current && opening->reader == this->notebooks && !opening->restoredDocument) {
        host.opened(opening->read);
    }
    finish(opening, Outcome::OPENED);
}

void DocumentOpener::finish(const std::shared_ptr<Opening>& opening, Outcome outcome) {
    if (this->current == opening) {
        this->current.reset();
    }
    // Only at the start of the program there is no document: never stay in that state
    if (outcome != Outcome::OPENED && !this->closer->isStopped() && !this->replacer->hasDocument()) {
        replaceByNewDocument();
    }
    aliveFlag.post([this] { runIfIdle(); });
    if (const auto callback = std::exchange(opening->callback, nullptr)) {
        callback(outcome);
    }
}

auto DocumentOpener::isIdle() const -> bool { return !this->current && !this->closer->hasRequest(); }

void DocumentOpener::runWhenIdle(std::function<void()> fn) {
    if (this->closer->isStopped()) {
        return;
    }
    if (isIdle()) {
        fn();
    } else {
        this->waitingForIdle.push_back(std::move(fn));
    }
}

void DocumentOpener::runIfIdle() {
    if (!isIdle()) {
        return;
    }
    const auto alive = aliveFlag.token();
    for (const auto& fn: std::exchange(this->waitingForIdle, {})) {
        if (!alive) {
            return;
        }
        runWhenIdle(fn);  // The one before may have begun something, or ended the program
    }
}

auto DocumentOpener::cancelImport() -> bool {
    const auto last = std::exchange(this->current, nullptr);
    if (!last) {
        return true;
    }
    const auto alive = aliveFlag.token();
    drop(*last);
    return alive && isIdle();
}

auto DocumentOpener::getImportedFile() const -> fs::path {
    return this->current && this->current->readNumber != 0 ? this->current->file : fs::path{};
}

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
