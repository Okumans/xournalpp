/*
 * Xournal++
 *
 * A thread which works for a widget, and need not be waited for when the widget goes away
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <functional>  // for function
#include <memory>      // for shared_ptr
#include <thread>      // for thread

namespace xoj::util {

/**
 * The thread says which of its work needs nothing of its owner. leave() waits for the other work only.
 */
class LeavableThread {
    struct State;

public:
    /// What the thread asks about its owner
    class Owner {
    public:
        /// For long work which uses nothing that goes away with the owner.
        /// @return false if the owner has left meanwhile. The thread has to end then, and uses nothing of it any more
        [[nodiscard]] bool workWithout(const std::function<void()>& work);

    private:
        explicit Owner(State& state): state(state) {}
        State& state;
        friend class LeavableThread;
    };

    LeavableThread() = default;
    /// As leave()
    ~LeavableThread();
    LeavableThread(const LeavableThread&) = delete;
    LeavableThread& operator=(const LeavableThread&) = delete;

    /// The body does not begin at all if the thread is left before
    void start(std::function<void(Owner&)> body);
    bool isRunning() const { return this->thread.joinable(); }
    /**
     * Returns when the thread has ended, or does work without the owner. What the thread waits for has to be told to
     * end before. The end of the program waits for the threads which were left.
     */
    void leave();

private:
    std::shared_ptr<State> state;
    std::thread thread;
};
}  // namespace xoj::util
