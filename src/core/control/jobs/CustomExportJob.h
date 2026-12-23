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

#include <memory>  // for unique_ptr

#include "BaseExportJob.h"  // for BaseExportJob
#include "filesystem.h"     // for path

class Control;
struct ExportParameters;

class CustomExportJob: public BaseExportJob {
public:
    CustomExportJob(Control* control, fs::path output, std::unique_ptr<ExportParameters> params);

protected:
    ~CustomExportJob() override;

public:
    void run() override;

private:
    std::unique_ptr<ExportParameters> parameters;
};
