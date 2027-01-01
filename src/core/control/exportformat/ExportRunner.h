/*
 * Xournal++
 *
 * The exports of the window: which formats there are, and the one which is being written
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstdint>  // for uint64_t
#include <memory>   // for unique_ptr, shared_ptr
#include <set>     // for set
#include <string>  // for string

#include <gtk/gtk.h>  // for GtkWindow

#include "control/OutputSource.h"  // for OutputSource
#include "util/Registration.h"     // for Registration

#include "ExportFormatRegistry.h"
#include "filesystem.h"  // for path

class Control;
struct ExportParameters;

namespace xoj::exporting {

class ExportTask;

/**
 * One export at a time. While it runs the application is blocked (Control::block), the status bar names the file, shows
 * how far it is and offers to cancel it.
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
    void cancel();

    /**
     * The file to suggest for an export as `format` to `file`. For a format which asks for it
     * (ExportFormat::suggestsUnusedName()) a file which is there, and which no export of this session wrote, gets a
     * number.
     */
    fs::path suggestTarget(const ExportFormat& format, fs::path file) const;

    /// The window is to be closed while the export runs: the user decides whether to wait for it
    void askAboutClose();

private:
    bool canStart(const std::shared_ptr<const ExportFormat>& format);
    void finished(const std::string& error);
    void showState(uint64_t seq, size_t state, size_t maximum);
    void dismissCloseQuestion();

    Control& control;
    ExportFormatRegistry formats;

    std::shared_ptr<ExportTask> running;
    uint64_t exportSeq = 0;            ///< Guards against progress posted by an earlier export
    std::string label;                 ///< Of the running export in the status bar
    GtkWindow* question = nullptr;     ///< Of askAboutClose(), while it is open
    unsigned long cancelClicked = 0;   ///< The handler of the Cancel button
    std::set<fs::path> written;        ///< By the exports of this session

    xoj::util::Registration listening;  ///< Last: nothing is told once the rest is gone
};

}  // namespace xoj::exporting
