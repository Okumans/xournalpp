/*
 * Xournal++
 *
 * For tests: a real export which stops at a chosen step until the test lets it go on
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <atomic>
#include <chrono>
#include <cstddef>
#include <functional>
#include <future>
#include <limits>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "control/exportformat/ExportFormat.h"
#include "control/jobs/ProgressListener.h"
#include "gui/dialog/FileChooserFiltersHelper.h"

#include "filesystem.h"

namespace xoj::test {

/// Writes what another format writes. For one export: a second one does not stop any more
class GatedExport final: public xoj::exporting::ExportFormat {
public:
    /// Before the format has read anything of the document
    static constexpr size_t BEGINNING = 0;
    /// Everything is written, but no file is replaced yet
    static constexpr size_t BEFORE_REPLACING = std::numeric_limits<size_t>::max();

    /// @param step otherwise it stops once so many pages are done
    GatedExport(std::shared_ptr<const ExportFormat> real, size_t step): real(std::move(real)), step(step) {}
    ~GatedExport() override { release(); }

    const char* getId() const override { return "test/gated"; }
    const char* getName() const override { return "Gated"; }
    const xoj::FileType& getFileType() const override { return real->getFileType(); }
    xoj::exporting::ExportCapabilities getCapabilities() const override { return real->getCapabilities(); }
    std::vector<fs::path> getOutputFiles(const OutputSource& source, const fs::path& target,
                                         const ExportParameters& parameters) const override {
        return real->getOutputFiles(source, target, parameters);
    }
    std::string run(Control* control, const OutputSource& source, const fs::path& target,
                    const ExportParameters& parameters, ProgressListener& listener) const override {
        return prepare(control, source, target, parameters, listener)();
    }
    std::function<std::string()> prepare(Control* control, const OutputSource& source, const fs::path& target,
                                         const ExportParameters& parameters,
                                         ProgressListener& listener) const override {
        const auto steps = std::make_shared<Steps>(listener, gate, step);
        return [steps, gate = gate, step = step, work = real->prepare(control, source, target, parameters, *steps)]() {
            if (step == BEGINNING) {
                gate->stop();
            }
            return work();
        };
    }

    bool isHeld() const { return gate->reached; }
    void release() const {
        if (!gate->released.exchange(true)) {
            gate->open.set_value();
        }
    }

private:
    struct Gate {
        std::atomic<bool> reached = false;
        std::atomic<bool> released = false;
        std::promise<void> open;
        std::shared_future<void> opened = open.get_future().share();

        void stop() {
            if (!reached.exchange(true)) {
                opened.wait_for(std::chrono::minutes(2));  // The limit only ends a test which has failed
            }
        }
    };

    class Steps final: public ProgressListener {
    public:
        Steps(ProgressListener& listener, std::shared_ptr<Gate> gate, size_t step):
                listener(listener), gate(std::move(gate)), step(step) {}
        void setMaximumState(size_t max) override { listener.setMaximumState(max); }
        void setCurrentState(size_t state) override {
            listener.setCurrentState(state);
            count();
        }
        void setCurrentState(size_t state, std::string detail) override {
            listener.setCurrentState(state, std::move(detail));
            count();
        }
        bool isCancelled() const override { return listener.isCancelled(); }
        std::string refusalToReplace(const fs::path& file) const override {
            if (step == BEFORE_REPLACING) {
                gate->stop();
            }
            return listener.refusalToReplace(file);
        }
        void markWritten() override { listener.markWritten(); }

    private:
        void count() {
            if (++done == step) {
                gate->stop();
            }
        }
        ProgressListener& listener;
        std::shared_ptr<Gate> gate;
        size_t step;
        size_t done = 0;  ///< In the thread of the export
    };

    std::shared_ptr<const ExportFormat> real;
    size_t step;
    std::shared_ptr<Gate> gate = std::make_shared<Gate>();
};

}  // namespace xoj::test
