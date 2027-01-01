/*
 * Xournal++
 *
 * The export formats, in the order in which they are offered
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <functional>  // for function
#include <memory>      // for shared_ptr
#include <string_view>  // for string_view
#include <vector>       // for vector

#include "util/CallbackList.h"  // for CallbackList
#include "util/Registration.h"  // for Registration

#include "ExportFormat.h"

namespace xoj::exporting {

/**
 * Formats may come and go while the program runs. Who shows a list of them keeps its own copy of getFormats(), so that
 * a row keeps meaning the same format; ExportRunner::start() refuses one which has gone meanwhile.
 */
class ExportFormatRegistry {
public:
    using Formats = std::vector<std::shared_ptr<const ExportFormat>>;

    /// With the formats of the application
    ExportFormatRegistry();

    /**
     * Adds a format after the others. It is there as long as the returned value lives; who listens to
     * listenRemoved() is told before it goes.
     * @return an empty Registration, and nothing is added, if there is a format with this id
     */
    [[nodiscard]] xoj::util::Registration add(std::shared_ptr<const ExportFormat> format);

    const Formats& getFormats() const& { return state->formats; }
    Formats getFormats() const&& { return state->formats; }
    /// nullptr if there is no format with this id
    std::shared_ptr<const ExportFormat> find(std::string_view id) const;

    [[nodiscard]] xoj::util::Registration listenRemoved(std::function<void(const ExportFormat&)> removed);

private:
    struct State {
        Formats formats;
        xoj::util::CallbackList<const ExportFormat&> removed;
    };
    /// A Registration may outlive the registry
    std::shared_ptr<State> state = std::make_shared<State>();
};

}  // namespace xoj::exporting
