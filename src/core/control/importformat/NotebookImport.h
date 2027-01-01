/*
 * Xournal++
 *
 * Reads the notebooks of Xournal++, Xournal and MrWriter, and those which were saved after a crash
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include "util/raii/AliveFlag.h"  // for AliveFlag

#include "ImportFormat.h"

class FileDialogs;
class MissingPdfQuestion;

namespace xoj::importing {

class NotebookImport final: public ImportFormat {
public:
    NotebookImport(MissingPdfQuestion& missingPdfQuestion, FileDialogs& dialogs):
            missingPdfQuestion(&missingPdfQuestion), dialogs(&dialogs) {}

    std::string getId() const override { return "xopp"; }
    std::string getName() const override;
    std::vector<std::string> getExtensions() const override { return {"xopp", "xoj", "moj"}; }
    std::vector<ImportFileType> getFileTypes() const override;
    /// Asks the user if the file is of a newer version. Nobody may answer in time: then cancel() ends it
    void start(const fs::path& file, ImportDone done) override;
    void cancel() override;

    /// The file is an emergency save or an autosave
    /// @param document the path of the document it was made of. May be empty
    void startRestoring(const fs::path& file, const fs::path& document, ImportDone done);

private:
    struct Question {
        ImportDone done;
        ImportedNotebook notebook;
        std::function<void()> close;
    };

    void read(const fs::path& file, const std::optional<fs::path>& restoredDocument, ImportDone done);

    MissingPdfQuestion* missingPdfQuestion;
    FileDialogs* dialogs;
    /// The open question about the version
    std::shared_ptr<Question> question;
    xoj::util::AliveFlag aliveFlag;
};

}  // namespace xoj::importing
