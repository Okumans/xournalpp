#include "PopplerRelease.h"

#include <condition_variable>  // for condition_variable
#include <deque>               // for deque
#include <thread>              // for thread

namespace {
/**
 * Never destroyed, and its thread ends with the process: nothing may be made to end in exit(). On Windows a thread
 * waits for the end of exit() if it makes its first static object meanwhile, and exit() must not wait for such a thread
 */
class Releaser {
public:
    Releaser() {
        std::thread([this] { run(); }).detach();
    }
    Releaser(const Releaser&) = delete;
    Releaser& operator=(const Releaser&) = delete;

    void add(std::function<void()> release, std::shared_ptr<std::mutex> pdfMutex) {
        {
            std::lock_guard lock(this->mutex);
            this->waiting.push_back({std::move(release), std::move(pdfMutex)});
        }
        this->changed.notify_all();
    }

    void finish() {
        std::unique_lock lock(this->mutex);
        this->changed.wait(lock, [this] { return this->waiting.empty() && !this->busy; });
    }

private:
    struct Item {
        std::function<void()> release;
        std::shared_ptr<std::mutex> mutex;
    };

    [[noreturn]] void run() {
        std::unique_lock lock(this->mutex);
        for (;;) {
            this->changed.wait(lock, [this] { return !this->waiting.empty(); });
            {
                const Item item = std::move(this->waiting.front());
                this->waiting.pop_front();
                this->busy = true;
                lock.unlock();
                const std::lock_guard pdfLock(*item.mutex);
                item.release();
            }
            lock.lock();
            this->busy = false;
            this->changed.notify_all();
        }
    }

    std::mutex mutex;
    std::condition_variable changed;
    std::deque<Item> waiting;
    bool busy = false;
};

Releaser& releaser() {
    static Releaser& instance = *new Releaser;
    return instance;
}
}  // namespace

void xoj::popplerapi::releaseLater(std::function<void()> release, std::shared_ptr<std::mutex> mutex) {
    releaser().add(std::move(release), std::move(mutex));
}

void xoj::popplerapi::finishReleases() { releaser().finish(); }
