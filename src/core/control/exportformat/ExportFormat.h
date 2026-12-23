/*
 * Xournal++
 *
 * A file format the document can be exported to
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <string>  // for string

#include "filesystem.h"  // for path

class Control;
struct ExportParameters;

namespace xoj {
struct FileType;
}

namespace xoj::exporting {

/// The options of the export dialog that apply to a format
struct ExportCapabilities {
    bool pageRanges = false;         ///< Exports the chosen pages, not always the whole document
    bool imageQuality = false;       ///< Has a resolution or a size in pixels
    bool progressiveLayers = false;  ///< Can add the layers of each page one by one
    bool pdfBackend = false;         ///< The library that writes the PDF background can be chosen
};

class ExportFormat {
public:
    virtual ~ExportFormat() = default;

    virtual const char* getId() const = 0;
    /// The translated name shown to the user
    virtual const char* getName() const = 0;
    /// Extension, mime type and name of the file filter
    virtual const xoj::FileType& getFileType() const = 0;
    virtual ExportCapabilities getCapabilities() const = 0;

    /**
     * @brief Exports the document of the control. Runs in the thread of the export job.
     * @return The message to show to the user, empty if there is none
     */
    virtual std::string run(Control* control, const fs::path& target, const ExportParameters& parameters) const = 0;
};

}  // namespace xoj::exporting
