/*
 * Xournal++
 *
 * Export to a document of an older format
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <memory>  // for unique_ptr

#include "util/ReplacementSet.h"  // for ReplacementSet

#include "ExportFormat.h"

class SaveHandler;

namespace xoj::exporting {

/// The base of the formats that write the whole document as XML, with a SaveHandler of their own
class XmlExportFormat: public ExportFormat {
public:
    ExportCapabilities getCapabilities() const override { return {}; }
    std::string run(Control* control, const OutputSource& source, const fs::path& target,
                    const ExportParameters& parameters, ProgressListener& listener) const override;
    std::function<std::string()> prepare(Control* control, const OutputSource& source, const fs::path& target,
                                         const ExportParameters& parameters,
                                         ProgressListener& listener) const override;

protected:
    virtual std::unique_ptr<SaveHandler> makeHandler() const = 0;
    /// How the target is replaced. Only tests have others
    virtual xoj::util::ReplacementSet::Operations operations() const {
        return xoj::util::ReplacementSet::Operations::standard();
    }
};

}  // namespace xoj::exporting
