#include "ExportFormat.h"

#include <utility>  // for move

#include "control/Control.h"                // for Control
#include "control/jobs/ExportParameters.h"  // for ExportParameters
#include "control/jobs/Job.h"               // for Job
#include "control/jobs/XournalScheduler.h"  // for XournalScheduler

#include "ExportTask.h"  // for ExportTask, ExportOutcome

namespace xoj::exporting {

namespace {
class ExportJob final: public Job {
public:
    ExportJob(std::shared_ptr<ExportTask> task, std::function<std::string()> write):
            task(std::move(task)), write(std::move(write)) {}

    JobType getType() override { return JOB_TYPE_BLOCKING; }

    void run() override {
        if (!task->isCancelled()) {
            error = write();
        }
        callAfterRun();
    }

protected:
    void afterRun() override {
        const ExportOutcome outcome = !error.empty()      ? ExportOutcome::Failed :
                                      task->wasWritten()  ? ExportOutcome::Done :
                                      task->isCancelled() ? ExportOutcome::Cancelled :
                                                            ExportOutcome::Done;
        task->finish(outcome, std::move(error));
    }

private:
    std::shared_ptr<ExportTask> task;
    std::function<std::string()> write;
    std::string error;
};
}  // namespace

void ExportFormat::start(Control& control, const std::shared_ptr<ExportTask>& task) const {
    auto write = prepare(&control, task->source, task->target, *task->parameters, *task);
    auto* job = new ExportJob(task, std::move(write));
    control.getScheduler()->addJob(job, JOB_PRIORITY_NONE);
    job->unref();
}

}  // namespace xoj::exporting
