#include "ExportTask.h"

#include <utility>  // for exchange, move

#include "control/jobs/ExportParameters.h"  // for ExportParameters

namespace xoj::exporting {

ExportTask::ExportTask(OutputSource source, fs::path target, std::unique_ptr<ExportParameters> parameters,
                       Listener listener):
        source(std::move(source)),
        target(std::move(target)),
        parameters(std::move(parameters)),
        listener(std::move(listener)) {}

ExportTask::~ExportTask() = default;

void ExportTask::setCurrentState(size_t state) { setCurrentState(state, {}); }

void ExportTask::setCurrentState(size_t state, std::string detail) {
    const size_t max = maximum;
    const std::optional<double> fraction =
            max > 0 ? std::optional(static_cast<double>(state) / static_cast<double>(max)) : std::nullopt;
    setProgress(fraction, std::move(detail));
}

void ExportTask::setProgress(std::optional<double> fraction, std::string detail) {
    if (listener.progress) {
        listener.progress(fraction, std::move(detail));
    }
}

void ExportTask::cancel() {
    if (finished || cancelled.exchange(true)) {
        return;
    }
    if (auto handler = std::exchange(cancelHandler, nullptr)) {
        handler();  // It may finish the export right here
    }
}

void ExportTask::setCancelHandler(std::function<void()> handler) {
    if (cancelled) {
        handler();
        return;
    }
    cancelHandler = std::move(handler);
}

void ExportTask::finish(ExportOutcome outcome, std::string error) {
    if (std::exchange(finished, true)) {
        return;
    }
    cancelHandler = nullptr;
    // Taken out: the one who hears it may let go of this task, its listener with it
    if (auto done = std::exchange(listener.finished, nullptr)) {
        done(outcome, std::move(error));
    }
}

}  // namespace xoj::exporting
