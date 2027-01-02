/*
 * Xournal++
 *
 * Changes are collected and told once, when the main loop is idle
 *
 * @license GNU GPLv2 or later
 */

#include <functional>
#include <memory>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include <glib.h>
#include <gtest/gtest.h>

#include "control/events/AppEvents.h"
#include "model/XojPage.h"

#ifdef __GLIBC__
#include <malloc.h>
#endif

namespace {
using xoj::events::AppEvents;
using xoj::events::ChangeSet;
using xoj::events::Event;

void pump() {
    while (g_main_context_iteration(nullptr, false)) {}
}

struct Fixture {
    bool blocked = false;
    bool busy = false;
    std::vector<std::function<void()>> waiting;
    std::unique_ptr<AppEvents> events = std::make_unique<AppEvents>(AppEvents::Host{
            [this] { return blocked; }, [this](std::function<void()> f) { waiting.push_back(std::move(f)); },
            [this] { return busy; }});
    std::vector<ChangeSet> got;
    xoj::util::Registration all = events->subscribe([this](const ChangeSet& c) { got.push_back(c); });
    PageRef page = std::make_shared<XojPage>(100, 100);

    void unblock() {
        blocked = false;
        for (auto& f: std::exchange(waiting, {})) {
            f();
        }
    }
};

std::vector<PageRef> pages(size_t n) {
    std::vector<PageRef> out;
    for (size_t i = 0; i < n; ++i) {
        out.push_back(std::make_shared<XojPage>(100, 100));
    }
    return out;
}

TEST(AppEvents, collectsAndTellsOnceWhenIdle) {
    Fixture f;
    f.events->noteEdited(f.page);
    f.events->noteEdited(f.page);
    f.events->note(Event::TOOL);
    EXPECT_TRUE(f.got.empty()) << "not at once";
    pump();
    ASSERT_EQ(f.got.size(), 1U);
    EXPECT_EQ(f.got[0].editedPages, std::vector<PageRef>{f.page});
    EXPECT_TRUE(f.got[0].tool);
    EXPECT_FALSE(f.got[0].pageList);
    EXPECT_EQ(f.got[0].origin, "");
}

/// For whoever hears of both later, as one
TEST(AppEvents, aSetTakesInWhatHappenedAfterIt) {
    const auto some = pages(3);
    ChangeSet first;
    first.editedPages = {some[1], some[0]};
    first.tool = true;
    first.settings["a"] = {{"x"}, "a"};
    first.settings["b"] = {{"x"}, "b"};
    first.origin = "a";
    ChangeSet later;
    later.editedPages = {some[2], some[1]};
    later.pageList = true;
    later.saved = true;
    later.settings["a"] = {{"y"}, "a"};
    later.settings["b"] = {{"x"}, ""};
    later.settings["c"] = {{"z"}, "c"};
    later.origin = "a";
    first.add(later);
    EXPECT_EQ(first.editedPages, (std::vector<PageRef>{some[1], some[0], some[2]}));
    EXPECT_TRUE(first.tool && first.pageList && first.saved);
    EXPECT_FALSE(first.documentReplaced || first.selection || first.currentPage);
    EXPECT_EQ(first.settings["a"].names, (std::set<std::string>{"x", "y"}));
    EXPECT_EQ(first.settings["a"].origin, "a");
    EXPECT_EQ(first.settings["b"].origin, "") << "the user changed it, too";
    EXPECT_EQ(first.settings["c"].origin, "c");
    EXPECT_EQ(first.origin, "a");
    first.add(ChangeSet{});
    EXPECT_EQ(first.origin, "") << "of several";
}

TEST(AppEvents, raisesTheRevisionAtOnceAlsoWithoutSubscribers) {
    Fixture f;
    f.all.reset();
    const auto before = f.page->getRevision();
    f.events->noteEdited(f.page);
    EXPECT_EQ(f.page->getRevision(), before + 1);
    f.events->noteEdited(f.page);
    EXPECT_EQ(f.page->getRevision(), before + 2);
}

TEST(AppEvents, tellsTheKindsInTheirOrder) {
    Fixture f;
    std::vector<std::string> order;
    std::vector<xoj::util::Registration> subscriptions;
    const std::vector<std::pair<Event, std::string>> kinds = {{Event::SAVED, "saved"},
                                                              {Event::TOOL, "tool"},
                                                              {Event::CURRENT_PAGE, "current"},
                                                              {Event::SELECTION, "selection"},
                                                              {Event::PAGES_EDITED, "pages"},
                                                              {Event::PAGE_LIST, "list"},
                                                              {Event::DOCUMENT_REPLACED, "replaced"}};
    for (const auto& [event, name]: kinds) {
        subscriptions.push_back(
                f.events->subscribe(event, {[&order, n = name](const ChangeSet&) { order.push_back(n); }, {}}));
    }
    for (const auto& [event, name]: kinds) {
        if (event == Event::PAGES_EDITED) {
            f.events->noteEdited(f.page);
        } else {
            f.events->note(event);
        }
    }
    pump();
    EXPECT_EQ(order, (std::vector<std::string>{"replaced", "list", "pages", "selection", "current", "tool", "saved"}));
}

TEST(AppEvents, tellsManyPagesInGroupsOnePerIdleRound) {
    Fixture f;
    const auto many = pages(45);
    f.events->note(Event::DOCUMENT_REPLACED);
    for (const auto& p: many) {
        f.events->noteEdited(p);
    }
    std::vector<size_t> sizes;
    while (g_main_context_iteration(nullptr, false)) {
        if (f.got.size() > sizes.size()) {
            ASSERT_EQ(f.got.size(), sizes.size() + 1) << "one group per round";
            sizes.push_back(f.got.back().editedPages.size());
        }
    }
    EXPECT_EQ(sizes, (std::vector<size_t>{20, 20, 5}));
    EXPECT_TRUE(f.got[0].documentReplaced);
    EXPECT_FALSE(f.got[1].documentReplaced);
}

TEST(AppEvents, tellsNothingWhileBlockedOrBusy) {
    Fixture f;
    f.blocked = true;
    f.events->noteEdited(f.page);
    pump();
    f.events->note(Event::SAVED);
    pump();
    EXPECT_TRUE(f.got.empty());
    EXPECT_EQ(f.waiting.size(), 1U) << "one waiter, however much is noted";
    f.unblock();
    pump();
    EXPECT_EQ(f.got.size(), 1U);

    f.busy = true;
    f.events->note(Event::SAVED);
    for (int i = 0; i < 5; ++i) {
        g_main_context_iteration(nullptr, true);
    }
    EXPECT_EQ(f.got.size(), 1U) << "a gesture runs";
    f.busy = false;
    while (f.got.size() < 2) {
        g_main_context_iteration(nullptr, true);
    }
    EXPECT_TRUE(f.got.back().saved);
}

TEST(AppEvents, aSubscriberWhichRunsAMainLoopIsNotEnteredAgain) {
    Fixture f;
    int depth = 0;
    int calls = 0;
    auto s = f.events->subscribe(Event::TOOL, {[&](const ChangeSet&) {
                                                   EXPECT_EQ(++depth, 1);
                                                   if (++calls == 1) {
                                                       f.events->note(Event::TOOL);
                                                       pump();
                                                   }
                                                   --depth;
                                               },
                                               {}});
    f.events->note(Event::TOOL);
    pump();
    EXPECT_EQ(calls, 2);
}

TEST(AppEvents, stopsInTheMiddleOfADeliveryWhichStartsAJob) {
    Fixture f;
    int second = 0;
    auto a = f.events->subscribe(Event::TOOL, {[&](const ChangeSet&) { f.blocked = true; }, {}});
    auto b = f.events->subscribe(Event::TOOL, {[&](const ChangeSet&) { ++second; }, {}});
    f.events->note(Event::TOOL);
    pump();
    EXPECT_EQ(second, 0);
    f.unblock();
    pump();
    EXPECT_EQ(second, 1);
}

TEST(AppEvents, subscribersMayEndThemselvesAndOthersWhileTold) {
    Fixture f;
    int self = 0;
    int other = 0;
    int late = 0;
    xoj::util::Registration a;
    xoj::util::Registration b;
    xoj::util::Registration c;
    a = f.events->subscribe(Event::TOOL, {[&](const ChangeSet&) {
                                              ++self;
                                              a.reset();
                                              b.reset();
                                              c = f.events->subscribe(Event::TOOL,
                                                                      {[&](const ChangeSet&) { ++late; }, {}});
                                          },
                                          {}});
    b = f.events->subscribe(Event::TOOL, {[&](const ChangeSet&) { ++other; }, {}});
    f.events->note(Event::TOOL);
    pump();
    f.events->note(Event::TOOL);
    pump();
    EXPECT_EQ(self, 1);
    EXPECT_EQ(other, 0);
    EXPECT_EQ(late, 1) << "only what was noted after it subscribed";
}

TEST(AppEvents, stopsASubscriberWhichAnswersItselfForEver) {
    Fixture f;
    int calls = 0;
    int stopped = 0;
    auto s = f.events->subscribe(Event::PAGES_EDITED, {[&](const ChangeSet&) {
                                                           ++calls;
                                                           f.events->noteEdited(f.page);
                                                       },
                                                       [&] { ++stopped; }});
    f.events->noteEdited(f.page);
    pump();
    EXPECT_EQ(calls, AppEvents::MAX_ROUNDS);
    EXPECT_EQ(stopped, 1);
    f.events->noteEdited(f.page);
    pump();
    EXPECT_EQ(calls, AppEvents::MAX_ROUNDS) << "stays stopped";
}

TEST(AppEvents, stopsTwoWhichAnswerEachOther) {
    Fixture f;
    int calls = 0;
    int stopped = 0;
    auto first = f.events->subscribe(Event::PAGES_EDITED, {[&](const ChangeSet&) {
                                                               ++calls;
                                                               f.events->note(Event::TOOL);
                                                           },
                                                           [&] { ++stopped; }});
    auto second = f.events->subscribe(Event::TOOL, {[&](const ChangeSet&) {
                                                        ++calls;
                                                        f.events->noteEdited(f.page);
                                                    },
                                                    [&] { ++stopped; }});
    f.events->noteEdited(f.page);
    pump();
    EXPECT_LE(calls, AppEvents::MAX_ROUNDS + 1);
    EXPECT_EQ(stopped, 1) << "one of them is enough to end it";
}

TEST(AppEvents, anEditOfTheUserStartsTheCountAgain) {
    Fixture f;
    int calls = 0;
    int stopped = 0;
    auto s = f.events->subscribe(Event::PAGES_EDITED, {[&](const ChangeSet&) {
                                                           // Answers each edit of the user twice
                                                           if (++calls % 3 != 0) {
                                                               f.events->noteEdited(f.page);
                                                           }
                                                       },
                                                       [&] { ++stopped; }});
    for (int i = 0; i < 20; ++i) {
        f.events->noteEdited(f.page);
        pump();
    }
    EXPECT_EQ(stopped, 0);
    EXPECT_EQ(calls, 60);
}

TEST(AppEvents, namesThePluginWhoseEditsTheyAre) {
    Fixture f;
    {
        AppEvents::Origin origin(*f.events, "one");
        f.events->noteEdited(f.page);
        f.events->note(Event::TOOL);
    }
    f.events->note(Event::CURRENT_PAGE);  // not an edit
    pump();
    EXPECT_EQ(f.got.back().origin, "one");

    {
        AppEvents::Origin origin(*f.events, "one");
        f.events->noteEdited(f.page);
    }
    f.events->noteEdited(f.page);  // the user too
    pump();
    EXPECT_EQ(f.got.back().origin, "");
}

TEST(AppEvents, tellsOnTheMainThreadWhatAnotherThreadNoted) {
    Fixture f;
    std::thread::id told;
    auto s = f.events->subscribe(Event::PAGES_EDITED,
                                 {[&](const ChangeSet&) { told = std::this_thread::get_id(); }, {}});
    std::thread([&] {
        f.events->noteEdited(f.page);
        f.events->note(Event::SAVED);
    }).join();
    EXPECT_TRUE(f.got.empty());
    pump();
    EXPECT_EQ(told, std::this_thread::get_id());
    ASSERT_EQ(f.got.size(), 1U);
    EXPECT_TRUE(f.got[0].saved);
}

TEST(AppEvents, closingWithEventsOutstandingIsClean) {
#ifdef __GLIBC__
    mallopt(M_PERTURB, 0xa5);
#endif
    for (const bool closeFirst: {true, false}) {
        Fixture f;
        f.events->noteEdited(f.page);
        if (closeFirst) {
            f.events->close();
            f.events->noteEdited(f.page);
            pump();
            EXPECT_TRUE(f.got.empty());
        }
        f.events.reset();  // the registration outlives it
        pump();
        EXPECT_TRUE(f.got.empty());
    }
    Fixture f;  // blocked when it goes
    f.blocked = true;
    f.events->noteEdited(f.page);
    pump();
    f.events.reset();
    f.unblock();
    pump();
    EXPECT_TRUE(f.got.empty());
#ifdef __GLIBC__
    mallopt(M_PERTURB, 0);
#endif
}

}  // namespace
