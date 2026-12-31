#include "Job.h"

#include <utility>  // for exchange, move

#include <glib.h>  // for g_idle_add, g_source_remove

#include "util/glib_casts.h"  // for wrap_for_once_v


Job::Job(): refCount(1) {}

Job::~Job() = default;

void Job::unref() {
    if (refCount.fetch_sub(1, std::memory_order_acq_rel) == 1) {
        delete this;
    }
}

void Job::ref() {
    refCount.fetch_add(1, std::memory_order_relaxed);
}

void Job::deleteJob() {
    this->onDelete();

    unsigned int id = 0;
    {
        std::lock_guard lock(this->afterRunMutex);
        id = std::exchange(this->afterRunId, 0);
    }
    if (id) {
        g_source_remove(id);
        this->unref();
    }
}

void Job::onDelete() {}

void Job::execute() { this->run(); }

auto Job::getSource() -> void* { return nullptr; }

void Job::setOutsideLane(OutsideLane outside) { this->outsideLane = std::move(outside); }

bool Job::runOutsideLane(const std::function<void()>& work) {
    if (this->outsideLane) {
        this->sourceGone = !this->outsideLane(work);
    } else {
        work();
    }
    return !this->sourceGone;
}

auto Job::callAfterCallback(Job* job) -> bool {
    if (job->isAfterRunWanted()) {
        job->afterRun();
    }

    {
        std::lock_guard lock(job->afterRunMutex);
        job->afterRunId = 0;
    }
    job->unref();
    return false;  // do not call again
}

void Job::callAfterRun() {
    std::lock_guard lock(this->afterRunMutex);
    if (this->afterRunId) {
        return;
    }

    this->ref();
    this->afterRunId = g_idle_add(xoj::util::wrap_for_once_v<Job::callAfterCallback>, this);
}

void Job::afterRun() {}

bool Job::isAfterRunWanted() const { return true; }
