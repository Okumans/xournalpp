/*
 * Xournal++
 *
 * Functions which hear of something
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <functional>  // for function
#include <memory>      // for shared_ptr, weak_ptr, enable_shared_from_this
#include <utility>     // for move

#include "util/ListenerList.h"  // for ListenerList
#include "util/Registration.h"  // for Registration

namespace xoj::util {
/**
 * A ListenerList of functions, each of which listens until its Registration is destroyed. A function may destroy its
 * own Registration: it and what it keeps live until it returns.
 */
template <class... Args>
class CallbackList final {
public:
    [[nodiscard]] Registration add(std::function<void(Args...)> call) {
        auto entry = std::make_shared<Entry>(std::move(call));
        list->add(entry.get());
        return Registration([weak = std::weak_ptr(list), entry]() {
            if (auto l = weak.lock()) {
                l->remove(entry.get());
            }
        });
    }

    void tell(Args... args) {
        list->tell([&](Entry& entry) {
            const auto keep = entry.shared_from_this();
            keep->call(args...);
        });
    }

private:
    struct Entry: std::enable_shared_from_this<Entry> {
        explicit Entry(std::function<void(Args...)> call): call(std::move(call)) {}
        std::function<void(Args...)> call;
    };
    /// Shared only so that a Registration can tell whether it is still there
    std::shared_ptr<ListenerList<Entry>> list = std::make_shared<ListenerList<Entry>>();
};
}  // namespace xoj::util
