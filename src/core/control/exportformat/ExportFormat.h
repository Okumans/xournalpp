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

#include <functional>  // for function
#include <string>      // for string
#include <vector>      // for vector

#include "filesystem.h"  // for path

class Control;
class OutputSource;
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

    /// The files an export to `target` writes
    virtual std::vector<fs::path> getOutputFiles(const OutputSource&, const fs::path& target,
                                                 const ExportParameters&) const {
        return {target};
    }

    /**
     * @brief Exports the document. Runs in the thread of the export job.
     * @return The message to show to the user, empty if there is none
     */
    virtual std::string run(Control* control, const OutputSource& source, const fs::path& target,
                            const ExportParameters& parameters) const = 0;

    /**
     * For the export job, in two steps: prepare() runs in the UI thread when the export is asked for, what it returns
     * runs in the thread of the job and returns what run() would. By default all of run() happens there. A format which
     * reads what the UI thread changes without the document's lock (the selection) does so in prepare().
     * `source` and `parameters` outlive the returned function.
     */
    virtual std::function<std::string()> prepare(Control* control, const OutputSource& source, const fs::path& target,
                                                 const ExportParameters& parameters) const {
        return [this, control, &source, target, &parameters]() { return run(control, source, target, parameters); };
    }
};

}  // namespace xoj::exporting
