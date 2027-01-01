#include "NotebookImport.h"

#include <chrono>        // for duration_cast, seconds
#include <exception>     // for exception
#include <string>        // for string
#include <system_error>  // for error_code
#include <utility>       // for move, exchange
#include <vector>        // for vector

#include <glib.h>  // for g_warning, GDateTime

#include "control/files/FileDialogs.h"            // for FileDialogs
#include "control/files/MissingPdfQuestion.h"     // for MissingPdfQuestion, MissingPdfData
#include "control/xojfile/LoadHandler.h"          // for LoadHandler
#include "gui/dialog/FileChooserFiltersHelper.h"  // for FileTypes
#include "model/Document.h"                       // for Document
#include "util/FileFingerprint.h"                 // for FileFingerprint
#include "util/PathUtil.h"                        // for toDisplayName, getConfigFile
#include "util/StringUtils.h"                     // for char_cast, markup_escape
#include "util/XojMsgBox.h"                       // for XojMsgBox::Button
#include "util/i18n.h"                            // for _, FS, _F
#include "util/raii/CStringWrapper.h"             // for OwnedCString

#include "config.h"  // for FILE_FORMAT_VERSION_WITH_PLUGIN_DATA

namespace xoj::importing {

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

auto NotebookImport::getName() const -> std::string { return fetch_translation(FileTypes::XOPP.description); }

auto NotebookImport::getFileTypes() const -> std::vector<ImportFileType> {
    return {{fetch_translation(FileTypes::XOJ.description), {"xoj"}, FileTypes::XOJ.mimetype},
            {getName(), {"xopp"}, FileTypes::XOPP.mimetype},
            {{}, {"moj"}, {}}};  // MrWriter
}

void NotebookImport::start(const fs::path& file, ImportDone done) { read(file, std::nullopt, std::move(done)); }

void NotebookImport::startRestoring(const fs::path& file, const fs::path& document, ImportDone done) {
    read(file, document, std::move(done));
}

void NotebookImport::cancel() {
    if (const auto open = std::exchange(this->question, nullptr)) {
        open->close();
        open->done(ImportCancelled{});
    }
}

void NotebookImport::read(const fs::path& file, const std::optional<fs::path>& restoredDocument, ImportDone done) {
    std::unique_ptr<Document> doc{};
    std::optional<MissingPdfData> missingPdf{};
    int fileVersion{};
    std::vector<std::string> errorMessages{};

    try {
        LoadHandler loadHandler(&errorMessages);
        doc = loadHandler.loadDocument(file);

        if (!loadHandler.getMissingPdfFilename().empty() || loadHandler.isAttachedPdfMissing()) {
            missingPdf = {loadHandler.isAttachedPdfMissing(), loadHandler.getMissingPdfFilename()};
        }
        fileVersion = loadHandler.getFileVersion();
    } catch (const std::exception& e) {
        g_warning("LoadHandler failed to load document: %s", e.what());

        std::string msg = FS(_F("Error opening file \"{1}\".\n\n"
                                "<tt>{2}</tt>\n<b>{3}</b>") %
                             StringUtils::markup_escape(Util::toDisplayName(file)) %
                             formatErrorMessages(errorMessages) % StringUtils::markup_escape(e.what()));
        if (restoredDocument) {
            msg += "\n\n" + keepRecoveryCopy(file);
        }
        done(ImportFailure{std::move(msg), true});
        return;
    }

    if (restoredDocument) {
        doc->setFilepath(*restoredDocument);  // Before the window hears of it: the file is the program's own
        doc->setReadFrom({}, false);          // Nothing of the user was read
        if (!restoredDocument->empty()) {
            // WorkRecovery already warned if the document was newer than the autosave; track changes from now on
            doc->setDiskFingerprint(Util::FileFingerprint::read(*restoredDocument));
        }
    }

    auto opened = [this, alive = aliveFlag.token(), missingPdf = std::move(missingPdf),
                   errorMessages = std::move(errorMessages), file, restoredDocument]() {
        if (!alive) {
            return;
        }
        if (!errorMessages.empty()) {
            std::string msg =
                    FS(_F("There were some errors while loading the file. Some information might have been lost. "
                          "Do not overwrite your old file unless you are sure everything you need was loaded "
                          "correctly.\n\n"
                          "Error messages:\n<tt>{1}</tt>") %
                       formatErrorMessages(errorMessages));
            if (restoredDocument) {
                msg += "\n\n" + keepRecoveryCopy(file);
            }
            dialogs->showMarkup(msg, GTK_MESSAGE_WARNING);
        }

        if (missingPdf && (missingPdf->wasPdfAttached || !missingPdf->missingFileName.empty())) {
            // give the user a second chance to select a new PDF filepath, or to discard the PDF
            missingPdfQuestion->promptMissingPdf(
                    missingPdf.value(), restoredDocument && !restoredDocument->empty() ? *restoredDocument : file);
        }
    };
    ImportedNotebook notebook{std::move(doc), std::move(opened)};

    if (fileVersion <= FILE_FORMAT_VERSION_WITH_PLUGIN_DATA) {
        done(std::move(notebook));
        return;
    }

    enum { YES = 1, NO };
    const std::vector<XojMsgBox::Button> buttons = {{_("Yes"), YES}, {_("No"), NO}};
    this->question = std::make_shared<Question>(Question{std::move(done), std::move(notebook), [] {}});
    const auto asked = this->question;
    asked->close = dialogs->askUntilClosed(
            _("File version mismatch"),
            _("The file being loaded has a file format version newer than the one currently supported by this "
              "version of Xournal++, so it may not load properly. Open anyways?"),
            buttons, aliveFlag.bind([this, asked](int response) {
                if (this->question != asked) {
                    return;  // cancelled meanwhile
                }
                this->question.reset();
                if (response == YES) {
                    asked->done(std::move(asked->notebook));
                } else {
                    asked->done(ImportCancelled{});
                }
            }));
}

}  // namespace xoj::importing
