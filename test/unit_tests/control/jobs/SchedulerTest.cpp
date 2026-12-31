#include <atomic>
#include <chrono>
#include <deque>
#include <future>
#include <random>
#include <thread>

#include <gtest/gtest.h>

#include "control/jobs/Job.h"
#include "control/jobs/Scheduler.h"
#include "control/jobs/XournalScheduler.h"

namespace {
using namespace std::chrono_literals;

/// Does work outside of its lane until released
class OutsideJob: public Job {
public:
    explicit OutsideJob(void* source): source(source) {}
    JobType getType() override { return JOB_TYPE_PREVIEW; }
    void* getSource() override { return source; }

    std::promise<void> reached;
    std::promise<void> release;
    std::promise<bool> sourceIsThere;

protected:
    void run() override {
        const bool there = runOutsideLane([this] {
            reached.set_value();
            release.get_future().wait_for(10s);
        });
        EXPECT_NE(there, isSourceGone());
        sourceIsThere.set_value(there);
    }

private:
    void* source;
};

class SignallingJob: public Job {
public:
    SignallingJob(JobType type, std::promise<void>& completed): type(type), completed(completed) {}
    JobType getType() override { return type; }

protected:
    void run() override { completed.set_value(); }

private:
    JobType type;
    std::promise<void>& completed;
};

void enqueue(Scheduler& scheduler, JobType type, std::promise<void>& completed) {
    auto* job = new SignallingJob(type, completed);
    scheduler.addJob(job, JOB_PRIORITY_URGENT);
    job->unref();
}

/// Stands for a sidebar entry or a page view: jobs must leave it alone once the scheduler has been told to remove it
struct Source {
    std::atomic<bool> running{false};
    std::atomic<bool> removed{false};
};

class SourceJob: public Job {
public:
    SourceJob(JobType type, Source& source, std::atomic<int>& lateRuns):
            type(type), source(source), lateRuns(lateRuns) {}
    JobType getType() override { return type; }
    void* getSource() override { return &source; }

protected:
    void run() override {
        source.running = true;
        if (source.removed) {
            ++lateRuns;
        }
        source.running = false;
    }

private:
    JobType type;
    Source& source;
    std::atomic<int>& lateRuns;
};

/// Removes sources while the worker takes their jobs, and counts the jobs that are running or start afterwards
template <typename Remove>
int jobsOutlivingTheirSource(JobType type, JobPriority priority, Remove remove) {
    constexpr int ROUNDS = 500000;
    std::atomic<int> lateRuns{0};
    std::deque<Source> sources;  // Alive until the worker has stopped
    XournalScheduler scheduler;
    scheduler.start();
    std::minstd_rand random(1);
    // Short enough that the removal often meets the worker just taking the job
    std::uniform_int_distribution<int> delay(0, 3000);

    for (int i = 0; i < ROUNDS; ++i) {
        Source& source = sources.emplace_back();
        auto* job = new SourceJob(type, source, lateRuns);
        scheduler.addJob(job, priority);
        job->unref();
        const auto until = std::chrono::steady_clock::now() + std::chrono::nanoseconds(delay(random));
        while (std::chrono::steady_clock::now() < until) {}

        remove(scheduler, &source);
        if (source.running) {
            ++lateRuns;
        }
        source.removed = true;
    }
    scheduler.stop();
    return lateRuns;
}
}  // namespace

class OutsideJobTest: public ::testing::Test {
protected:
    OutsideJobTest() {
        scheduler.start();
        scheduler.addJob(job, JOB_PRIORITY_HIGH);
        job->reached.get_future().wait();
    }
    ~OutsideJobTest() override {
        scheduler.stop();
        job->unref();
    }
    static SidebarPreviewBaseEntry* entry(int& source) { return reinterpret_cast<SidebarPreviewBaseEntry*>(&source); }

    XournalScheduler scheduler;
    int source = 0;
    int other = 0;
    OutsideJob* job = new OutsideJob(&source);
};

TEST_F(OutsideJobTest, itsSourceIsRemovedWithoutWaitingAndTheJobIsTold) {
    auto removed = std::async(std::launch::async, [this] {
        scheduler.lock();
        scheduler.removeSidebar(entry(source));
        scheduler.unlock();
    });
    EXPECT_EQ(removed.wait_for(5s), std::future_status::ready);
    job->release.set_value();
    EXPECT_FALSE(job->sourceIsThere.get_future().get());
}

TEST_F(OutsideJobTest, itComesBackOnlyWhenTheLaneIsFree) {
    scheduler.lock();
    scheduler.removeSidebar(entry(other));
    job->release.set_value();
    auto back = job->sourceIsThere.get_future();
    EXPECT_EQ(back.wait_for(100ms), std::future_status::timeout);
    scheduler.unlock();
    EXPECT_TRUE(back.get());
}

TEST_F(OutsideJobTest, finishTaskWaitsForIt) {
    auto finished = std::async(std::launch::async, [this] { scheduler.finishTask(); });
    EXPECT_EQ(finished.wait_for(100ms), std::future_status::timeout);
    job->release.set_value();
    EXPECT_EQ(finished.wait_for(5s), std::future_status::ready);
}

namespace {
/// Is in its lane until told to go on, then works outside of it until released
class LateOutsideJob: public Job {
public:
    explicit LateOutsideJob(void* source): source(source) {}
    JobType getType() override { return JOB_TYPE_PREVIEW; }
    void* getSource() override { return source; }

    std::promise<void> inLane;
    std::promise<void> goOutside;
    std::promise<void> outside;
    std::promise<void> release;
    std::promise<bool> sourceIsThere;

protected:
    void run() override {
        inLane.set_value();
        goOutside.get_future().wait();
        sourceIsThere.set_value(runOutsideLane([this] {
            outside.set_value();
            release.get_future().wait();
        }));
    }

private:
    void* source;
};

/// As SourceJob, with a render outside of the lane first
class OutsideSourceJob: public Job {
public:
    OutsideSourceJob(Source& source, std::atomic<int>& lateUses): source(source), lateUses(lateUses) {}
    JobType getType() override { return JOB_TYPE_PREVIEW; }
    void* getSource() override { return &source; }

protected:
    void run() override {
        const bool there = runOutsideLane([] { std::this_thread::sleep_for(20us); });
        if (there && source.removed) {
            ++lateUses;
        }
    }

private:
    Source& source;
    std::atomic<int>& lateUses;
};
}  // namespace

/// The source is removed while its job is still in the lane, and goes outside while the remover waits for it
TEST(Scheduler, AJobWhichGoesOutsideWhileItsSourceIsRemovedIsTold) {
    XournalScheduler scheduler;
    scheduler.start();
    int source = 0;
    auto* job = new LateOutsideJob(&source);
    scheduler.addJob(job, JOB_PRIORITY_HIGH);
    job->inLane.get_future().wait();
    auto removed = std::async(std::launch::async,
                              [&] { scheduler.removeSidebar(reinterpret_cast<SidebarPreviewBaseEntry*>(&source)); });
    EXPECT_EQ(removed.wait_for(200ms), std::future_status::timeout) << "the job is in its lane: to be waited for";
    job->goOutside.set_value();
    job->outside.get_future().wait();
    EXPECT_EQ(removed.wait_for(5s), std::future_status::ready);
    // The entry is deleted here
    job->release.set_value();
    EXPECT_FALSE(job->sourceIsThere.get_future().get()) << "the job goes on with a deleted entry";
    scheduler.stop();
    job->unref();
}

/// The same without any help: how often the removal meets it
TEST(Scheduler, NoJobComesBackToARemovedSource) {
    std::atomic<int> lateUses{0};
    std::deque<Source> sources;
    XournalScheduler scheduler;
    scheduler.start();
    std::minstd_rand random(1);
    std::uniform_int_distribution<int> delay(0, 30000);
    for (int i = 0; i < 50000; ++i) {
        Source& source = sources.emplace_back();
        auto* job = new OutsideSourceJob(source, lateUses);
        scheduler.addJob(job, JOB_PRIORITY_HIGH);
        job->unref();
        const auto until = std::chrono::steady_clock::now() + std::chrono::nanoseconds(delay(random));
        while (std::chrono::steady_clock::now() < until) {}
        scheduler.removeSidebar(reinterpret_cast<SidebarPreviewBaseEntry*>(&source));
        source.removed = true;
    }
    scheduler.stop();
    EXPECT_EQ(lateUses, 0);
}

namespace {
/// Goes outside of the lane for a moment only, and works on in it
class BrieflyOutsideJob: public Job {
public:
    struct Counts {
        std::atomic<int> begun{0};
        std::atomic<int> done{0};
    };
    BrieflyOutsideJob(Counts& counts, void* source): counts(counts), source(source) {}
    JobType getType() override { return JOB_TYPE_PREVIEW; }
    void* getSource() override { return source; }

protected:
    void run() override {
        ++counts.begun;
        std::this_thread::sleep_for(20us);
        EXPECT_TRUE(runOutsideLane([] {}));
        std::this_thread::sleep_for(200us);
        ++counts.done;
    }

private:
    Counts& counts;
    void* source;
};
}  // namespace

/// Also for a job which has come back from outside of the lane before finishTask() has seen it there
TEST(Scheduler, FinishTaskMissesNoJobWhichWasOutsideForAMoment) {
    XournalScheduler scheduler;
    scheduler.start();
    BrieflyOutsideJob::Counts counts;
    int source = 0;
    int missed = 0;
    for (int i = 1; i <= 5000; ++i) {
        auto* job = new BrieflyOutsideJob(counts, &source);
        scheduler.addJob(job, JOB_PRIORITY_HIGH);
        job->unref();
        while (counts.begun < i) {}
        scheduler.finishTask();
        missed += counts.done < i ? 1 : 0;
        while (counts.done < i) {}
    }
    scheduler.stop();
    EXPECT_EQ(missed, 0);
}

/// Something new may be at the address of what is gone: no job of it runs
TEST(Scheduler, AFinishedJobLeavesNothingToWaitFor) {
    XournalScheduler scheduler;
    scheduler.start();
    int source = 0;
    BrieflyOutsideJob::Counts counts;
    auto* job = new BrieflyOutsideJob(counts, &source);
    scheduler.addJob(job, JOB_PRIORITY_HIGH);
    while (counts.begun == 0) {}
    scheduler.finishTask();
    job->unref();

    int other = 0;
    auto* next = new LateOutsideJob(&other);
    scheduler.addJob(next, JOB_PRIORITY_HIGH);
    next->inLane.get_future().wait();
    auto removed = std::async(std::launch::async, [&] {
        scheduler.removeSidebar(reinterpret_cast<SidebarPreviewBaseEntry*>(&source));
        scheduler.removeSidebar(nullptr);
    });
    EXPECT_EQ(removed.wait_for(5s), std::future_status::ready);
    next->goOutside.set_value();
    next->release.set_value();
    EXPECT_TRUE(next->sourceIsThere.get_future().get());
    scheduler.stop();
    next->unref();
}

TEST(Scheduler, NoPreviewJobOfARemovedSidebarEntryRunsAfterwards) {
    EXPECT_EQ(jobsOutlivingTheirSource(JOB_TYPE_PREVIEW, JOB_PRIORITY_HIGH,
                                       [](XournalScheduler& scheduler, Source* source) {
                                           // Only compared, never dereferenced
                                           scheduler.removeSidebar(reinterpret_cast<SidebarPreviewBaseEntry*>(source));
                                       }),
              0);
}

TEST(Scheduler, NoRenderJobOfARemovedPageRunsAfterwards) {
    EXPECT_EQ(jobsOutlivingTheirSource(JOB_TYPE_RENDER, JOB_PRIORITY_URGENT,
                                       [](XournalScheduler& scheduler, Source* source) {
                                           scheduler.removePage(reinterpret_cast<XojPageView*>(source));
                                       }),
              0);
}

TEST(Scheduler, PinchHoldsRenderingAcrossPausesWhileOtherJobsContinue) {
    std::promise<void> rendered;
    std::promise<void> previewed;
    auto renderResult = rendered.get_future();
    auto previewResult = previewed.get_future();
    Scheduler scheduler;

    scheduler.beginZoomGesture();
    scheduler.blockRerenderZoom();
    enqueue(scheduler, JOB_TYPE_RENDER, rendered);
    scheduler.start();

    // Outlast the normal zoom debounce, then wake the worker with other work.
    EXPECT_EQ(renderResult.wait_for(350ms), std::future_status::timeout);
    enqueue(scheduler, JOB_TYPE_PREVIEW, previewed);
    EXPECT_EQ(previewResult.wait_for(2s), std::future_status::ready);
    EXPECT_EQ(renderResult.wait_for(50ms), std::future_status::timeout);

    scheduler.endZoomGesture();
    EXPECT_EQ(renderResult.wait_for(2s), std::future_status::ready);
    scheduler.stop();
}

TEST(Scheduler, EndingPinchReleasesRenderingWithoutMainLoopOrDebounce) {
    std::promise<void> rendered;
    auto result = rendered.get_future();
    Scheduler scheduler;

    scheduler.beginZoomGesture();
    enqueue(scheduler, JOB_TYPE_RENDER, rendered);
    scheduler.start();
    EXPECT_EQ(result.wait_for(50ms), std::future_status::timeout);

    scheduler.blockRerenderZoom();
    scheduler.endZoomGesture();
    // No GLib main loop is pumped: a lingering debounce cannot release this job.
    EXPECT_EQ(result.wait_for(2s), std::future_status::ready);
    scheduler.stop();
}
