#include "XmlExportFormat.h"

#include <cstdint>       // for uint64_t
#include <memory>        // for shared_ptr
#include <shared_mutex>  // for shared_lock

#include "control/Control.h"              // for Control
#include "control/OutputSource.h"         // for OutputSource
#include "control/jobs/SaveJob.h"         // for SaveJob
#include "control/xojfile/SaveHandler.h"  // for SaveHandler
#include "model/Document.h"               // for Document
#include "util/PlaceholderString.h"       // for PlaceholderString
#include "util/i18n.h"                    // for FS, _F

namespace xoj::exporting {

std::string XmlExportFormat::run(Control* control, const OutputSource& source, const fs::path& target,
                                 const ExportParameters& parameters) const {
    return prepare(control, source, target, parameters)();
}

std::function<std::string()> XmlExportFormat::prepare(Control* control, const OutputSource& source,
                                                      const fs::path& target, const ExportParameters&) const {
    Document* doc = source.document();
    const std::shared_ptr<SaveHandler> handler = makeHandler();
    uint64_t contentId = 0;
    {
        std::shared_lock lock(*doc);
        contentId = doc->getContentId();
        handler->prepareSave(doc, target);
    }

    return [control, handler, contentId, target]() -> std::string {
        SaveJob::addPreview(control, *handler, contentId);
        handler->saveTo(target, control);
        if (!handler->getErrorMessage().empty()) {
            return FS(_F("Save file error: {1}") % handler->getErrorMessage());
        }
        return {};
    };
}

}  // namespace xoj::exporting
