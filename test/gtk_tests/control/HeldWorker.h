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
#include <memory>
#include <utility>

#include "control/jobs/Job.h"
#include "control/jobs/Scheduler.h"

/**
 * The test's end of a job which stays in run() until released.
 * The job has a share of the state: once it has told the test that it runs, the test may drop its end at any time.
 */
class HeldWorker {
public:
    /// Queues the job, and waits until the worker runs it
    void hold(Scheduler& scheduler, JobPriority priority) {
        auto* job = new HoldingJob(state);
        scheduler.addJob(job, priority);
        job->unref();
        state->reached.get_future().wait();
    }

    /// May come before hold(): then the job ends at once
    void release() { state->release.set_value(); }

private:
    struct State {
        std::promise<void> reached;
        std::promise<void> release;
    };

    class HoldingJob final: public Job {
    public:
        explicit HoldingJob(std::shared_ptr<State> state): state(std::move(state)) {}
        JobType getType() override { return JOB_TYPE_AUTOSAVE; }

    protected:
        ~HoldingJob() override = default;
        void run() override {
            state->reached.set_value();
            state->release.get_future().wait_for(std::chrono::seconds(10));
        }

    private:
        std::shared_ptr<State> state;
    };

    std::shared_ptr<State> state = std::make_shared<State>();
};
