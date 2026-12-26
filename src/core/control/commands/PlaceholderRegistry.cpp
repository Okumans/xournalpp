#include "PlaceholderRegistry.h"

#include <algorithm>  // for find_if
#include <utility>    // for move

auto PlaceholderRegistry::add(std::string id, std::string description) -> std::optional<xoj::util::Registration> {
    if (id.empty() || std::any_of(entries.begin(), entries.end(), [&](const auto& e) { return e->id == id; })) {
        return std::nullopt;
    }
    auto entry = std::make_shared<Placeholder>(Placeholder{std::move(id), std::move(description), ""});
    entries.push_back(entry);
    notify(&PlaceholderListener::placeholderAdded, *entry);

    return xoj::util::Registration(aliveFlag.bind([this, weak = std::weak_ptr<Placeholder>(entry)]() {
        if (auto e = weak.lock()) {
            std::erase(entries, e);
            notify(&PlaceholderListener::placeholderRemoved, *e);
        }
    }));
}

void PlaceholderRegistry::setValue(std::string_view id, std::string value) {
    const auto it = std::find_if(entries.begin(), entries.end(), [&](const auto& e) { return e->id == id; });
    if (it != entries.end()) {
        (*it)->value = std::move(value);
        notify(&PlaceholderListener::placeholderChanged, **it);
    }
}

auto PlaceholderRegistry::listen(PlaceholderListener& listener) -> xoj::util::Registration {
    listeners.push_back(&listener);
    return xoj::util::Registration(aliveFlag.bind([this, l = &listener]() { std::erase(listeners, l); }));
}

void PlaceholderRegistry::notify(void (PlaceholderListener::*message)(const Placeholder&),
                                 const Placeholder& placeholder) {
    for (PlaceholderListener* listener: listeners) {
        (listener->*message)(placeholder);
    }
}
