#include "PopplerRelease.h"

#include <atomic>              // for atomic
#include <condition_variable>  // for condition_variable
#include <deque>               // for deque
#include <thread>              // for thread

namespace {
/// Something static may still have a PDF when the program ends. It is not released then
std::atomic<bool> ended{false};

class Releaser {
public:
    Releaser(): thread([this] { run(); }) {}
    ~Releaser() {
        ended = true;
        {
            std::lock_guard lock(this->mutex);
            this->stopped = true;
        }
        this->changed.notify_all();
        this->thread.join();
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

    void run() {
        std::unique_lock lock(this->mutex);
        for (;;) {
            this->changed.wait(lock, [this] { return this->stopped || !this->waiting.empty(); });
            if (this->waiting.empty()) {
                return;
            }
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
    bool stopped = false;
    std::thread thread;  ///< The last one: it uses the others
};

Releaser& releaser() {
    static Releaser instance;
    return instance;
}
}  // namespace

void xoj::popplerapi::releaseLater(std::function<void()> release, std::shared_ptr<std::mutex> mutex) {
    if (!ended) {
        releaser().add(std::move(release), std::move(mutex));
    }
}

void xoj::popplerapi::finishReleases() {
    if (!ended) {
        releaser().finish();
    }
}
