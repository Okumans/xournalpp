/*
 * Xournal++
 *
 * Autosave job
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <string>  // for string

#include "control/xojfile/SaveHandler.h"  // for SaveHandler
#include "undo/UndoRedoHandler.h"         // for UndoRedoHandler

#include "Job.h"         // for Job, JobType
#include "filesystem.h"  // for path

class Control;

class AutosaveJob: public Job {
public:
    /// Reads the document at once: to be constructed in the UI thread. run() only writes
    AutosaveJob(Control* control);

protected:
    ~AutosaveJob() override;

public:
    void run() override;
    void afterRun() override;

    JobType getType() override;

private:
    Control* control = nullptr;
    SaveHandler handler;
    fs::path filepath;
    std::string error;
    /// The state of the document that run() writes, or tries to
    UndoRedoHandler::StateId writtenState = 0;
};
