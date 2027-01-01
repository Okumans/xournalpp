/*
 * Xournal++
 *
 * A job to export PDF
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include "BaseExportJob.h"  // for BaseExportJob
#include "filesystem.h"     // for path

class Control;

class PdfExportJob: public BaseExportJob {
public:
    PdfExportJob(Control* control, fs::path filepath);
    PdfExportJob(Control* control, OutputSource source, fs::path filepath);

    /// Starts an export the user asked for. Asks first what askBeforeExport() asks.
    static void start(Control* control, fs::path filepath);

protected:
    ~PdfExportJob() override;

public:
    void run() override;
};
