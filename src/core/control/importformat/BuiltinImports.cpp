#include "BuiltinImports.h"

#include "ImportFormatRegistry.h"
#include "NotebookImport.h"
#include "PdfImport.h"
#include "PictureImport.h"
#include "TemplateImport.h"

namespace xoj::importing {

auto addBuiltinImports(ImportFormatRegistry& registry, const Settings& settings, const DocumentReplacer& documents,
                       MissingPdfQuestion& missingPdfQuestion, FileDialogs& dialogs)
        -> std::shared_ptr<NotebookImport> {
    auto notebooks = std::make_shared<NotebookImport>(missingPdfQuestion, dialogs);
    registry.addBuiltin(notebooks);
    registry.addBuiltin(std::make_shared<TemplateImport>(documents));
    registry.addBuiltin(std::make_shared<PdfImport>(settings, documents));
    registry.addBuiltin(std::make_shared<PictureImport>(documents));
    return notebooks;
}

}  // namespace xoj::importing
