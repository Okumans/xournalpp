#include "PostponedWhileBusy.h"

#include <utility>  // for move


PostponedWhileBusy::PostponedWhileBusy(std::function<bool()> isBusy, std::function<void()> task,
                                       std::chrono::milliseconds maxDelay, std::chrono::milliseconds interval):
        isBusy(std::move(isBusy)), task(std::move(task)), maxDelay(maxDelay), interval(interval) {}

void PostponedWhileBusy::request() {
    if (this->timer) {
        return;
    }
    if (!this->isBusy()) {
        this->task();
        return;
    }
    this->deadline = g_get_monotonic_time() + std::chrono::microseconds(this->maxDelay).count();
    this->timer = g_timeout_add(
            static_cast<guint>(this->interval.count()),
            +[](gpointer self) -> gboolean { return static_cast<PostponedWhileBusy*>(self)->poll(); }, this);
}

void PostponedWhileBusy::cancel() { this->timer.cancel(); }

gboolean PostponedWhileBusy::poll() {
    if (this->isBusy() && g_get_monotonic_time() < this->deadline) {
        return G_SOURCE_CONTINUE;
    }
    this->timer.consume();
    this->task();
    return G_SOURCE_REMOVE;
}
