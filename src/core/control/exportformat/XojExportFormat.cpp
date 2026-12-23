#include "XojExportFormat.h"

#include "control/xojfile/XojExportHandler.h"     // for XojExportHandler
#include "gui/dialog/FileChooserFiltersHelper.h"  // for FileTypes

namespace xoj::exporting {

const xoj::FileType& XojExportFormat::getFileType() const { return xoj::FileTypes::XOJ; }

std::unique_ptr<SaveHandler> XojExportFormat::makeHandler() const { return std::make_unique<XojExportHandler>(); }

}  // namespace xoj::exporting
