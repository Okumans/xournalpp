/*
 * Xournal++
 *
 * A scheduler for Xournal background tasks
 *
 * Some code from Evince project
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstdint>  // for uint64_t

#include "control/jobs/Job.h"  // for JobType

#include "Scheduler.h"  // for JobPriority, Scheduler

class SidebarPreviewBaseEntry;
class XojPageView;

class XournalScheduler: public Scheduler {
public:
    XournalScheduler();
    ~XournalScheduler() override;

public:
    /**
     * Remove source, e.g. if a page is removed they don't need to repaint. A job which is running already goes on,
     * without its source: see PreviewJob. Nobody waits for it.
     */
    void removeSidebar(SidebarPreviewBaseEntry* preview);
    /**
     * The same, but blocks until all jobs that could be using the source have finished.
     */
    void removePage(XojPageView* view);

    /**
     * Removes all PreviewJob%s / RenderJob%s scheduled to be run
     */
    void removeAllJobs();

    void addRepaintSidebar(SidebarPreviewBaseEntry* preview);
    void addRerenderPage(XojPageView* view);
    void addPreloadPage(XojPageView* view, std::uint64_t preloadGeneration);
    void cancelStalePreloadPages(std::uint64_t preloadGeneration);

    /**
     * Blocks until all currently running Job%s have been executed
     */
    void finishTask();

    /// Whether a job of the source waits in this queue. One which is running does not count
    bool existsSource(void* source, JobType type, JobPriority priority);

private:
    /**
     * Remove source, e.g. if a page is removed they don't need to repaint
     */
    void removeSource(void* source, JobType type, JobPriority priority, bool awaitFinishTask);

    void removeQueuedPreloadPage(XojPageView* view);

private:
};
