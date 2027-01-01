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
#include <memory>      // for shared_ptr
#include <string>      // for string
#include <vector>      // for vector

#include "gui/form/Field.h"  // for FormField

#include "filesystem.h"  // for path

class Control;
class OutputSource;
class ProgressListener;
struct ExportParameters;

namespace xoj {
struct FileType;
}

namespace xoj::exporting {

class ExportTask;

/// The options of the export dialog that apply to a format
struct ExportCapabilities {
    bool pageRanges = false;         ///< Exports the chosen pages, not always the whole document
    bool imageQuality = false;       ///< Has a resolution or a size in pixels
    bool progressiveLayers = false;  ///< Can add the layers of each page one by one
    bool pdfBackend = false;         ///< The library that writes the PDF background can be chosen
    bool background = true;          ///< The background can be left out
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
    /// One translated line below the format in the dialog; empty for none
    virtual std::string getDescription() const { return {}; }
    /// Fields which the dialog shows for this format. Their values are in ExportParameters::options.
    /// An open ExportDialog keeps its own shared_ptr to the format even after its Registration is gone, and may still
    /// call getOptions() and each field's check callback; neither may call into an unloaded plugin.
    virtual std::vector<xoj::form::FormField> getOptions() const { return {}; }
    /**
     * Whether the name which is suggested must be one of no file, unless an export wrote it: for a format which may
     * have been read into the notebook only in part, so that the file of that name holds more than the export would.
     */
    virtual bool suggestsUnusedName() const { return false; }

    /// The files an export to `target` writes
    virtual std::vector<fs::path> getOutputFiles(const OutputSource&, const fs::path& target,
                                                 const ExportParameters&) const {
        return {target};
    }

    /**
     * @brief Exports the document. Runs in the thread of the export job.
     * @param listener is told the progress, and asked whether to stop: then nothing is replaced
     * @return The message to show to the user, empty if there is none
     */
    virtual std::string run(Control* control, const OutputSource& source, const fs::path& target,
                            const ExportParameters& parameters, ProgressListener& listener) const = 0;

    /**
     * For the export job, in two steps: prepare() runs in the UI thread when the export is started, what it returns
     * runs in the thread of the job and returns what run() would. By default all of run() happens there. A format which
     * reads what the UI thread changes without the document's lock (the selection) does so in prepare().
     * `source`, `parameters` and `listener` outlive the returned function.
     */
    virtual std::function<std::string()> prepare(Control* control, const OutputSource& source, const fs::path& target,
                                                 const ExportParameters& parameters, ProgressListener& listener) const {
        return [this, control, &source, target, &parameters, &listener]() {
            return run(control, source, target, parameters, listener);
        };
    }

    /**
     * Starts the export of `task`, in the UI thread, and returns. ExportTask::finish() is called once it has ended,
     * however it ends. By default prepare() and what it returns, in a job of the scheduler; a format which works in the
     * main loop overrides this and stops in ExportTask::setCancelHandler().
     */
    virtual void start(Control& control, const std::shared_ptr<ExportTask>& task) const;
};

}  // namespace xoj::exporting
