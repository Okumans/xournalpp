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

#include <cstdint>  // for uint64_t
#include <string>   // for string

#include "control/AutosaveRecord.h"       // for AutosaveRecord
#include "control/xojfile/SaveHandler.h"  // for SaveHandler
#include "undo/UndoRedoHandler.h"         // for UndoRedoHandler
#include "util/raii/AliveFlag.h"          // for AliveToken

#include "Job.h"  // for Job, JobType

class Autosave;

class AutosaveJob: public Job {
public:
    /// Reads the document at once: to be constructed in the UI thread. run() only writes
    explicit AutosaveJob(Autosave& autosave);

protected:
    ~AutosaveJob() override;

public:
    void run() override;
    void afterRun() override;

    JobType getType() override;

protected:
    bool isAfterRunWanted() const override;

private:
    Autosave* autosave = nullptr;
    /// Of the autosave: afterRun() may be due after it
    xoj::util::AliveToken alive;
    SaveHandler handler;
    AutosaveRecord::Work work;
    /// Of the document that run() writes
    uint64_t contentId = 0;
    std::string error;
    /// The state of the document that run() writes, or tries to
    UndoRedoHandler::StateId writtenState = 0;
};
