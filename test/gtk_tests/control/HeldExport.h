/*
 * Xournal++
 *
 * An export format for tests: it writes nothing, and ends when the test says so or when it is cancelled
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <memory>
#include <string>
#include <utility>

#include "control/Control.h"
#include "control/exportformat/ExportFormat.h"
#include "control/exportformat/ExportRunner.h"
#include "control/exportformat/ExportTask.h"
#include "control/jobs/ExportParameters.h"
#include "gui/dialog/FileChooserFiltersHelper.h"
#include "util/Registration.h"

#include "ExportStart.h"
#include "filesystem.h"

namespace xoj::test {

class HeldExport final: public xoj::exporting::ExportFormat {
public:
    const char* getId() const override { return "test/held"; }
    const char* getName() const override { return "Held"; }
    const xoj::FileType& getFileType() const override {
        static constexpr xoj::FileType type = {"txt", "text/plain", "Text files"};
        return type;
    }
    xoj::exporting::ExportCapabilities getCapabilities() const override { return {}; }
    std::string run(Control*, const OutputSource&, const fs::path&, const ExportParameters&,
                    ProgressListener&) const override {
        return {};
    }
    void start(Control&, const std::shared_ptr<xoj::exporting::ExportTask>& started) const override {
        task = started;
        started->setCancelHandler([this] { end(xoj::exporting::ExportOutcome::Cancelled); });
    }

    /// The window is blocked from now on
    static std::shared_ptr<HeldExport> begin(Control* control, const fs::path& target) {
        auto format = std::make_shared<HeldExport>();
        format->registration = control->getExports().getFormats().add(format);
        startExport(control, target, exportParameters(control, "test/held"));
        return format;
    }
    void end(xoj::exporting::ExportOutcome outcome, std::string error = {}) const {
        if (const auto ended = std::exchange(task, nullptr)) {
            ended->finish(outcome, std::move(error));
            registration.reset();  // The registry holds this format, and this format the registration
        }
    }

private:
    mutable xoj::util::Registration registration;
    mutable std::shared_ptr<xoj::exporting::ExportTask> task;
};

}  // namespace xoj::test
