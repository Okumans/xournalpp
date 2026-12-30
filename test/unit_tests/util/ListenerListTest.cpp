/*
 * Xournal++
 *
 * Listeners which come and go while they are told something
 *
 * @license GNU GPLv2 or later
 */

#include <functional>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include "control/commands/CommandRegistry.h"
#include "gui/sidebar/SidebarTabs.h"
#include "model/DocumentHandler.h"
#include "model/DocumentListener.h"
#include "util/ListenerList.h"

namespace {
struct Named {
    std::string name;
    std::function<void()> then = [] {};
};
using List = xoj::util::ListenerList<Named>;

std::string tell(List& list) {
    std::string told;
    list.tell([&told](Named& n) {
        told += n.name;
        n.then();
    });
    return told;
}
}  // namespace

TEST(ListenerListTest, oneWhichGoesIsNotToldAnyMore) {
    List list;
    Named a{"a"}, b{"b"}, c{"c"}, d{"d"};
    for (Named* n: {&a, &b, &c, &d}) {
        list.add(n);
    }
    b.then = [&] {
        list.remove(&a);  // was told
        list.remove(&b);  // is being told
        list.remove(&c);  // would be next
    };
    EXPECT_EQ(tell(list), "abd");
    EXPECT_EQ(tell(list), "d");
}

TEST(ListenerListTest, oneWhichComesHearsOfTheNextThing) {
    List list;
    Named a{"a"}, b{"b"};
    std::vector<std::unique_ptr<Named>> more;
    list.add(&a);
    list.add(&b);
    a.then = [&] {
        for (int i = 0; more.size() < 50 && i < 50; ++i) {  // The list needs another place in memory
            list.add(more.emplace_back(std::make_unique<Named>(Named{"x"})).get());
        }
    };
    EXPECT_EQ(tell(list), "ab");
    EXPECT_EQ(tell(list), "ab" + std::string(50, 'x'));
}

/// As the sidebar does when it gets another tab
TEST(ListenerListTest, oneWhichGoesAndComesAgainIsToldOnce) {
    List list;
    int told = 0;
    Named a{"a"}, b{"b"};
    list.add(&a);
    list.add(&b);
    a.then = [&] {
        if (++told < 100) {  // Without end otherwise
            list.remove(&a);
            list.add(&a);
        }
    };
    EXPECT_EQ(tell(list), "ab");
    EXPECT_EQ(tell(list), "ba");
}

namespace {
/// Writes over the part of the stack which was used just before
[[gnu::noinline]] void useTheStack() {
    volatile char used[4096];
    for (volatile char& c: used) {
        c = 0;
    }
}
}  // namespace

/// Without the end of its round, the list would go on writing to where the round was
TEST(ListenerListTest, aListenerWhichThrowsEndsItsRound) {
    auto list = std::make_unique<List>();
    Named a{"a"}, b{"b"};
    list->add(&a);
    list->add(&b);
    int round = 0;
    a.then = [&] {
        if (++round == 2) {
            throw std::runtime_error("broken");
        }
        if (round == 1) {
            EXPECT_THROW(tell(*list), std::runtime_error);
            useTheStack();
            list.reset();
        }
    };
    EXPECT_EQ(tell(*list), "a") << "the outer round knows that the list is gone";

    list = std::make_unique<List>();
    list->add(&a);
    list->add(&b);
    round = 1;
    EXPECT_THROW(tell(*list), std::runtime_error);
    list->remove(&b);
    EXPECT_EQ(tell(*list), "a");
}

TEST(ListenerListTest, aRoundInsideOfARound) {
    List list;
    Named a{"a"}, b{"b"}, c{"c"};
    for (Named* n: {&a, &b, &c}) {
        list.add(n);
    }
    std::string inner;
    bool first = true;
    a.then = [&] {
        if (std::exchange(first, false)) {
            inner = tell(list);
        }
    };
    b.then = [&] { list.remove(&b); };
    EXPECT_EQ(tell(list), "ac");
    EXPECT_EQ(inner, "abc");
    EXPECT_EQ(tell(list), "ac");
}

TEST(ListenerListTest, theListItselfGoes) {
    auto list = std::make_unique<List>();
    Named a{"a"}, b{"b"};
    list->add(&a);
    list->add(&b);
    bool first = true;
    a.then = [&] {
        if (std::exchange(first, false)) {
            tell(*list);
        } else {
            list.reset();
        }
    };
    EXPECT_EQ(tell(*list), "a");
}

namespace {
struct Page final: DocumentListener {
    Page(DocumentHandler& handler, std::function<void()> then): then(std::move(then)) { registerListener(&handler); }
    void pageChanged(size_t) override {
        ++heard;
        const auto run = then;  // It may take this away
        run();
    }
    std::function<void()> then;
    int heard = 0;
};
}  // namespace

/// Such as a panel of the sidebar which a plugin takes away
TEST(ListenerListTest, listenersOfTheDocumentComeAndGo) {
    DocumentHandler handler;
    std::vector<std::unique_ptr<Page>> pages;
    const auto nothing = [] {};
    Page first(handler, nothing);
    auto going = std::make_unique<Page>(handler, nothing);
    going->then = [&] {
        pages.erase(pages.begin());  // would be next
        for (int i = 0; i < 40; ++i) {
            pages.push_back(std::make_unique<Page>(handler, nothing));
        }
        const auto itself = std::move(going);
    };
    for (int i = 0; i < 3; ++i) {
        pages.push_back(std::make_unique<Page>(handler, nothing));
    }
    handler.firePageChanged(0);
    EXPECT_FALSE(going);
    EXPECT_EQ(first.heard, 1);
    for (size_t i = 0; i < pages.size(); ++i) {
        EXPECT_EQ(pages[i]->heard, i < 2 ? 1 : 0) << "those which came were not told";
    }
}

namespace {
struct Tabs final: SidebarTabListener {
    void tabAdded(const SidebarTab&) override { ++heard; }
    void tabRemoved(const SidebarTab&) override {}
    int heard = 0;
};
struct GoingTabs final: SidebarTabListener {
    void tabAdded(const SidebarTab&) override { registration.reset(); }
    void tabRemoved(const SidebarTab&) override {}
    xoj::util::Registration registration;
};
}  // namespace

TEST(ListenerListTest, aListenerOfTheTabsGoes) {
    SidebarTabs tabs;
    GoingTabs going;
    Tabs next;
    Tabs last;
    going.registration = tabs.listen(going);
    const auto registration = tabs.listen(next);
    const auto another = tabs.listen(last);
    const auto a = tabs.add({"a", "a", "icon", {}, {}});
    EXPECT_EQ(next.heard, 1);
    EXPECT_EQ(last.heard, 1);
}
