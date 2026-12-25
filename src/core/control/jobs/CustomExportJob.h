/*
 * Xournal++
 *
 * A customized export
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <functional>  // for function
#include <memory>      // for unique_ptr
#include <string>      // for string

#include "BaseExportJob.h"  // for BaseExportJob
#include "filesystem.h"     // for path

class Control;
struct ExportParameters;

class CustomExportJob: public BaseExportJob {
public:
    /// To be constructed in the UI thread, see ExportFormat::prepare()
    CustomExportJob(Control* control, fs::path output, std::unique_ptr<ExportParameters> params);
    CustomExportJob(Control* control, OutputSource source, fs::path output, std::unique_ptr<ExportParameters> params);

    /// Starts an export the user asked for. Asks first if it would replace files which the file chooser did not show.
    static void start(Control* control, fs::path output, std::unique_ptr<ExportParameters> params);

protected:
    ~CustomExportJob() override;

public:
    void run() override;

private:
    std::unique_ptr<ExportParameters> parameters;
    /// What ExportFormat::prepare() left for run()
    std::function<std::string()> write;
};
