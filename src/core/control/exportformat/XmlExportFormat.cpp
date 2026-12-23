#include "XmlExportFormat.h"

#include <shared_mutex>  // for shared_lock

#include "control/Control.h"              // for Control
#include "control/jobs/SaveJob.h"         // for SaveJob
#include "control/xojfile/SaveHandler.h"  // for SaveHandler
#include "model/Document.h"               // for Document
#include "util/PlaceholderString.h"       // for PlaceholderString
#include "util/i18n.h"                    // for FS, _F

namespace xoj::exporting {

std::string XmlExportFormat::run(Control* control, const fs::path& target, const ExportParameters&) const {
    SaveJob::updatePreview(control);
    Document* doc = control->getDocument();

    const auto handler = makeHandler();
    {
        std::shared_lock lock(*doc);
        handler->prepareSave(doc, target);
        handler->saveTo(target, control);
    }

    if (!handler->getErrorMessage().empty()) {
        return FS(_F("Save file error: {1}") % handler->getErrorMessage());
    }
    return {};
}

}  // namespace xoj::exporting
