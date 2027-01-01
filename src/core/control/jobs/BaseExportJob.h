/*
 * Xournal++
 *
 * Base class for Exports
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <string>  // for string
#include <vector>  // for vector

#include "control/OutputSource.h"     // for OutputSource
#include "util/move_only_function.h"  // for move_only_function

#include "BlockingJob.h"  // for BlockingJob
#include "filesystem.h"   // for path

class Control;
class Document;

/**
 * Test if the document may be exported to the given path
 *
 * Returns true if the path is validated. Else errorMsg says why, if there is something to tell.
 */
bool testExportTarget(Document* doc, const fs::path& file, std::string& errorMsg);

/**
 * Before an export which the user asked for writes `files`: asks first if one of them is the file the document was made
 * from, or if some are there which the file chooser did not ask about (all but `chosen`). Calls `go` when it may.
 */
void askBeforeExport(Control* control, const Document& doc, const std::vector<fs::path>& files, const fs::path& chosen,
                     xoj::util::move_only_function<void()> go);

class BaseExportJob: public BlockingJob {
public:
    BaseExportJob(Control* control, const std::string& name);
    /// For an export which has asked for its source before the job was made
    BaseExportJob(Control* control, const std::string& name, OutputSource source);

protected:
    ~BaseExportJob() override;

public:
    void afterRun() override;

protected:
    fs::path filepath;

    /// What is exported. Had when the job is made, in the UI thread, so that no export job can miss the handover
    OutputSource source;

    /**
     * Error message to show to the user
     */
    std::string errorMsg;
};
