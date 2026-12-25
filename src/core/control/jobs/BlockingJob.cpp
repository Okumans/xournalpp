#include "BlockingJob.h"

#include <glib.h>  // for g_idle_add

#include "control/Control.h"   // for Control
#include "control/jobs/Job.h"  // for JOB_TYPE_BLOCKING, JobType
#include "gui/MainWindow.h"    // for MainWindow
#include "gui/XournalView.h"   // for XournalView
#include "util/glib_casts.h"   // for wrap_for_once_v

BlockingJob::BlockingJob(Control* control, const std::string& name):
        control(control), name(name), alive(control->getAliveToken()) {
    control->block(name);
}

BlockingJob::~BlockingJob() { this->control = nullptr; }

void BlockingJob::execute() {
    this->run();

    this->alive.post([control = this->control, name = this->name]() {
        control->unblock(name);
        if (MainWindow* win = control->getWindow()) {
            win->getXournal()->requestFocus();
        }
    });
}

bool BlockingJob::isAfterRunWanted() const { return this->alive.isAlive(); }

auto BlockingJob::getType() -> JobType { return JOB_TYPE_BLOCKING; }
