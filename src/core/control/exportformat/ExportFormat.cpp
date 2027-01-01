#include "ExportFormat.h"

#include <utility>  // for move

#include "control/Control.h"                // for Control
#include "control/jobs/ExportParameters.h"  // for ExportParameters
#include "control/jobs/Job.h"               // for Job
#include "control/jobs/XournalScheduler.h"  // for XournalScheduler
#include "util/raii/AliveFlag.h"            // for AliveToken

#include "ExportTask.h"  // for ExportTask

namespace xoj::exporting {

namespace {
class ExportJob final: public Job {
public:
    ExportJob(xoj::util::AliveToken alive, std::shared_ptr<ExportTask> task, std::function<std::string()> write):
            alive(std::move(alive)), task(std::move(task)), write(std::move(write)) {}

    JobType getType() override { return JOB_TYPE_BLOCKING; }

    void run() override {
        if (!task->isCancelled()) {
            error = write();
        }
        callAfterRun();
    }

protected:
    void afterRun() override { task->finish(std::move(error)); }
    bool isAfterRunWanted() const override { return alive.isAlive(); }

private:
    xoj::util::AliveToken alive;  ///< Of the control: the job may end after it
    std::shared_ptr<ExportTask> task;
    std::function<std::string()> write;
    std::string error;
};
}  // namespace

void ExportFormat::start(Control& control, const std::shared_ptr<ExportTask>& task) const {
    auto write = prepare(&control, task->source, task->target, *task->parameters, *task);
    auto* job = new ExportJob(control.getAliveToken(), task, std::move(write));
    control.getScheduler()->addJob(job, JOB_PRIORITY_NONE);
    job->unref();
}

}  // namespace xoj::exporting
