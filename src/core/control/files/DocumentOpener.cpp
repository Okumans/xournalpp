#include "DocumentOpener.h"

#include <algorithm>     // for min, max
#include <chrono>        // for duration_cast, seconds
#include <exception>     // for exception
#include <memory>        // for unique_ptr
#include <string>        // for string
#include <system_error>  // for error_code
#include <utility>       // for move
#include <vector>        // for vector

#include "control/settings/PageTemplateSettings.h"  // for PageTemplateSettings
#include "control/settings/Settings.h"              // for Settings
#include "control/xojfile/LoadHandler.h"            // for LoadHandler
#include "model/BackgroundImage.h"                  // for BackgroundImage
#include "model/Document.h"                         // for Document
#include "model/DocumentWrite.h"                    // for DocumentWrite
#include "model/PageType.h"                         // for PageType
#include "model/XojPage.h"                          // for XojPage
#include "util/FileFingerprint.h"                   // for FileFingerprint
#include "util/PathUtil.h"                          // for toDisplayName, clearExtensions
#include "util/StringUtils.h"                       // for char_cast, markup_escape
#include "util/XojMsgBox.h"                         // for XojMsgBox::Button
#include "util/i18n.h"                              // for _, FS, _F
#include "util/raii/CStringWrapper.h"               // for OwnedCString

#include "DocumentCloser.h"      // for DocumentCloser
#include "DocumentReplacer.h"    // for DocumentReplacer
#include "FileDialogs.h"         // for FileDialogs
#include "MissingPdfQuestion.h"  // for MissingPdfQuestion
#include "config.h"              // for FILE_FORMAT_VERSION_WITH_PLUGIN_DATA

DocumentOpener::DocumentOpener(const Settings& settings, DocumentCloser& closer, DocumentReplacer& replacer,
                               MissingPdfQuestion& missingPdfQuestion, FileDialogs& dialogs, Host host):
        settings(&settings),
        closer(&closer),
        replacer(&replacer),
        missingPdfQuestion(&missingPdfQuestion),
        dialogs(&dialogs),
        host(std::move(host)) {}

void DocumentOpener::newFile() {
    this->closer->close(
            [self = this](bool closed) {
                if (closed) {
                    self->replacer->replaceDocument(self->replacer->createNewDocument({}), -1);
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
    /**
     * Question: in case the current file has not been saved yet, do we want:
     *      1. First ask to save it, save it or discard it and then show the FileChooserDialog to open a new file
     *      2. First show the FileChooserDialog, and if a valid file has been selected and successfully opened, ask to
     *         save or discard the current file
     * For now, this implements option 1.
     */
    this->closer->close([self = this](bool closed) {
        if (closed) {
            self->dialogs->chooseFileToOpen(self->aliveFlag.bind([self](fs::path path) {
                g_message("%s", (_F("file: {1}") % path.string()).c_str());
                self->openFileWithoutSavingTheCurrentDocument(std::move(path), false, -1, [](bool) {});
            }));
        }
    });
}

static auto formatErrorMessages(const std::vector<std::string>& errorMessages) -> std::string {
    // Deduplicate identical repeated messages
    std::vector<std::string> deduplicated;

    for (std::size_t i = 0; i < errorMessages.size();) {
        std::size_t j = i + 1;
        while (j < errorMessages.size() && errorMessages[j] == errorMessages[i]) {
            ++j;
        }
        const std::size_t count = j - i;

        deduplicated.emplace_back(StringUtils::markup_escape(errorMessages[i]));
        if (count == 2) {
            deduplicated.emplace_back(deduplicated.back());
        } else if (count > 2) {
            deduplicated.emplace_back(FS(_F("<i>Above error repeated {1} times</i>") % (count - 1)));
        }

        i = j;
    }

    // Remove middle messages if the list is still too long
    constexpr std::size_t MAX_MESSAGE_COUNT = 12;
    if (deduplicated.size() > MAX_MESSAGE_COUNT) {
        constexpr std::size_t BEFORE = MAX_MESSAGE_COUNT / 2;
        constexpr std::size_t AFTER = MAX_MESSAGE_COUNT - BEFORE - 1;  // reserve one line for the overflow indication
        deduplicated[BEFORE] =
                FS(_F("<i>&lt;{1} more lines of error messages&gt;</i>") % (deduplicated.size() - (BEFORE + AFTER)));
        deduplicated.erase(deduplicated.begin() + BEFORE + 1, deduplicated.end() - AFTER);
    }

    if (deduplicated.empty()) {
        return "";
    }

    // Todo(C++23): use std::views::join_with
    std::size_t totalSize = deduplicated.size() - 1;  // for '\n' characters
    for (auto& str: deduplicated) {
        totalSize += str.size();
    }
    std::string result;
    result.reserve(totalSize);
    result.append(deduplicated.front());
    for (auto it = deduplicated.begin() + 1; it != deduplicated.end(); ++it) {
        result.append('\n' + *it);
    }
    return result;
}

/**
 * Copies an emergency save or autosave which did not load cleanly, with the images stored next to it, to the
 * configuration folder.
 * The name comes from the time the file was written, so that offering it again does not copy it again.
 * @return A sentence (Pango markup) for the error message, saying where the copy is
 */
static auto keepRecoveryCopy(const fs::path& file) -> std::string {
    std::error_code ec;
    const auto written = fs::last_write_time(file, ec);
    const auto age = std::chrono::duration_cast<std::chrono::seconds>(fs::file_time_type::clock::now() - written);
    GDateTime* now = g_date_time_new_now_local();
    GDateTime* then = g_date_time_add_seconds(now, ec ? 0.0 : -static_cast<double>(age.count()));
    auto stamp = xoj::util::OwnedCString::assumeOwnership(g_date_time_format(then, "%Y-%m-%d_%H-%M-%S"));
    g_date_time_unref(then);
    g_date_time_unref(now);

    const bool isEmergencySave = file == Util::getConfigFile("emergencysave.xopp");
    const fs::path copy = Util::getConfigFile((isEmergencySave ? "emergencysave-" : "autosave-") +
                                              std::string(stamp.get()) + ".xopp");
    ec.clear();
    if (!fs::exists(copy, ec)) {
        const std::u8string prefix = file.filename().u8string() + u8".";
        for (const auto& entry: fs::directory_iterator(file.parent_path(), ec)) {
            if (const auto name = entry.path().filename().u8string(); name.starts_with(prefix)) {
                std::error_code copyError;
                fs::copy_file(entry.path(), (fs::path(copy) += u8".") += name.substr(prefix.size()), copyError);
            }
        }
        fs::copy_file(file, copy, ec);
    }
    if (ec) {
        g_warning("Could not copy the recovery file: %s", ec.message().c_str());
        return FS(_F("Could not keep a copy of the recovery file. Copy it yourself before saving: {1}") %
                  StringUtils::markup_escape(std::string(char_cast(file.u8string()))));
    }
    return FS(_F("A copy of the recovery file has been kept: {1}") %
              StringUtils::markup_escape(std::string(char_cast(copy.u8string()))));
}

void DocumentOpener::openXoppFile(fs::path filepath, int scrollToPage, std::function<void(bool)> callback,
                                  std::optional<fs::path> restoredDocument) {
    std::unique_ptr<Document> doc{};
    std::optional<MissingPdfData> missingPdf{};
    int fileVersion{};
    std::vector<std::string> errorMessages{};

    try {
        LoadHandler loadHandler(&errorMessages);
        doc = loadHandler.loadDocument(filepath);

        if (!loadHandler.getMissingPdfFilename().empty() || loadHandler.isAttachedPdfMissing()) {
            missingPdf = {loadHandler.isAttachedPdfMissing(), loadHandler.getMissingPdfFilename()};
        }
        fileVersion = loadHandler.getFileVersion();
    } catch (std::exception& e) {
        g_warning("LoadHandler failed to load document: %s", e.what());

        std::string msg = FS(_F("Error opening file \"{1}\".\n\n"
                                "<tt>{2}</tt>\n<b>{3}</b>") %
                             Util::toDisplayName(filepath) % formatErrorMessages(errorMessages) % e.what());
        if (restoredDocument) {
            msg += "\n\n" + keepRecoveryCopy(filepath);
        }
        dialogs->showMarkup(msg, GTK_MESSAGE_ERROR);
        callback(false);
        return;
    }

    auto afterOpen = [self = this, missingPdf = std::move(missingPdf), errorMessages = std::move(errorMessages),
                      doc = std::move(doc), filepath, scrollToPage, restoredDocument]() mutable {
        if (restoredDocument) {
            doc->setFilepath(*restoredDocument);  // Before the window hears of it: the file is the program's own
            doc->setReadFrom({}, false);          // Nothing of the user was read
            if (!restoredDocument->empty()) {
                // WorkRecovery already warned if the document was newer than the autosave; track changes from now on
                doc->setDiskFingerprint(Util::FileFingerprint::read(*restoredDocument));
            }
        }
        self->replacer->replaceDocument(std::move(doc), scrollToPage);

        if (!errorMessages.empty()) {
            std::string msg =
                    FS(_F("There were some errors while loading the file. Some information might have been lost. "
                          "Do not overwrite your old file unless you are sure everything you need was loaded "
                          "correctly.\n\n"
                          "Error messages:\n<tt>{1}</tt>") %
                       formatErrorMessages(errorMessages));
            if (restoredDocument) {
                msg += "\n\n" + keepRecoveryCopy(filepath);
            }
            self->dialogs->showMarkup(msg, GTK_MESSAGE_WARNING);
        }

        if (missingPdf && (missingPdf->wasPdfAttached || !missingPdf->missingFileName.empty())) {
            // give the user a second chance to select a new PDF filepath, or to discard the PDF
            self->missingPdfQuestion->promptMissingPdf(
                    missingPdf.value(), restoredDocument && !restoredDocument->empty() ? *restoredDocument : filepath);
        }

        if (!restoredDocument) {
            self->host.opened(filepath);
        }
    };

    if (fileVersion > FILE_FORMAT_VERSION_WITH_PLUGIN_DATA) {
        enum { YES = 1, NO };
        std::vector<XojMsgBox::Button> buttons = {{_("Yes"), YES}, {_("No"), NO}};
        dialogs->ask(_("File version mismatch"),
                     _("The file being loaded has a file format version newer than the one currently supported by this "
                       "version of Xournal++, so it may not load properly. Open anyways?"),
                     buttons,
                     aliveFlag.bind(
                             [afterOpen = std::move(afterOpen), callback = std::move(callback)](int response) mutable {
                                 if (response == YES) {
                                     afterOpen();
                                     callback(true);
                                 } else {
                                     callback(false);
                                 }
                             }));
    } else {
        afterOpen();
        callback(true);
    }
}

bool DocumentOpener::openPdfFile(fs::path filepath, bool attachToDocument, int scrollToPage) {
    (void)attachToDocument;
    host.setBusy(true);
    auto doc = replacer->createEmptyDocument();
    // Pure-embed policy: PDFs opened into Xournal++ are always embedded in the .xopp container.
    bool success = doc->readPdf(filepath, /*initPages=*/true, true);
    if (success) {
        this->replacer->replaceDocument(std::move(doc), scrollToPage);
    } else {
        std::string msg =
                FS(_F("Error reading PDF file \"{1}\"\n{2}") % Util::toDisplayName(filepath) % doc->getLastErrorMsg());
        dialogs->showError(msg);
    }
    host.setBusy(false);
    return success;
}

bool DocumentOpener::openPngFile(fs::path filepath, bool attachToDocument, int scrollToPage) {
    host.setBusy(true);

    // Before anything is replaced: the file may be damaged
    BackgroundImage img;
    GError* error = nullptr;
    img.loadFile(filepath, &error);
    if (error) {
        std::string msg = FS(_F("Error reading PNG file \"{1}\"") % Util::toDisplayName(filepath));
        dialogs->showError(msg);
        g_error_free(error);
        host.setBusy(false);
        return false;
    }

    // The picture is the background of a new document. It is only read: the document has no file yet
    auto newDoc = replacer->createNewDocument({});
    newDoc->setMadeFrom(std::move(filepath));
    PageRef page = newDoc->getPage(0);
    const auto write = DocumentWrite::unshared(*newDoc);
    // Apply correct page size
    if (GdkPixbuf* pixbuf = img.getPixbuf()) {
        page->setSize(write, gdk_pixbuf_get_width(pixbuf), gdk_pixbuf_get_height(pixbuf));
    } else {
        g_warning("PageBackgroundChangeController::setPageImageBackground(): Page with image background but nullptr "
                  "pixbuf");
    }
    page->setBackgroundImage(write, std::move(img));
    page->setBackgroundType(write, PageType(PageType::IMAGE));

    this->replacer->replaceDocument(std::move(newDoc), -1);
    host.setBusy(false);
    return true;
}

bool DocumentOpener::openXoptFile(fs::path filepath) {
    auto pageTemplate = Util::readString(filepath);
    if (!pageTemplate) {
        // Unable to read the template from the file
        // Error message has already been displayed
        return false;
    }

    PageTemplateSettings model;
    if (!model.parse(*pageTemplate)) {
        const auto msg = FS(_F("Error reading template file \"{1}\"") % Util::toDisplayName(filepath));
        dialogs->showError(msg);
        return false;
    }

    auto newDoc = replacer->createNewDocument(model);
    newDoc->setMadeFrom(std::move(filepath));
    this->replacer->replaceDocument(std::move(newDoc), -1);
    return true;
}

void DocumentOpener::openFileWithoutSavingTheCurrentDocument(fs::path filepath, bool attachToDocument, int scrollToPage,
                                                             std::function<void(bool)> callback) {
    host.opening(filepath);

    if (filepath.empty()) {
        this->replacer->replaceDocument(replacer->createNewDocument({}), -1);
        callback(true);
        return;
    }

    // A file which cannot be opened leaves the open document as it is. Only at the start of the program there is none:
    // an empty one is created then, to avoid ever being in a "no document" state.
    callback = [this, callback = std::move(callback)](bool opened) {
        if (!opened && !replacer->hasDocument()) {
            this->replacer->replaceDocument(replacer->createNewDocument({}), -1);
        }
        callback(opened);
    };

    if (std::error_code err; !fs::exists(filepath, err)) {
        std::string message = err ? FS(_F("Failed to determine if path exists \"{1}\": {2}") %
                                       Util::toDisplayName(filepath) % err.message()) :
                                    FS(_F("That file does not exist:\n\"{1}\"") % Util::toDisplayName(filepath));
        dialogs->showError(message);
        callback(false);
        return;
    }

    if (Util::hasTemplateFileExt(filepath)) {
        callback(this->openXoptFile(std::move(filepath)));
        return;
    }

    if (Util::hasPngFileExt(filepath)) {
        callback(this->openPngFile(std::move(filepath), attachToDocument, scrollToPage));
        return;
    }

    if (Util::hasPdfFileExt(filepath)) {
        if (!attachToDocument && this->settings->isAutoloadPdfXoj()) {
            const std::vector<std::string> exts = {".xopp", ".xoj", ".pdf.xopp", ".pdf.xoj"};
            fs::path root = filepath;
            Util::clearExtensions(root, ".pdf");
            for (const std::string& ext: exts) {
                fs::path f = root;
                f += ext;
                if (fs::exists(f)) {
                    this->openXoppFile(std::move(f), scrollToPage, std::move(callback));
                    return;
                }
            }
        }
        callback(this->openPdfFile(std::move(filepath), attachToDocument, scrollToPage));
        return;
    }

    this->openXoppFile(std::move(filepath), scrollToPage, std::move(callback));
}

void DocumentOpener::openFile(fs::path filepath, std::function<void(bool)> callback, int scrollToPage, bool forceOpen) {
    if (filepath.empty() || (!forceOpen && !shouldFileOpen(filepath, *dialogs))) {
        callback(false);
        return;
    }

    this->closer->close(
            [self = this, filepath = std::move(filepath), cb = std::move(callback), scrollToPage](bool closed) mutable {
                if (closed) {
                    self->openFileWithoutSavingTheCurrentDocument(std::move(filepath), false, scrollToPage,
                                                                  std::move(cb));
                } else {
                    cb(false);
                }
            },
            false, true, forceOpen);
}

void DocumentOpener::askToAnnotatePdf() {
    this->closer->close([self = this](bool closed) {
        if (closed) {
            self->dialogs->choosePdf(self->aliveFlag.bind([self](fs::path path, bool attachPdf) {
                if (!path.empty()) {
                    self->openPdfFile(std::move(path), attachPdf, -1);
                }
            }));
        }
    });
}
