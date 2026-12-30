/*
 * Xournal++
 *
 * Who hears of something
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <algorithm>  // for replace
#include <cstddef>    // for size_t
#include <utility>    // for exchange
#include <vector>     // for vector

namespace xoj::util {
/**
 * Listeners may come and go while they are told something, and the list itself may go then. One which goes is not told
 * any more. One which comes hears only of what is told after that, also if it went just before.
 */
template <class Listener>
class ListenerList final {
public:
    ListenerList() = default;
    ListenerList(const ListenerList&) = delete;
    ListenerList& operator=(const ListenerList&) = delete;
    ~ListenerList() {
        for (Round* round = running; round; round = round->outer) {
            round->listGone = true;
        }
    }

    void add(Listener* listener) { listeners.push_back(listener); }
    void remove(Listener* listener) {
        if (running) {
            // The others keep their places until all have been told
            std::replace(listeners.begin(), listeners.end(), listener, static_cast<Listener*>(nullptr));
        } else {
            std::erase(listeners, listener);
        }
    }

    template <class Tell>
    void tell(Tell&& tellOne) {
        Round round(*this);
        // No entry is taken out during a round, so the present ones keep their places
        const size_t count = listeners.size();
        for (size_t i = 0; !round.listGone && i < count; ++i) {
            if (Listener* listener = listeners[i]) {
                tellOne(*listener);
            }
        }
    }

private:
    /// Ends also when a listener throws
    struct Round {
        explicit Round(ListenerList& list): list(list), outer(std::exchange(list.running, this)) {}
        ~Round() {
            if (!listGone) {
                list.running = outer;
                if (!outer) {
                    std::erase(list.listeners, nullptr);
                }
            }
        }
        Round(const Round&) = delete;
        Round& operator=(const Round&) = delete;

        ListenerList& list;
        Round* const outer;
        bool listGone = false;
    };
    std::vector<Listener*> listeners;
    Round* running = nullptr;
};
}  // namespace xoj::util
