#include "Ids.h"

#include <atomic>  // for atomic
#include <mutex>   // for mutex, lock_guard
#include <random>  // for mt19937_64, random_device

PageId newPageId() {
    // Pages are also made by jobs in other threads
    static std::mutex mutex;
    static std::mt19937_64 engine{std::random_device{}()};
    std::lock_guard lock(mutex);
    PageId id = PageId::NONE;
    while (id == PageId::NONE) {
        id = PageId{engine()};
    }
    return id;
}

// Layers and elements are counted, without a lock: there are many, and their ids do not leave the program

LayerId newLayerId() {
    static std::atomic<uint64_t> last = 0;
    return LayerId{last.fetch_add(1, std::memory_order_relaxed) + 1};
}

ElementId newElementId() {
    static std::atomic<uint64_t> last = 0;
    return ElementId{last.fetch_add(1, std::memory_order_relaxed) + 1};
}
