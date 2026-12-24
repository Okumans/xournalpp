#include "SettingsListeners.h"

#include <utility>  // for exchange, move
#include <vector>   // for vector

struct SettingsSubscription::State {
    struct Listener {
        SettingsGroup groups;
        SettingsListeners::Callback callback;
    };
    std::map<uint64_t, Listener> listeners;  ///< In the order of subscribing
    uint64_t lastId = 0;
};

SettingsSubscription::SettingsSubscription(std::weak_ptr<State> state, uint64_t id): state(std::move(state)), id(id) {}

SettingsSubscription::SettingsSubscription(SettingsSubscription&& other) noexcept:
        state(std::move(other.state)), id(std::exchange(other.id, 0)) {}

SettingsSubscription& SettingsSubscription::operator=(SettingsSubscription&& other) noexcept {
    if (this != &other) {
        reset();
        state = std::move(other.state);
        id = std::exchange(other.id, 0);
    }
    return *this;
}

SettingsSubscription::~SettingsSubscription() { reset(); }

void SettingsSubscription::reset() {
    if (auto s = state.lock()) {
        s->listeners.erase(id);
    }
    state.reset();
}

SettingsListeners::SettingsListeners(): state(std::make_shared<SettingsSubscription::State>()) {}

SettingsSubscription SettingsListeners::subscribe(SettingsGroup groups, Callback callback) {
    const uint64_t id = ++state->lastId;
    state->listeners.emplace(id, SettingsSubscription::State::Listener{groups, std::move(callback)});
    return SettingsSubscription(state, id);
}

void SettingsListeners::add(SettingsGroup groups) { pending = pending | groups; }

bool SettingsListeners::hasPending() const { return pending != SettingsGroup::None; }

void SettingsListeners::discard() { pending = SettingsGroup::None; }

void SettingsListeners::deliver() {
    const SettingsGroup changed = std::exchange(pending, SettingsGroup::None);
    if (changed == SettingsGroup::None) {
        return;
    }

    std::vector<uint64_t> ids;
    ids.reserve(state->listeners.size());
    for (const auto& [id, listener]: state->listeners) {
        ids.push_back(id);
    }

    for (uint64_t id: ids) {
        const auto it = state->listeners.find(id);
        if (it == state->listeners.end() || !intersects(it->second.groups, changed)) {
            continue;
        }
        const SettingsGroup hit = it->second.groups & changed;
        const auto callback = it->second.callback;  // It may end its own subscription
        callback(hit);
    }
}
