#include "LegacyXoppExportFormat.h"

#include "control/xojfile/LegacyXoppExportHandler.h"  // for LegacyXoppExportHandler
#include "gui/dialog/FileChooserFiltersHelper.h"      // for FileTypes
#include "util/i18n.h"                                // for _

namespace xoj::exporting {

const char* LegacyXoppExportFormat::getName() const { return _("Xournal++ legacy (shapes as strokes)"); }

const xoj::FileType& LegacyXoppExportFormat::getFileType() const { return xoj::FileTypes::XOPP; }

std::unique_ptr<SaveHandler> LegacyXoppExportFormat::makeHandler() const {
    return std::make_unique<LegacyXoppExportHandler>();
}

}  // namespace xoj::exporting
