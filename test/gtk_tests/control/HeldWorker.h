/*
 * Xournal++
 *
 * Holds the scheduler's worker with a job of its own, so that what is queued behind it has not started yet
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <chrono>
#include <future>

#include "control/jobs/Job.h"

struct HeldWorker {
    std::promise<void> reached;
    std::promise<void> release;
};

/// A background job which stays in run() until released
class HoldingJob final: public Job {
public:
    explicit HoldingJob(HeldWorker& state): state(state) {}
    JobType getType() override { return JOB_TYPE_AUTOSAVE; }

protected:
    ~HoldingJob() override = default;
    void run() override {
        state.reached.set_value();
        state.release.get_future().wait_for(std::chrono::seconds(10));
    }

private:
    HeldWorker& state;
};
