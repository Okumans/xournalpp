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

void ExportTask::setCurrentState(size_t state) {
    if (listener.progress) {
        listener.progress(state, maximum);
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

void ExportTask::finish(std::string error) {
    if (std::exchange(finished, true)) {
        return;
    }
    cancelHandler = nullptr;
    // Taken out: the one who hears it may let go of this task, its listener with it
    if (auto finished = std::exchange(listener.finished, nullptr)) {
        finished(std::move(error));
    }
}

}  // namespace xoj::exporting
