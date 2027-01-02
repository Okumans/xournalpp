#include "XmlExportFormat.h"

#include <memory>        // for shared_ptr
#include <shared_mutex>  // for shared_lock

#include "control/Control.h"              // for Control
#include "control/OutputSource.h"         // for OutputSource
#include "control/jobs/ProgressListener.h"  // for ProgressListener
#include "control/jobs/SaveJob.h"         // for SaveJob
#include "control/xojfile/SaveHandler.h"  // for SaveHandler
#include "model/Document.h"               // for Document
#include "util/PathUtil.h"                // for followLinks
#include "util/PlaceholderString.h"       // for PlaceholderString
#include "util/i18n.h"                    // for FS, _F

#include "BackgroundPdf.h"    // for refusalToExport
#include "ReplacementFile.h"  // for ReplacementFile

namespace xoj::exporting {

std::string XmlExportFormat::run(Control* control, const OutputSource& source, const fs::path& target,
                                 const ExportParameters& parameters, ProgressListener& listener) const {
    return prepare(control, source, target, parameters, listener)();
}

std::function<std::string()> XmlExportFormat::prepare(Control*, const OutputSource& source, const fs::path& target,
                                                      const ExportParameters&, ProgressListener& listener) const {
    Document* doc = source.document();
    const std::shared_ptr<SaveHandler> handler = makeHandler();
    {
        std::shared_lock lock(*doc);
        // What a save refuses, prepareSave() notes itself; an export refuses the notebook's own file too
        if (std::string refusal = refusalToExport(*doc, target); !refusal.empty()) {
            return [refusal = std::move(refusal)]() { return refusal; };
        }
        handler->prepareSave(doc, target);
    }

    return [doc, handler, target, &listener, operations = operations()]() -> std::string {
        if (listener.isCancelled()) {
            return {};
        }
        const ReplacementFile file(target);
        if (!file.error().empty()) {
            return listener.isCancelled() ? std::string{} : FS(_F("Save file error: {1}") % file.error());
        }
        handler->setPreview(SaveJob::drawPreview(*doc).get());  // Of what is exported, not of what it is by now
        handler->setKeepsFile([&listener](const fs::path& path) { return !listener.refusalToReplace(path).empty(); });
        std::string error;
        if (file.isTarget()) {
            handler->saveTo(target, &listener);
            error = handler->getErrorMessage();
            if (error.empty()) {
                listener.markWritten();
            }
        } else {
            // As a save: the attachments are next to the target, and are taken back if it cannot be replaced
            // Writing the notebook cannot stop half way: what is cancelled meanwhile is thrown away before the rename
            bool stopped = false;
            bool reachedReplace = false;
            std::string refusal;
            error = handler->saveAndReplace(file.path(), {}, &listener, operations.rename, false, [&]() {
                reachedReplace = true;
                stopped = listener.isCancelled();
                if (stopped) {
                    return std::string("cancelled");
                }
                refusal = listener.refusalToReplace(target);
                return refusal;
            });
            if (!refusal.empty()) {
                return refusal;
            }
            if (stopped || (!reachedReplace && listener.isCancelled())) {
                return {};
            }
            if (error.empty()) {
                listener.markWritten();
            } else if (operations.openElsewhere(Util::followLinks(target))) {
                return xoj::util::ReplacementSet::openElsewhereMessage(target);
            }
        }
        return error.empty() ? error : FS(_F("Save file error: {1}") % error);
    };
}

}  // namespace xoj::exporting
