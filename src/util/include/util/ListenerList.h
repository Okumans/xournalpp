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
#include <vector>     // for vector

namespace xoj::util {
/**
 * Listeners may come and go while they are told something, and the list itself may go then. One which goes is not told
 * any more. One which comes is told too, at the end.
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
        Round round{running};
        running = &round;
        for (size_t i = 0; !round.listGone && i < listeners.size(); ++i) {
            if (Listener* listener = listeners[i]) {
                tellOne(*listener);
            }
        }
        if (round.listGone) {
            return;
        }
        running = round.outer;
        if (!running) {
            std::erase(listeners, nullptr);
        }
    }

private:
    struct Round {
        Round* outer;
        bool listGone = false;
    };
    std::vector<Listener*> listeners;
    Round* running = nullptr;
};
}  // namespace xoj::util
