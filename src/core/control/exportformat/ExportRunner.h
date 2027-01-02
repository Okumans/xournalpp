/*
 * Xournal++
 *
 * The exports of the window: which formats there are, and the one which is being written
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstdint>   // for uint64_t
#include <memory>    // for unique_ptr, shared_ptr
#include <optional>  // for optional
#include <set>       // for set
#include <string>    // for string
#include <vector>    // for vector

#include <gtk/gtk.h>  // for GtkWindow

#include "control/OutputSource.h"  // for OutputSource
#include "util/Registration.h"     // for Registration

#include "ExportFormatRegistry.h"
#include "filesystem.h"  // for path

class Control;
struct ExportParameters;

namespace xoj::exporting {

class ExportTask;
enum class ExportOutcome;

/**
 * One export at a time. The user goes on working meanwhile: an export reads a copy of the document, see OutputSource.
 * Only what closes the document waits for it (DocumentCloser), and another export is refused. The bar at the bottom
 * names the file, shows how far it is and offers to cancel it.
 */
class ExportRunner {
public:
    explicit ExportRunner(Control& control);
    ~ExportRunner();
    ExportRunner(const ExportRunner&) = delete;
    ExportRunner& operator=(const ExportRunner&) = delete;

    ExportFormatRegistry& getFormats() { return formats; }

    /**
     * Exports what the user asked for: asks first if a file which is there would be replaced without the file chooser
     * having asked, or if it is the source of the document, and refuses what must not be a target.
     */
    void askAndStart(fs::path target, std::unique_ptr<ExportParameters> parameters);

    /// Exports without asking. Refuses, with a message, while another export runs or if the format has gone
    void start(OutputSource source, fs::path target, std::unique_ptr<ExportParameters> parameters);

    bool isRunning() const { return running != nullptr; }
    /// Whether another export can start. Tells the user if not
    bool isFree();
    /// Whether the running export is going to replace this file
    bool isWriting(const fs::path& file) const;
    void cancel();
    /// Cancels any running export and stops listening for removed formats; called at the start of ~Control
    void close();

    /**
     * The file to suggest for an export with `parameters` to `file`. For a format which asks for it
     * (ExportFormat::suggestsUnusedName()) a target whose output files include one which is there, and which no export
     * of this session wrote, gets a number.
     */
    fs::path suggestTarget(const ExportParameters& parameters, fs::path file) const;

    /// The window is to be closed while the export runs: the user decides whether to keep it open, wait, or cancel
    /// @param allowCancel Whether the notebook may stay open. If not, that is no answer
    void askAboutClose(bool allowCancel);
    /// Nobody waits for the end of the export any more
    void dismissCloseQuestion();

private:
    bool canStart(const std::shared_ptr<const ExportFormat>& format);
    void finished(ExportOutcome outcome, const std::string& error);
    void showState(uint64_t seq, std::optional<double> fraction, const std::string& detail);

    Control& control;
    ExportFormatRegistry formats;

    std::shared_ptr<ExportTask> running;
    std::vector<fs::path> runningFiles;  ///< Output files of the running export
    uint64_t exportSeq = 0;              ///< Guards against progress posted by an earlier export
    std::string label;                   ///< Of the running export in the status bar
    GtkWindow* question = nullptr;       ///< Of askAboutClose(), while it is open
    std::shared_ptr<bool> questionIgnored;
    unsigned long cancelClicked = 0;  ///< The handler of the Cancel button
    std::set<fs::path> written;       ///< By the exports of this session

    xoj::util::Registration listening;  ///< Last: nothing is told once the rest is gone
};

}  // namespace xoj::exporting
