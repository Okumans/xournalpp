#include "SidebarTabs.h"

#include <algorithm>  // for any_of, upper_bound
#include <utility>    // for move

auto SidebarTabs::add(SidebarTab spec) -> std::optional<xoj::util::Registration> {
    if (spec.id.empty() ||
        std::any_of(tabs.begin(), tabs.end(), [&](const auto& present) { return present->id == spec.id; })) {
        return std::nullopt;
    }
    const auto tab = std::make_shared<const SidebarTab>(std::move(spec));
    tabs.insert(std::upper_bound(tabs.begin(), tabs.end(), tab,
                                 [](const auto& a, const auto& b) { return a->place < b->place; }),
                tab);
    notify(&SidebarTabListener::tabAdded, *tab);

    return xoj::util::Registration(aliveFlag.bind([this, weak = std::weak_ptr(tab)]() {
        if (const auto present = weak.lock()) {
            remove(present);
        }
    }));
}

void SidebarTabs::remove(const std::shared_ptr<const SidebarTab>& tab) {
    std::erase(tabs, tab);
    notify(&SidebarTabListener::tabRemoved, *tab);
}

auto SidebarTabs::listen(SidebarTabListener& listener) -> xoj::util::Registration {
    listeners.push_back(&listener);
    return xoj::util::Registration(aliveFlag.bind([this, l = &listener]() { std::erase(listeners, l); }));
}

void SidebarTabs::notify(void (SidebarTabListener::*message)(const SidebarTab&), const SidebarTab& tab) {
    for (SidebarTabListener* listener: listeners) {
        (listener->*message)(tab);
    }
}
