#include "TemplateImport.h"

#include "control/files/DocumentReplacer.h"         // for DocumentReplacer
#include "control/settings/PageTemplateSettings.h"  // for PageTemplateSettings
#include "gui/dialog/FileChooserFiltersHelper.h"    // for FileTypes
#include "model/Document.h"                         // for Document
#include "util/PathUtil.h"                          // for toDisplayName, readString
#include "util/i18n.h"                              // for _, FS, _F

namespace xoj::importing {

auto TemplateImport::getName() const -> std::string { return fetch_translation(FileTypes::XOPT.description); }

auto TemplateImport::getFileTypes() const -> std::vector<ImportFileType> {
    return {{getName(), getExtensions(), FileTypes::XOPT.mimetype}};
}

void TemplateImport::start(const fs::path& file, ImportDone done) {
    const auto text = Util::readString(file, false);
    PageTemplateSettings model;
    if (!text || !model.parse(*text)) {
        done(ImportFailure{FS(_F("Error reading template file \"{1}\"") % Util::toDisplayName(file))});
        return;
    }
    auto doc = this->documents->createNewDocument(model);
    doc->setMadeFrom(file);
    done(ImportedNotebook{std::move(doc), {}});
}

}  // namespace xoj::importing
