/*
 * Xournal++
 *
 * Collects what changed and tells it once, when the main loop is idle
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstddef>     // for size_t
#include <cstdint>     // for uint64_t
#include <deque>       // for deque
#include <functional>  // for function
#include <map>         // for map
#include <memory>      // for shared_ptr
#include <mutex>       // for mutex
#include <optional>    // for optional
#include <set>         // for set
#include <string>      // for string
#include <thread>      // for thread::id
#include <unordered_set>

#include "model/PageRef.h"          // for PageRef
#include "util/Registration.h"      // for Registration
#include "util/raii/AliveFlag.h"    // for AliveFlag
#include "util/raii/GSourceURef.h"  // for GSourceURef

#include "ChangeSet.h"

namespace xoj::events {

/**
 * Whoever changes something notes it here, which is cheap. The subscribers are told when the main loop is idle: what
 * happened since the last time, in one ChangeSet. So the change is complete by then, also where it was noted before the
 * document was touched.
 *
 * Every note of an edited page raises the revision of that page, see XojPage::getRevision().
 *
 * A round is all that was noted before it began. Its pages are told in groups of at most PAGES_PER_GROUP, one group per
 * idle round of the main loop; what is noted meanwhile belongs to the next round. Nothing is told while the
 * application is blocked or a gesture runs, and nothing at all after close().
 *
 * A subscriber which makes changes is heard again in the next round. After MAX_ROUNDS rounds in a row which only
 * subscribers started, those which started the last one are unsubscribed and told so.
 *
 * note*() may be called from any thread; everything else is for the thread which made this object, and the subscribers
 * run on it.
 */
class AppEvents final {
public:
    static constexpr size_t PAGES_PER_GROUP = 20;
    static constexpr int MAX_ROUNDS = 8;
    /// How often it is asked whether a gesture ended
    static constexpr unsigned BUSY_POLL_MS = 50;

    struct Host {
        std::function<bool()> isBlocked;  ///< A job has the application
        /// Runs the function when it is not blocked any more
        std::function<void(std::function<void()>)> whenUnblocked;
        std::function<bool()> isBusy;  ///< A gesture runs
    };

    struct Subscriber {
        std::function<void(const ChangeSet&)> deliver;
        std::function<void()> stopped;  ///< It answered itself too often and is not told any more
    };

    explicit AppEvents(Host host);
    ~AppEvents();
    AppEvents(const AppEvents&) = delete;
    AppEvents& operator=(const AppEvents&) = delete;

    /// For the application itself: gets each whole ChangeSet, before anyone else
    [[nodiscard]] xoj::util::Registration subscribe(std::function<void(const ChangeSet&)> callback);
    /// Gets the ChangeSets which have this kind of change
    [[nodiscard]] xoj::util::Registration subscribe(Event event, Subscriber subscriber);

    /// The content of the page changed
    void noteEdited(const PageRef& page);
    /// A stored setting of the plugin with this id changed. @param from the plugin if it did that, empty: the user
    void noteSetting(const std::string& plugin, const std::string& name, const std::string& from);
    /// Everything but the edit of a page and a setting, see noteEdited() and noteSetting()
    void note(Event event);

    /// Nothing is delivered from now on
    void close();

    /// While this lives, what is noted on this thread is from this plugin
    class Origin final {
    public:
        Origin(AppEvents& events, const std::string& id);
        ~Origin();
        Origin(const Origin&) = delete;
        Origin& operator=(const Origin&) = delete;

    private:
        AppEvents& events;
        std::string before;
    };

private:
    struct Entry {
        std::optional<Event> event;  ///< Empty: all of them
        Subscriber subscriber;
    };
    using Entries = std::map<uint64_t, std::shared_ptr<Entry>>;  ///< By the number of the subscription

    /// What was noted since the last round began
    struct Pending {
        ChangeSet set;
        std::unordered_set<const void*> pages;  ///< Those which set.editedPages has
        std::optional<std::string> editOrigin;  ///< Of the notes of edits, page list and document
        std::optional<std::string> otherOrigin;
        std::set<uint64_t> causers;  ///< The subscriptions whose answer noted something
        bool userEdit = false;       ///< An edit which no subscriber made
        bool empty = true;
    };

    /// One subscriber to be told one group
    struct Call {
        std::shared_ptr<const ChangeSet> set;
        uint64_t id;
        std::shared_ptr<Entry> entry;
        size_t group;
    };

    xoj::util::Registration add(Entry entry);
    bool hasSubscribers() const;
    /// With the lock held
    void record(Event event, const PageRef& page);
    /// With the lock held
    void schedule(unsigned delayMs = 0);
    gboolean run();
    /// Makes the calls of all groups of what is pending
    void beginRound();

    Host host;
    const std::thread::id mainThread;

    mutable std::mutex mutex;  ///< For what follows, up to `source`
    std::shared_ptr<Entries> entries;
    uint64_t lastId = 0;
    Pending pending;
    xoj::util::GSourceURef source;
    bool closed = false;
    bool waiting = false;  ///< For the end of the block, so that nothing else is scheduled

    std::deque<Call> calls;  ///< Of the round which is being told
    int depth = 0;           ///< How many rounds in a row subscribers started
    uint64_t current = 0;    ///< The subscription which is being told, 0: none
    bool running = false;    ///< A subscriber is being told: it may run a main loop itself
    std::string origin;      ///< See Origin
    xoj::util::AliveFlag aliveFlag;
};

}  // namespace xoj::events
