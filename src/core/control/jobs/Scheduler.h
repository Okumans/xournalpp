/*
 * Xournal++
 *
 * A scheduler for background jobs
 *
 * Some code from Evince project
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <array>               // for array
#include <atomic>              // for atomic
#include <condition_variable>  // for condition_variable
#include <cstdint>             // for uint64_t
#include <deque>               // for deque
#include <functional>          // for function
#include <mutex>               // for mutex
#include <string>              // for string

#include <glib.h>  // for GThread, GTimeVal, gpointer

#include "Job.h"  // for Job, JobType

/**
 * @file Scheduler.h
 * @brief A file containing the definition of the Scheduler
 */

/**
 * @enum JobPriority
 *
 * The priority of the job affects the order of execution:
 * Jobs with higher priority are processed before the
 * lower ones.
 */
enum JobPriority {
    /**
     * Urgent: used for rendering the current page
     */
    JOB_PRIORITY_URGENT,

    /**
     * High: used for rendering thumbnail ranges
     */
    JOB_PRIORITY_HIGH,

    /**
     * Low: used for rendering of pages not in the current range
     */
    JOB_PRIORITY_LOW,

    /**
     * None: used for any other job (loading / saving / printing...)
     */
    JOB_PRIORITY_NONE,

    /**
     * The number of priorities
     */
    JOB_N_PRIORITIES
};


class Scheduler {
public:
    Scheduler();
    virtual ~Scheduler();

public:
    /**
     * Adds a Job to the Scheduler
     *
     * @param Job      the job
     * @param priority the desired priority
     *
     * The Job is now owned by the scheduler, and automatically freed if it is done
     */
    void addJob(Job* job, JobPriority priority);

    void start();
    void stop();

    /**
     * Locks the complete scheduler
     */
    void lock();

    /**
     * Unlocks the complete scheduler
     */
    void unlock();

    /// Waits for the running render job, unless that is at work outside of the lane, which it cannot come back to then.
    /// Holds the next one back. The background jobs carry on.
    void lockRenderLane();
    void unlockRenderLane();

    /**
     * Don't render the next X ms so the scrolling performance is better
     */
    void blockRerenderZoom();

    /**
     * Remove the blocked rendering manually
     */
    void unblockRerenderZoom();

    /// Hold queued page renders across pauses within a pinch; allow other work.
    void beginZoomGesture();
    /// Release the hold and render the final view without another debounce delay.
    void endZoomGesture();

    /// Total number of JOB_TYPE_RENDER jobs enqueued on this scheduler (for telemetry/testing).
    uint64_t getRenderJobsEnqueuedCount() const {
        return this->renderJobsEnqueuedCount.load(std::memory_order_relaxed);
    }

private:
    static auto renderThreadCallback(Scheduler* scheduler) -> gpointer;
    static auto backgroundThreadCallback(Scheduler* scheduler) -> gpointer;
    static auto exportThreadCallback(Scheduler* scheduler) -> gpointer;
    auto getNextJobLocked() -> Job*;
    template <typename Pred>
    auto getNextMatchingJobLocked(Pred&& pred) -> Job*;
    bool hasQueuedRenderJobLocked() const;
    guint unblockRerenderZoomLocked();

    static auto jobRenderThreadTimer(Scheduler* scheduler) -> bool;

protected:
    /**
     * Lock order: schedulerMutex, jobQueueMutex. The worker has the schedulerMutex of its lane while it executes a job,
     * except for the work in runOutside(). What the job of a lane does is protected by the jobQueueMutex alone, so that
     * whoever asks for it and then waits misses no change: the waits on jobCond give that mutex back.
     */
    struct Lane {
        GThread* thread = nullptr;
        std::mutex schedulerMutex{};
        std::condition_variable queueCond{};

        /// A job was taken from the queue and is not done, whether it is in the lane or outside. Never in no queue and
        /// not here either
        bool hasJob = false;
        /// The job is in runOutside(), and uses nothing of its source
        bool isOutside = false;
        /// getSource() of the job. Null if there is none, and as soon as the source is removed: the job is told so when
        /// it leaves runOutside(), wherever it was at the removal
        void* source = nullptr;
        /// How many jobs are done
        uint64_t jobsDone = 0;
        /// The job is done, or has gone outside
        std::condition_variable jobCond{};
    };

    /// With the jobQueueMutex locked, which has taken the job from the queue
    void takeLocked(Lane& lane, Job* job);
    void execute(Lane& lane, Job* job);
    /// The running job of the lane gives back the mutexes of it for this work. See Job::runOutsideLane()
    bool runOutside(Lane& lane, const std::function<void()>& work);

    /// The lane for jobs of this type
    Lane& laneFor(JobType type);
    /// What the thread of a lane does, except for the render lane
    void runLane(Lane& lane);

    Lane renderLane{};
    Lane backgroundLane{};
    /// An export may take minutes: saving, autosaving and the previews do not wait for it
    Lane exportLane{};

    bool threadRunning = false;

    std::mutex jobQueueMutex{};

    /**
     * Jobs of each priority. New jobs
     * are added to the back of each queue.
     */
    std::deque<Job*> queueUrgent{};
    std::deque<Job*> queueHigh{};
    std::deque<Job*> queueLow{};
    std::deque<Job*> queueNone{};

    /**
     * Map (JobPriority) -> queue of that priority.
     * For example,
     *   jobQueue[JOB_PRIORITY_URGENT] is &queueUrgent.
     */
    std::array<std::deque<Job*>*, JOB_N_PRIORITIES> jobQueue{};

    // Protected by jobQueueMutex; independent of the short zoom debounce.
    bool zoomGestureActive = false;
    gint64 blockRenderZoomTime = 0;
    guint jobRenderThreadTimerId = 0;
    std::atomic<uint64_t> renderJobsEnqueuedCount{0};

    std::string name;
};
