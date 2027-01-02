/*
 * Xournal++
 *
 * Makes a notebook of a PDF
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include "ImportFormat.h"

class DocumentReplacer;
class Settings;

namespace xoj::importing {

class PdfImport final: public ImportFormat {
public:
    static constexpr const char* ID = "pdf";

    PdfImport(const Settings& settings, const DocumentReplacer& documents):
            settings(&settings), documents(&documents) {}

    std::string getId() const override { return ID; }
    std::string getName() const override;
    std::vector<std::string> getExtensions() const override { return {"pdf"}; }
    std::vector<ImportFileType> getFileTypes() const override;
    /// The one beside the PDF, if the user wants that
    std::optional<fs::path> findNotebookOf(const fs::path& file) const override;
    void start(const fs::path& file, ImportDone done) override;

private:
    const Settings* settings;
    const DocumentReplacer* documents;
};

}  // namespace xoj::importing
