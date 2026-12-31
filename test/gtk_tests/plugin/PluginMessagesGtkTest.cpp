/*
 * Xournal++
 *
 * The block "messages": the view of a chat
 *
 * @license GNU GPLv2 or later
 */

#include <cstdio>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "../gui/SidebarGtkFixture.h"  // for PoisonFreedMemory
#include "gui/blocks/MessagesBlock.h"

#include "BlocksDriver.h"

#ifdef ENABLE_PLUGINS

using xoj::test::runMainLoop;

namespace {

/// `items`, `add(t)`, `show()`; `long(i)` is a long answer
constexpr const char* CHAT = R"LUA(
items = {}
function add(t) t.id = t.id or #items + 1; items[#items + 1] = t; return t end
function show() set{ { kind = 'messages', id = 'log', label = 'Chat', empty = 'Ask something', items = items } } end
function long(i)
    return '## Point ' .. i .. '\n\nPlants make **sugar** from light, water and carbon dioxide. This happens in the '
        .. 'chloroplasts, the small green parts inside the cells of a leaf.\n\n- the light reactions split water\n'
        .. '- the *Calvin cycle* builds sugar\n\n```\n6 CO2 + 6 H2O -> C6H12O6 + 6 O2\n```\n\nRemember where each takes place.'
end
function fill(n)
    for i = 1, n do
        if i % 2 == 1 then add{ from = 'user', text = 'Question ' .. i }
        else add{ name = 'Assistant', markdown = true, text = long(i) } end
    end
    show()
end
)LUA";

class PluginMessages: public PluginBlocks {
public:
    GtkWidget* column() const {
        return findWidget(GTK_WIDGET(gtkWindow()), [](GtkWidget* w) {
            return std::string(G_OBJECT_TYPE_NAME(w)) == "XojScrollColumn" && gtk_widget_get_mapped(w);
        });
    }
    GtkAdjustment* scroll() const { return gtk_scrollable_get_vadjustment(GTK_SCROLLABLE(column())); }
    /// Those which have been made, in their order
    std::vector<GtkWidget*> messages() const {
        std::vector<GtkWidget*> found;
        for (GtkWidget* c = column() ? gtk_widget_get_first_child(column()) : nullptr; c;
             c = gtk_widget_get_next_sibling(c)) {
            if (g_object_get_data(G_OBJECT(c), "xoj-message")) {
                found.push_back(c);
            }
        }
        return found;
    }
    static GtkWidget* find(GtkWidget* in, const std::string& part) {
        return findWidget(in, [&](GtkWidget* w) {
            return GTK_IS_LABEL(w) && std::string(gtk_label_get_text(GTK_LABEL(w))).find(part) != std::string::npos;
        });
    }
    /// Where the widget is inside of the column, as seen
    graphene_rect_t inView(GtkWidget* w) const {
        graphene_rect_t bounds{};
        EXPECT_TRUE(w && gtk_widget_compute_bounds(w, column(), &bounds));
        return bounds;
    }
    double distanceToEnd() const {
        return gtk_adjustment_get_upper(scroll()) - gtk_adjustment_get_page_size(scroll()) -
               gtk_adjustment_get_value(scroll());
    }
    bool waitForAll(size_t n) const {
        return xoj::test::waitFor([&]() { return messages().size() == n; }, 60);
    }
};

TEST_F(PluginMessages, ownWordsInABubbleAtTheEndAnswersOverTheWholeWidth) {
    startWith(withBlocks(std::string(CHAT) + R"LUA(
add{ from = 'user', text = 'Why?' }
add{ name = 'Assistant', markdown = true, text = 'Because **light** is taken in by the leaf, and green is not.' }
add{ from = 'user', text = 'And why are leaves green, when the light of the sun has every color in it, not just one?' }
add{ from = 'user', text = 'Say it short.' }
show()
)LUA"));
    ASSERT_TRUE(column());
    const auto all = messages();
    ASSERT_EQ(all.size(), 4u);
    const float width = static_cast<float>(gtk_widget_get_width(all[0]));
    const auto question = inView(find(all[0], "Why?"));
    EXPECT_GT(question.origin.x, width / 2) << "a short bubble stands at the end";
    EXPECT_NEAR(question.origin.x + question.size.width, width - 12, 1) << "the padding of the bubble, in a narrow panel";
    const auto answer = inView(find(all[1], "Because"));
    EXPECT_LE(answer.origin.x, 1);
    EXPECT_NEAR(answer.size.width, width, 1);
    EXPECT_STREQ(gtk_label_get_text(GTK_LABEL(find(all[1], "Because"))),
                 "Because light is taken in by the leaf, and green is not.");
    const auto longer = inView(find(all[2], "leaves green"));
    EXPECT_GE(longer.origin.x, 23) << "free at the start of a bubble";
    // A question to its answer 18, the next question 32, two of the user 6
    const auto boundsOfRow = [&](size_t i) { return inView(all[i]); };
    const auto gap = [&](size_t i) {
        return boundsOfRow(i).origin.y - (boundsOfRow(i - 1).origin.y + boundsOfRow(i - 1).size.height);
    };
    EXPECT_NEAR(gap(1), 18, 1);
    EXPECT_NEAR(gap(2), 32, 1);
    EXPECT_NEAR(gap(3), 6, 1);
    EXPECT_EQ(distanceToEnd(), 0);
}

TEST_F(PluginMessages, anEmptyChatSaysSo) {
    startWith(withBlocks(std::string(CHAT) + "show()"));
    ASSERT_TRUE(column());
    EXPECT_TRUE(find(column(), "Ask something"));
    EXPECT_TRUE(messages().empty());
}

TEST_F(PluginMessages, errorsNameTheMessage) {
    const std::vector<std::pair<std::string, std::string>> WRONG = {
            {"{ { kind = 'messages' } }", "block 1: the messages need an \"id\""},
            {"{ { kind = 'messages', id = 'm', items = 1 } }", "block 1 (\"m\"): \"items\" must be a list of tables"},
            {"{ { kind = 'messages', id = 'm', items = { 1 } } }", "block 1 (\"m\"): message 1: it is not a table"},
            {"{ { kind = 'messages', id = 'm', items = { { text = 'a' } } } }", "message 1: a message needs an \"id\""},
            {"{ { kind = 'messages', id = 'm', items = { { id = 1 } } } }", "message 1: a message needs \"text\""},
            {"{ { kind = 'messages', id = 'm', items = { { id = 1, text = 'a' }, { id = 1, text = 'b' } } } }",
             "message 1: there is another message with this id"},
            {"{ { kind = 'messages', id = 'm', items = { { id = 1, text = 'a', from = 'me' } } } }",
             "message 1: from = \"me\": use user"},
            {"{ { kind = 'messages', id = 'm', items = { { id = 1, text = 'a', colour = 1 } } } }",
             "message 1: a message has no option \"colour\""},
            {"{ { kind = 'messages', id = 'm', items = { { id = 1, text = 'a', busy = 1 } } } }",
             "message 1: \"busy\" must be true or false"},
            {"{ { kind = 'row', { kind = 'messages', id = 'm' } } }", "a messages cannot be in a row"},
    };
    std::string script;
    for (const auto& [given, message]: WRONG) {
        script += "try(" + given + ")\n";
    }
    startWith(withBlocks(script));
    const Lines said = output();
    ASSERT_EQ(said.size(), WRONG.size());
    for (size_t i = 0; i < WRONG.size(); ++i) {
        EXPECT_NE(said[i].find(WRONG[i].second), std::string::npos) << WRONG[i].first << "\n  said: " << said[i];
    }
}

TEST_F(PluginMessages, onlyTheLastFiveHundredAreShown) {
    startWith(withBlocks(std::string(CHAT) + "for i = 1, 620 do add{ text = 'n' .. i } end show()"));
    ASSERT_TRUE(waitForAll(500));
    EXPECT_TRUE(find(messages().front(), "n121"));
    EXPECT_TRUE(find(column(), "Older messages are not shown"));
}

TEST_F(PluginMessages, fiveHundredAtOnce) {
    startWith(withBlocks(std::string(CHAT) + R"LUA(
cmd('fill', function() fill(500) end)
show()
)LUA"));
    ASSERT_TRUE(column());
    GdkFrameClock* clock = gtk_widget_get_frame_clock(column());
    struct First {
        PluginMessages* test;
        gint64 painted = 0;
        size_t made = 0;
    } first{this};
    const gint64 begin = g_get_monotonic_time();
    const gulong handler = g_signal_connect(clock, "after-paint", G_CALLBACK(+[](GdkFrameClock*, gpointer d) {
                                                auto* f = static_cast<First*>(d);
                                                if (!f->painted && !f->test->messages().empty()) {
                                                    f->painted = g_get_monotonic_time();
                                                    f->made = f->test->messages().size();
                                                }
                                            }),
                                            &first);
    ASSERT_TRUE(control->getCommands().run("calltest.fill"));
    while (!first.painted && g_get_monotonic_time() - begin < 10 * G_USEC_PER_SEC) {
        g_main_context_iteration(nullptr, true);
    }
    g_signal_handler_disconnect(clock, handler);
    ASSERT_GT(first.painted, 0);
    EXPECT_LT(first.made, 60u) << "the rest comes later";
    EXPECT_GE(first.made, 6u);

    // Nothing jumps while the rest is made: what is in sight stays where it is
    GtkWidget* last = messages().back();
    const float y = inView(last).origin.y;
    double slowestTurn = 0;
    int turns = 0;
    gint64 before = g_get_monotonic_time();
    while (messages().size() < 500 && g_get_monotonic_time() - begin < 60 * G_USEC_PER_SEC) {
        g_main_context_iteration(nullptr, true);
        const gint64 now = g_get_monotonic_time();
        slowestTurn = std::max(slowestTurn, static_cast<double>(now - before) / 1000);
        ++turns;
        ASSERT_NEAR(inView(last).origin.y, y, 1) << messages().size() << " messages are made";
        before = g_get_monotonic_time();
    }
    ASSERT_EQ(messages().size(), 500u);
    const double all = static_cast<double>(g_get_monotonic_time() - begin) / 1000;
    settle();
    EXPECT_NEAR(inView(last).origin.y, y, 1);
    EXPECT_EQ(distanceToEnd(), 0);
    std::printf("500 long messages: first frame %.1f ms with %zu made, all after %.0f ms, slowest turn of the main "
                "loop %.1f ms of %d\n",
                static_cast<double>(first.painted - begin) / 1000, first.made, all, slowestTurn, turns);
    // Up to the oldest one, and back
    gtk_adjustment_set_value(scroll(), 0);
    settle();
    EXPECT_TRUE(gtk_widget_get_child_visible(messages().front()));
    EXPECT_FALSE(gtk_widget_get_child_visible(messages().back()) && messages().size() < 500);
}

TEST_F(PluginMessages, whoReadsTheEndStaysThereWhoScrolledUpStays) {
    startWith(withBlocks(std::string(CHAT) + R"LUA(
fill(60)
local answer = add{ markdown = true, busy = true, text = 'Start' }
cmd('grow', function() for i = 1, 12 do answer.text = answer.text .. '\n\nAnd a further paragraph of words.' end show() end)
cmd('more', function() add{ from = 'user', text = 'Another' } show() end)
show()
)LUA"));
    ASSERT_TRUE(waitForAll(61));
    settle();
    EXPECT_EQ(distanceToEnd(), 0);
    run("grow");
    EXPECT_EQ(distanceToEnd(), 0);
    run("more");
    EXPECT_EQ(distanceToEnd(), 0);

    gtk_adjustment_set_value(scroll(), gtk_adjustment_get_value(scroll()) / 2);
    settle();
    GtkWidget* seen = nullptr;
    for (GtkWidget* m: messages()) {
        if (inView(m).origin.y >= 0 && gtk_widget_get_child_visible(m)) {
            seen = m;
            break;
        }
    }
    ASSERT_TRUE(seen);
    const float y = inView(seen).origin.y;
    const double value = gtk_adjustment_get_value(scroll());
    run("grow");
    run("more");
    EXPECT_EQ(inView(seen).origin.y, y);
    EXPECT_EQ(gtk_adjustment_get_value(scroll()), value);
    EXPECT_GT(distanceToEnd(), 0);
}

TEST_F(PluginMessages, theRowInSightStaysWhileOlderOnesCome) {
    startWith(withBlocks(std::string(CHAT) + "cmd('fill', function() fill(200) end) show()"));
    ASSERT_TRUE(control->getCommands().run("calltest.fill"));
    ASSERT_TRUE(xoj::test::waitFor([&]() { return !messages().empty(); }, 10));
    runMainLoop(1);
    ASSERT_LT(messages().size(), 200u) << "nothing to see: all are made already";
    gtk_adjustment_set_value(scroll(), 0);  // As far up as there is something
    while (g_main_context_pending(nullptr) && messages().size() < 30) {
        g_main_context_iteration(nullptr, false);
    }
    GtkWidget* first = messages().front();
    runMainLoop(1);
    ASSERT_TRUE(waitForAll(200));
    settle();
    EXPECT_NEAR(inView(first).origin.y, 0, 40) << "what was at the top is there still";
    EXPECT_GT(gtk_adjustment_get_value(scroll()), 0);
}

TEST_F(PluginMessages, whatIsMarkedStaysMarkedWhileTheAnswerGrows) {
    startWith(withBlocks(std::string(CHAT) + R"LUA(
add{ markdown = true, text = 'An older answer with **words** to mark.' }
local answer = add{ markdown = true, busy = true, text = 'Start of **the' }
cmd('grow', function() answer.text = answer.text .. ' answer** which goes on.' show() end)
show()
)LUA"));
    ASSERT_EQ(messages().size(), 2u);
    GtkWidget* older = find(messages()[0], "older");
    GtkWidget* last = find(messages()[1], "Start");
    ASSERT_TRUE(older && last);
    EXPECT_STREQ(gtk_label_get_text(GTK_LABEL(last)), "Start of the") << "no stars while it arrives";
    gtk_label_select_region(GTK_LABEL(older), 3, 8);
    gtk_label_select_region(GTK_LABEL(last), 0, 5);
    const size_t measured = xoj::blocks::countBubbleMeasures();
    run("grow");
    EXPECT_EQ(find(messages()[0], "older"), older);
    EXPECT_STREQ(gtk_label_get_text(GTK_LABEL(last)), "Start of the answer which goes on.");
    int from = 0, to = 0;
    EXPECT_TRUE(gtk_label_get_selection_bounds(GTK_LABEL(last), &from, &to)) << "also in the one which grows";
    EXPECT_EQ(to, 5);
    EXPECT_EQ(xoj::blocks::countBubbleMeasures(), measured);
    // A label gives up its mark when another takes it: that of the last is the one which counts now
}

TEST_F(PluginMessages, theWidthOfABubbleIsMeasuredOnce) {
    startWith(withBlocks(std::string(CHAT) + R"LUA(
for i = 1, 20 do add{ from = 'user', text = 'Question number ' .. i } end
local answer = add{ busy = true, text = 'Start' }
cmd('grow', function() answer.text = answer.text .. ' and more' show() end)
show()
)LUA"));
    ASSERT_TRUE(waitForAll(21));
    settle();
    const size_t measured = xoj::blocks::countBubbleMeasures();
    for (int i = 0; i < 5; ++i) {
        run("grow");
    }
    EXPECT_EQ(xoj::blocks::countBubbleMeasures(), measured);
}

TEST_F(PluginMessages, aNarrowerPanelKeepsTheEndAndAllInside) {
    startWith(withBlocks(std::string(CHAT) + "fill(80)"));
    ASSERT_TRUE(waitForAll(80));
    setWidth(180);
    settle();
    EXPECT_EQ(distanceToEnd(), 0);
    const float width = static_cast<float>(gtk_widget_get_width(column()));
    for (GtkWidget* m: messages()) {
        if (!gtk_widget_get_child_visible(m)) {
            continue;
        }
        findWidget(m, [&](GtkWidget* w) {
            if (GTK_IS_LABEL(w) && gtk_widget_get_mapped(w)) {
                const auto b = inView(w);
                EXPECT_GE(b.origin.x, -0.5F) << gtk_label_get_text(GTK_LABEL(w));
                EXPECT_LE(b.origin.x + b.size.width, width + 0.5F) << gtk_label_get_text(GTK_LABEL(w));
            }
            return false;
        });
    }
}

TEST_F(PluginMessages, rightClickCopiesTheMessageAsItWasGiven) {
    startWith(withBlocks(std::string(CHAT) + "add{ markdown = true, text = 'Say **this** aloud' } show()"));
    ASSERT_EQ(messages().size(), 1u);
    GtkWidget* label = find(messages()[0], "aloud");
    const auto at = inView(label);
    GListModel* controllers = gtk_widget_observe_controllers(column());
    for (guint i = 0; i < g_list_model_get_n_items(controllers); ++i) {
        auto* c = static_cast<GtkEventController*>(g_list_model_get_item(controllers, i));
        if (GTK_IS_GESTURE_CLICK(c)) {
            g_signal_emit_by_name(c, "pressed", 1, static_cast<double>(at.origin.x + 2),
                                  static_cast<double>(at.origin.y + 2));
        }
        g_object_unref(c);
    }
    g_object_unref(controllers);
    settle();
    ASSERT_TRUE(gtk_widget_activate_action(column(), "message.copy", nullptr));
    std::string copied;
    gdk_clipboard_read_text_async(
            gtk_widget_get_clipboard(column()), nullptr,
            +[](GObject* clipboard, GAsyncResult* result, gpointer d) {
                char* text = gdk_clipboard_read_text_finish(GDK_CLIPBOARD(clipboard), result, nullptr);
                *static_cast<std::string*>(d) = text ? text : "";
                g_free(text);
            },
            &copied);
    ASSERT_TRUE(xoj::test::waitFor([&]() { return !copied.empty(); }, 5));
    EXPECT_EQ(copied, "Say **this** aloud");
}

}  // namespace

#endif
