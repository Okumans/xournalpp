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

class BaseExportJob: public BlockingJob {
public:
    BaseExportJob(Control* control, const std::string& name);

protected:
    ~BaseExportJob() override;

public:
    void afterRun() override;

protected:
    fs::path filepath;

    /**
     * Error message to show to the user
     */
    std::string errorMsg;
};
