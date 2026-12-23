/*
 * Xournal++
 *
 * The export formats, in the order in which they are offered
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <memory>       // for unique_ptr
#include <string_view>  // for string_view
#include <vector>       // for vector

#include "control/jobs/ExportParameters.h"  // for the enum ExportFormat

#include "ExportFormat.h"

namespace xoj::exporting {

class ExportFormatRegistry {
public:
    void add(std::unique_ptr<ExportFormat> format);
    const std::vector<std::unique_ptr<ExportFormat>>& getFormats() const { return formats; }
    /// nullptr if there is no format with this id
    const ExportFormat* find(std::string_view id) const;

    /// A registry with the formats of the application
    static ExportFormatRegistry makeBuiltin();
    /// The one the application uses
    static const ExportFormatRegistry& builtin();

private:
    std::vector<std::unique_ptr<ExportFormat>> formats;
};

/// The object of a format that has one already, else nullptr
const ExportFormat* portedFormat(::ExportFormat format);

}  // namespace xoj::exporting
