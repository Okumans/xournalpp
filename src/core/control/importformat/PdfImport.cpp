#include "PdfImport.h"

#include <system_error>  // for error_code

#include "control/files/DocumentReplacer.h"         // for DocumentReplacer
#include "control/settings/PageTemplateSettings.h"  // for PageTemplateSettings
#include "control/settings/Settings.h"              // for Settings
#include "gui/dialog/FileChooserFiltersHelper.h"    // for FileTypes
#include "model/Document.h"                         // for Document
#include "model/DocumentWrite.h"                    // for DocumentWrite
#include "util/PathUtil.h"                          // for toDisplayName, clearExtensions
#include "util/i18n.h"                              // for _, FS, _F

namespace xoj::importing {

auto PdfImport::getName() const -> std::string { return fetch_translation(FileTypes::PDF.description); }

auto PdfImport::getFileTypes() const -> std::vector<ImportFileType> {
    return {{getName(), getExtensions(), FileTypes::PDF.mimetype}};
}

auto PdfImport::findNotebookOf(const fs::path& file) const -> std::optional<fs::path> {
    if (!this->settings->isAutoloadPdfXoj()) {
        return std::nullopt;
    }
    fs::path root = file;
    Util::clearExtensions(root, ".pdf");
    for (const char* extension: {".xopp", ".xoj", ".pdf.xopp", ".pdf.xoj"}) {
        fs::path notebook = root;
        notebook += extension;
        if (std::error_code ec; fs::exists(notebook, ec)) {
            return notebook;
        }
    }
    return std::nullopt;
}

void PdfImport::start(const fs::path& file, ImportDone done) {
    auto doc = this->documents->createEmptyDocument();
    // Pure-embed policy: PDFs opened into Xournal++ are always embedded in the .xopp container.
    // Not the overload which tells the window of it: nobody knows yet whether the document gets there
    if (!doc->readPdf(DocumentWrite::unshared(*doc), file, /*initPages=*/true, true)) {
        done(ImportFailure{
                FS(_F("Error reading PDF file \"{1}\"\n{2}") % Util::toDisplayName(file) % doc->getLastErrorMsg())});
        return;
    }
    done(ImportedNotebook{std::move(doc), {}});
}

}  // namespace xoj::importing
