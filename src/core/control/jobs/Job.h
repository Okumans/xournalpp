/*
 * Xournal++
 *
 * A job which is done
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <atomic>
#include <functional>
#include <mutex>

/// Which thread of the scheduler runs it: rendering and exports have one each, all others share one
enum JobType { JOB_TYPE_BLOCKING, JOB_TYPE_PREVIEW, JOB_TYPE_RENDER, JOB_TYPE_AUTOSAVE, JOB_TYPE_EXPORT };

/**
 * A manually ref-counted class representing an asynchronous job to be used with
 * the Xournal++ scheduler.
 *
 * Instances of Job (and its subclasses) should be constructed exclusively using
 * the `new` keyword.
 */
class Job {
public:
    Job();
    Job(const Job&) = delete;
    Job& operator=(const Job&) = delete;
    Job(Job&&) = delete;
    Job& operator=(Job&&) = delete;

protected:
    virtual ~Job();

public:
    /**
     * Unref the Job, the initial refcount is set to 1 on creation
     */
    void unref();

    /**
     * Increase the refcount
     */
    void ref();

    /**
     * Delete Job because e.g. the source was removed
     */
    void deleteJob();

public:
    virtual JobType getType() = 0;

public:
    /**
     * this method is called
     */
    virtual void execute();

    virtual void* getSource();

    /// Runs the work it is given, and returns false if the source of the job is gone afterwards
    using OutsideLane = std::function<bool(const std::function<void()>&)>;
    /// Set by the scheduler which executes the job
    void setOutsideLane(OutsideLane outside);

protected:
    /**
     * For long work in run() which uses neither the source of the job nor the document: meanwhile nobody waits for this
     * job, and its source (it must have one) may be deleted. Then it returns false, and the job has to end without
     * touching the source.
     */
    [[nodiscard]] bool runOutsideLane(const std::function<void()>& work);
    /// Whether runOutsideLane() has returned false
    bool isSourceGone() const { return this->sourceGone; }

    /**
     * override this method
     */
    virtual void run() = 0;

    /**
     * This method should be called as _last_ operation in run
     *
     * If you call it in another position the object will be deleted before run is finished!
     */
    void callAfterRun();

    /**
     * After run will be called from UI Thread after the Job is finished
     *
     * All UI Stuff should happen here
     */
    virtual void afterRun();

    /**
     * Asked in the UI thread before afterRun(): false if what it works on is gone meanwhile (a job holding an
     * AliveToken of its owner). The main loop may run the callback after the owner was destroyed.
     */
    virtual bool isAfterRunWanted() const;

    /**
     * Called when the job is to be removed from the
     * scheduler.
     */
    virtual void onDelete();

private:
    /**
     * Internal callback sent to the GLib main loop which invokes `afterRun`.
     */
    static bool callAfterCallback(Job* job);

private:
    OutsideLane outsideLane;
    bool sourceGone = false;

    /// The UI thread may run the callback before g_idle_add() has returned its id to the worker: covers afterRunId
    std::mutex afterRunMutex;
    unsigned int afterRunId = 0;

    std::atomic<unsigned int> refCount;
};
