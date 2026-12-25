/*
 * Xournal++
 *
 * Thread-safe liveness flag & token for async/UI callbacks
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <atomic>
#include <memory>
#include <utility>

#include "util/Util.h"  // for execInUiThread

namespace xoj::util {
inline namespace raii {

/**
 * Copyable handle returned by AliveFlag::token() to test whether the owning object is still alive.
 * Thread-safe for concurrent reads (e.g. from background/UI-dispatched callbacks) against AliveFlag::invalidate()
 * or ~AliveFlag().
 */
class AliveToken final {
public:
    AliveToken() noexcept = default;
    explicit AliveToken(std::shared_ptr<const std::atomic<bool>> flag) noexcept: flag(std::move(flag)) {}

    [[nodiscard]] bool isAlive() const noexcept { return flag != nullptr && flag->load(std::memory_order_acquire); }
    explicit operator bool() const noexcept { return isAlive(); }

    /**
     * @return `fn`, which does nothing once the owner is gone. For every callback which may come back late and
     * captures the owner: those of dialogs, message boxes and popovers.
     */
    template <class Fn>
    [[nodiscard]] auto bind(Fn fn) const {
        return [alive = *this, fn = std::move(fn)](auto&&... args) mutable {
            if (alive) {
                fn(std::forward<decltype(args)>(args)...);
            }
        };
    }

    /// Runs `fn` in the main loop, unless the owner is gone by then
    template <class Fn>
    void post(Fn fn) const {
        Util::execInUiThread(bind(std::move(fn)));
    }

private:
    std::shared_ptr<const std::atomic<bool>> flag;
};

/**
 * RAII liveness flag owned by an object whose async/UI callbacks may outlive it.
 * Automatically marks itself dead on destruction or explicit invalidate()/reset().
 */
class AliveFlag final {
public:
    AliveFlag(): flag(std::make_shared<std::atomic<bool>>(true)) {}
    ~AliveFlag() { invalidate(); }

    AliveFlag(const AliveFlag&) = delete;
    AliveFlag& operator=(const AliveFlag&) = delete;
    AliveFlag(AliveFlag&&) = delete;
    AliveFlag& operator=(AliveFlag&&) = delete;

    [[nodiscard]] AliveToken token() const noexcept { return AliveToken{flag}; }

    /// See AliveToken
    template <class Fn>
    [[nodiscard]] auto bind(Fn fn) const {
        return token().bind(std::move(fn));
    }
    template <class Fn>
    void post(Fn fn) const {
        token().post(std::move(fn));
    }

    [[nodiscard]] bool isAlive() const noexcept { return flag != nullptr && flag->load(std::memory_order_acquire); }

    void invalidate() noexcept {
        if (flag) {
            flag->store(false, std::memory_order_release);
        }
    }

    void reset() {
        invalidate();
        flag = std::make_shared<std::atomic<bool>>(true);
    }

private:
    std::shared_ptr<std::atomic<bool>> flag;
};

}  // namespace raii
}  // namespace xoj::util
