/*
 * Xournal++
 *
 * Something which was added somewhere and is removed again
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <functional>  // for function
#include <utility>     // for exchange, move

namespace xoj::util {
/// Undoes a registration when destroyed. It may outlive the registry it came from: `undo` has to check that.
class Registration {
public:
    Registration() = default;
    explicit Registration(std::function<void()> undo): undo(std::move(undo)) {}
    Registration(Registration&& other) noexcept: undo(std::exchange(other.undo, nullptr)) {}
    Registration& operator=(Registration&& other) noexcept {
        if (this != &other) {
            reset();
            undo = std::exchange(other.undo, nullptr);
        }
        return *this;
    }
    Registration(const Registration&) = delete;
    Registration& operator=(const Registration&) = delete;
    ~Registration() { reset(); }

    void reset() {
        if (auto run = std::exchange(undo, nullptr)) {
            run();
        }
    }

private:
    std::function<void()> undo;
};
}  // namespace xoj::util
