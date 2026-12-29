#include "AppEvents.h"

#include <algorithm>  // for min
#include <utility>    // for move, exchange
#include <vector>     // for vector

#include "model/XojPage.h"  // for XojPage
#include "util/Assert.h"    // for xoj_assert

using namespace xoj::events;

AppEvents::AppEvents(Host host):
        host(std::move(host)), mainThread(std::this_thread::get_id()), entries(std::make_shared<Entries>()) {}

AppEvents::~AppEvents() { close(); }

void AppEvents::close() {
    std::deque<Call> dropped;
    {
        std::lock_guard lock(mutex);
        closed = true;
        pending = {};
        source.cancel();
    }
    dropped.swap(calls);
}

auto AppEvents::subscribe(std::function<void(const ChangeSet&)> callback) -> xoj::util::Registration {
    return add({std::nullopt, {std::move(callback), {}}});
}

auto AppEvents::subscribe(Event event, Subscriber subscriber) -> xoj::util::Registration {
    return add({event, std::move(subscriber)});
}

auto AppEvents::add(Entry entry) -> xoj::util::Registration {
    std::lock_guard lock(mutex);
    const uint64_t id = ++lastId;
    entries->emplace(id, std::make_shared<Entry>(std::move(entry)));
    // The registration may outlive this object, and the entries with it
    return xoj::util::Registration([this, weak = std::weak_ptr<Entries>(entries), id]() {
        if (auto all = weak.lock()) {
            std::shared_ptr<Entry> gone;  // Destroyed without the lock
            std::lock_guard lock(mutex);
            if (auto it = all->find(id); it != all->end()) {
                gone = std::move(it->second);
                all->erase(it);
            }
        }
    });
}

bool AppEvents::hasSubscribers() const { return !entries->empty(); }

void AppEvents::noteEdited(const PageRef& page) {
    if (!page) {
        return;
    }
    page->raiseRevision();
    std::lock_guard lock(mutex);
    if (!closed && hasSubscribers()) {
        record(Event::PAGES_EDITED, page);
    }
}

void AppEvents::noteSetting(const std::string& plugin, const std::string& name, const std::string& from) {
    std::lock_guard lock(mutex);
    if (!closed && hasSubscribers()) {
        const auto [changes, isFirst] = pending.set.settings.try_emplace(plugin);
        changes->second.names.insert(name);
        if (isFirst) {
            changes->second.origin = from;
        } else if (changes->second.origin != from) {
            changes->second.origin.clear();
        }
        record(Event::SETTINGS, nullptr);
    }
}

void AppEvents::note(Event event) {
    xoj_assert(event != Event::PAGES_EDITED && event != Event::SETTINGS);
    std::lock_guard lock(mutex);
    if (!closed && hasSubscribers()) {
        record(event, nullptr);
    }
}

void AppEvents::record(Event event, const PageRef& page) {
    const bool here = std::this_thread::get_id() == mainThread;
    const std::string& from = here ? origin : std::string();
    const bool edit = event == Event::DOCUMENT_REPLACED || event == Event::PAGE_LIST || event == Event::PAGES_EDITED;

    auto& merged = edit ? pending.editOrigin : pending.otherOrigin;
    if (!merged) {
        merged = from;
    } else if (*merged != from) {
        merged = std::string();
    }
    if (here && current != 0) {
        pending.causers.insert(current);
    } else if (edit) {
        pending.userEdit = true;
    }

    switch (event) {
        case Event::DOCUMENT_REPLACED:
            pending.set.documentReplaced = true;
            break;
        case Event::PAGE_LIST:
            pending.set.pageList = true;
            break;
        case Event::PAGES_EDITED:
            if (pending.pages.insert(page.get()).second) {
                pending.set.editedPages.push_back(page);
            }
            break;
        case Event::SELECTION:
            pending.set.selection = true;
            break;
        case Event::CURRENT_PAGE:
            pending.set.currentPage = true;
            break;
        case Event::TOOL:
            pending.set.tool = true;
            break;
        case Event::SAVED:
            pending.set.saved = true;
            break;
        case Event::SETTINGS:
            break;  // See noteSetting()
    }
    pending.empty = false;
    schedule();
}

void AppEvents::schedule(unsigned delayMs) {
    if (closed || waiting || source) {
        return;
    }
    const auto callback = +[](gpointer self) { return static_cast<AppEvents*>(self)->run(); };
    source = delayMs == 0 ? g_idle_add(callback, this) : g_timeout_add(delayMs, callback, this);
}

void AppEvents::beginRound() {
    Pending round;
    std::vector<std::pair<uint64_t, std::shared_ptr<Entry>>> all;
    std::vector<std::shared_ptr<Entry>> stopped;
    {
        std::lock_guard lock(mutex);
        round = std::exchange(pending, {});
        depth = round.userEdit || round.causers.empty() ? 0 : depth + 1;
        if (depth >= MAX_ROUNDS) {
            for (uint64_t id: round.causers) {
                if (auto it = entries->find(id); it != entries->end() && it->second->event) {
                    stopped.push_back(std::move(it->second));
                    entries->erase(it);
                }
            }
            depth = 0;
        }
        all.assign(entries->begin(), entries->end());
    }
    for (const auto& entry: stopped) {
        if (entry->subscriber.stopped) {
            entry->subscriber.stopped();
        }
    }
    if (round.empty) {
        return;
    }

    ChangeSet& set = round.set;
    set.origin = round.editOrigin ? *round.editOrigin : round.otherOrigin.value_or("");
    const std::vector<PageRef> pages = std::move(set.editedPages);
    size_t begin = 0;
    size_t group = 0;
    do {
        auto part = std::make_shared<ChangeSet>();
        if (group == 0) {
            *part = set;
        }
        part->origin = set.origin;
        const size_t end = std::min(pages.size(), begin + PAGES_PER_GROUP);
        part->editedPages.assign(pages.begin() + static_cast<ptrdiff_t>(begin),
                                 pages.begin() + static_cast<ptrdiff_t>(end));

        for (const auto& [id, entry]: all) {
            if (!entry->event) {
                calls.push_back({part, id, entry, group});
            }
        }
        for (size_t i = 0; i < EVENT_COUNT; ++i) {
            const auto event = static_cast<Event>(i);
            if (!part->has(event)) {
                continue;
            }
            for (const auto& [id, entry]: all) {
                if (entry->event == event) {
                    calls.push_back({part, id, entry, group});
                }
            }
        }
        begin = end;
        ++group;
    } while (begin < pages.size());
}

auto AppEvents::run() -> gboolean {
    {
        std::lock_guard lock(mutex);
        source.consume();  // So that a new one can be made
        if (closed || running) {
            return G_SOURCE_REMOVE;  // The run which is telling schedules the next one
        }
    }
    auto holdBack = [this]() {
        if (host.isBlocked && host.isBlocked()) {
            {
                std::lock_guard lock(mutex);
                waiting = true;
            }
            host.whenUnblocked(aliveFlag.bind([this]() {
                std::lock_guard lock(mutex);
                waiting = false;
                schedule();
            }));
            return true;
        }
        if (host.isBusy && host.isBusy()) {
            std::lock_guard lock(mutex);
            schedule(BUSY_POLL_MS);
            return true;
        }
        return false;
    };
    if (holdBack()) {
        return G_SOURCE_REMOVE;
    }

    if (calls.empty()) {
        beginRound();
    }
    if (!calls.empty()) {
        const size_t group = calls.front().group;
        while (!calls.empty() && calls.front().group == group) {
            const Call call = std::move(calls.front());
            calls.pop_front();
            {
                std::lock_guard lock(mutex);
                if (!entries->contains(call.id)) {
                    continue;  // Ended since the round began
                }
            }
            current = call.entry->event ? call.id : 0;
            running = true;
            call.entry->subscriber.deliver(*call.set);
            running = false;
            current = 0;
            // A subscriber may have ended all this, or started a job
            {
                std::lock_guard lock(mutex);
                if (closed) {
                    return G_SOURCE_REMOVE;
                }
            }
            if (!calls.empty() && holdBack()) {
                return G_SOURCE_REMOVE;
            }
        }
    }

    std::lock_guard lock(mutex);
    if (!calls.empty() || !pending.empty) {
        schedule();
    }
    return G_SOURCE_REMOVE;
}

AppEvents::Origin::Origin(AppEvents& events, const std::string& id):
        events(events), before(std::exchange(events.origin, id)) {}

AppEvents::Origin::~Origin() { events.origin = std::move(before); }
