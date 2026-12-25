/*
 * Xournal++
 *
 * A job which is done in the GTK main thread, but the application is blocked
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <string>  // for string

#include "util/raii/AliveFlag.h"  // for AliveToken

#include "Job.h"  // for Job, JobType

class Control;

class BlockingJob: public Job {
public:
    BlockingJob(Control* control, const std::string& name);

protected:
    ~BlockingJob() override;

public:
    void execute() override;

    JobType getType() override;

protected:
    bool isAfterRunWanted() const override;

    Control* control;

private:
    /// What the status bar shows while this is queued or running
    std::string name;
    /// Of the control: the job may end after it
    xoj::util::AliveToken alive;
};
