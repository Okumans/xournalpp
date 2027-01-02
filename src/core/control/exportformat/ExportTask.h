/*
 * Xournal++
 *
 * One export which is under way: what is exported, where to, and how it is told to stop
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <atomic>      // for atomic
#include <cstddef>     // for size_t
#include <functional>  // for function
#include <memory>      // for unique_ptr
#include <optional>    // for optional
#include <string>      // for string

#include "control/OutputSource.h"           // for OutputSource
#include "control/jobs/ProgressListener.h"  // for ProgressListener

#include "filesystem.h"  // for path

struct ExportParameters;

namespace xoj::exporting {

enum class ExportOutcome {
    Done,       ///< The target file(s) were written (even if cancel() arrived too late)
    Cancelled,  ///< Stopped before replacing any target file; old files are kept
    Failed,     ///< Stopped with an error to tell the user
};

/**
 * Made by the ExportRunner and handed to ExportFormat::start(). Whoever writes the files tells its progress here, asks
 * isCancelled() as often as it can stop, and calls finish() once, however the export ends.
 */
class ExportTask final: public ProgressListener {
public:
    struct Listener {
        /// Called in the thread which tells it. `fraction` in [0, 1] or empty if unknown; `detail` is optional
        std::function<void(std::optional<double> fraction, std::string detail)> progress;
        /// Called once, in the UI thread
        std::function<void(ExportOutcome outcome, std::string error)> finished;
        /// See refusalToReplace(). Called in the thread which asks
        std::function<std::string(const fs::path& file)> refusal{};
    };

    ExportTask(OutputSource source, fs::path target, std::unique_ptr<ExportParameters> parameters, Listener listener);
    ~ExportTask() override;

    const OutputSource source;
    const fs::path target;
    const std::unique_ptr<const ExportParameters> parameters;

    // Any thread
    bool isCancelled() const override { return cancelled; }
    void setMaximumState(size_t max) override { maximum = max; }
    void setCurrentState(size_t state) override;
    void setCurrentState(size_t state, std::string detail) override;
    void setProgress(std::optional<double> fraction, std::string detail = {});
    std::string refusalToReplace(const fs::path& file) const override {
        return listener.refusal ? listener.refusal(file) : std::string();
    }
    void markWritten() override { written = true; }
    bool wasWritten() const { return written; }

    // The UI thread
    /// Asks the export to stop. Nothing is replaced once it has seen this; what is being put into place is finished
    void cancel();
    /// For a format which waits in the main loop and asks nothing on its own: called by cancel()
    void setCancelHandler(std::function<void()> handler);
    /// @param error what the user has to know (for Failed); empty otherwise
    void finish(ExportOutcome outcome, std::string error = {});

private:
    Listener listener;
    std::function<void()> cancelHandler;
    std::atomic<bool> cancelled = false;
    std::atomic<bool> written = false;
    std::atomic<size_t> maximum = 0;
    bool finished = false;
};

}  // namespace xoj::exporting
