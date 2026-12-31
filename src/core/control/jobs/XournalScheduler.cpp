#include "XournalScheduler.h"

#include <array>   // for array
#include <deque>   // for _Deque_iterator, deque, operator!=
#include <mutex>   // for lock_guard
#include <optional>  // for optional
#include <string>  // for string
#include <utility>  // for exchange

#include "control/jobs/Scheduler.h"  // for JOB_PRIORITY_URGENT, JOB_PRIORIT...
#include "gui/PageView.h"            // for XojPageView

#include "PreviewJob.h"  // for PreviewJob
#include "RenderJob.h"   // for RenderJob

class SidebarPreviewBaseEntry;
class XojPageView;

XournalScheduler::XournalScheduler() { this->name = "XournalScheduler"; }

XournalScheduler::~XournalScheduler() = default;

void XournalScheduler::removeSidebar(SidebarPreviewBaseEntry* preview) {
    // A running job has all it needs for itself: scrolling through the sidebar must not wait for a page to be drawn
    removeSource(preview, JOB_TYPE_PREVIEW, JOB_PRIORITY_HIGH, false);
}

void XournalScheduler::removePage(XojPageView* view) {
    // A running job uses the view
    removeSource(view, JOB_TYPE_RENDER, JOB_PRIORITY_URGENT, true);
}

void XournalScheduler::removeAllJobs() {
    std::lock_guard lock{this->jobQueueMutex};

    for (size_t priority = JOB_PRIORITY_URGENT; priority < JOB_N_PRIORITIES; priority++) {
        std::deque<Job*>& queue = *this->jobQueue[priority];
        auto it = queue.begin();

        while (it != queue.end()) {
            Job* job = *it;

            // Only remove PREVIEW and RENDER jobs; we aren't
            // responsible for other types of jobs.
            JobType type = job->getType();
            if (type == JOB_TYPE_PREVIEW || type == JOB_TYPE_RENDER) {
                if (auto* renderJob = dynamic_cast<RenderJob*>(job)) {
                    if (auto* pv = static_cast<XojPageView*>(renderJob->getSource())) {
                        pv->clearCancelledRender();
                    }
                }
                job->deleteJob();

                it = queue.erase(it);

                job->unref();
                job = nullptr;
            } else {
                ++it;
            }
        }
    }
}

void XournalScheduler::finishTask() {
    std::unique_lock lock{this->jobQueueMutex};
    for (Lane* lane: {&this->renderLane, &this->backgroundLane}) {
        if (lane->hasJob) {
            lane->jobCond.wait(lock, [lane, before = lane->jobsDone] { return lane->jobsDone != before; });
        }
    }
}

void XournalScheduler::removeSource(void* source, JobType type, JobPriority priority, bool awaitFinishTask) {
    Lane& lane = type == JOB_TYPE_RENDER ? this->renderLane : this->backgroundLane;
    std::unique_lock lock{this->jobQueueMutex};
    std::deque<Job*>& queue = *this->jobQueue[priority];

    auto it = queue.begin();

    while (it != queue.end()) {
        Job* job = *it;

        if (job->getType() == type && job->getSource() == source) {
            it = queue.erase(it);

            job->deleteJob();
            job->unref();
            job = nullptr;
        } else {
            ++it;
        }
    }

    // Only a job of this source may be using it: any other one is not waited for
    if (source == nullptr || lane.source != source) {
        return;
    }
    lane.source = nullptr;  // If the job goes or is outside of the lane, it hears there that the source is gone
    if (awaitFinishTask) {
        lane.jobCond.wait(lock, [&lane, before = lane.jobsDone] { return lane.isOutside || lane.jobsDone != before; });
    }
}

auto XournalScheduler::existsSource(void* source, JobType type, JobPriority priority) -> bool {
    bool exists = false;
    std::lock_guard lock{this->jobQueueMutex};

    for (Job* job: *this->jobQueue[priority]) {
        if (job->getType() == type && job->getSource() == source) {
            exists = true;
            break;
        }
    }

    return exists;
}

void XournalScheduler::removeQueuedPreloadPage(XojPageView* view) {
    std::lock_guard lock{this->jobQueueMutex};
    std::deque<Job*>& queue = *this->jobQueue[JOB_PRIORITY_URGENT];

    for (auto it = queue.begin(); it != queue.end();) {
        Job* job = *it;
        auto* renderJob = dynamic_cast<RenderJob*>(job);
        if (renderJob != nullptr && renderJob->getSource() == view && renderJob->isPreload()) {
            it = queue.erase(it);
            job->deleteJob();
            job->unref();
            job = nullptr;
        } else {
            ++it;
        }
    }
}

void XournalScheduler::cancelStalePreloadPages(std::uint64_t preloadGeneration) {
    std::lock_guard lock{this->jobQueueMutex};
    std::deque<Job*>& queue = *this->jobQueue[JOB_PRIORITY_URGENT];

    for (auto it = queue.begin(); it != queue.end();) {
        Job* job = *it;
        auto* renderJob = dynamic_cast<RenderJob*>(job);
        const auto jobGeneration = renderJob != nullptr ? renderJob->getPreloadGeneration()
                                                         : std::optional<std::uint64_t>{};
        if (jobGeneration && *jobGeneration != preloadGeneration) {
            if (auto* pv = static_cast<XojPageView*>(renderJob->getSource())) {
                pv->clearCancelledPreload(*jobGeneration);
            }
            it = queue.erase(it);
            job->deleteJob();
            job->unref();
            job = nullptr;
        } else {
            ++it;
        }
    }
}

void XournalScheduler::addRepaintSidebar(SidebarPreviewBaseEntry* preview) {
    Job* job = new PreviewJob(preview);
    Job* outdated = nullptr;
    {
        // One which waits already would draw the entry as it was: with its old size, for an old version of the page
        std::lock_guard lock{this->jobQueueMutex};
        for (Job*& queued: *this->jobQueue[JOB_PRIORITY_HIGH]) {
            if (queued->getType() == JOB_TYPE_PREVIEW && queued->getSource() == preview) {
                outdated = std::exchange(queued, job);
                break;
            }
        }
    }
    if (outdated) {
        outdated->deleteJob();
        outdated->unref();
        return;
    }
    addJob(job, JOB_PRIORITY_HIGH);
    job->unref();
}

void XournalScheduler::addRerenderPage(XojPageView* view) {
    removeQueuedPreloadPage(view);
    if (existsSource(view, JOB_TYPE_RENDER, JOB_PRIORITY_URGENT)) {
        return;
    }

    auto* job = new RenderJob(view);
    addJob(job, JOB_PRIORITY_URGENT);
    job->unref();
}

void XournalScheduler::addPreloadPage(XojPageView* view, std::uint64_t preloadGeneration) {
    removeQueuedPreloadPage(view);
    if (existsSource(view, JOB_TYPE_RENDER, JOB_PRIORITY_URGENT)) {
        return;
    }

    auto* job = new RenderJob(view, preloadGeneration);
    addJob(job, JOB_PRIORITY_URGENT);
    job->unref();
}
