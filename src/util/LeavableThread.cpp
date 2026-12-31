#include "util/LeavableThread.h"

#include <mutex>    // for mutex, unique_lock
#include <utility>  // for move
#include <vector>   // for vector

using xoj::util::LeavableThread;

struct LeavableThread::State {
    /// The thread has it, except for workWithout()
    std::mutex usesOwner;
    bool left = false;   ///< Protected by usesOwner
    bool ended = false;  ///< Protected by usesOwner
};

namespace {
/// Those which were left while they worked
class LeftThreads {
public:
    void join() {
        for (;;) {
            std::vector<std::thread> left;
            {
                std::lock_guard lock(this->mutex);
                left.swap(this->threads);
            }
            if (left.empty()) {
                return;
            }
            for (auto& thread: left) {
                thread.join();
            }
        }
    }
    void add(std::thread thread) {
        std::lock_guard lock(this->mutex);
        this->threads.push_back(std::move(thread));
    }

private:
    std::mutex mutex;
    std::vector<std::thread> threads;
};

/// Never destroyed: see joinLeft()
LeftThreads& leftThreads() {
    static LeftThreads& instance = *new LeftThreads;
    return instance;
}
}  // namespace

bool LeavableThread::Owner::workWithout(const std::function<void()>& work) {
    this->state.usesOwner.unlock();
    work();
    this->state.usesOwner.lock();
    return !this->state.left;
}

LeavableThread::~LeavableThread() { leave(); }

void LeavableThread::start(std::function<void(Owner&)> body) {
    leave();
    this->state = std::make_shared<State>();
    this->thread = std::thread([state = this->state, body = std::move(body)]() mutable {
        std::lock_guard lock(state->usesOwner);
        if (!state->left) {
            Owner owner(*state);
            body(owner);
        }
        body = nullptr;
        state->ended = true;
    });
}

void LeavableThread::leave() {
    if (!this->thread.joinable()) {
        return;
    }
    bool ended = false;
    {
        std::lock_guard lock(this->state->usesOwner);
        this->state->left = true;
        ended = this->state->ended;
    }
    if (ended) {
        this->thread.join();
    } else {
        leftThreads().add(std::move(this->thread));
    }
}

void LeavableThread::joinLeft() { leftThreads().join(); }
