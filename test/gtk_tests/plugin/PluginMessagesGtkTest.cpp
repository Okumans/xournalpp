/*
 * Xournal++
 *
 * The block "messages": the view of a chat
 *
 * @license GNU GPLv2 or later
 */

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "../gui/SidebarGtkFixture.h"  // for PoisonFreedMemory
#include "gui/blocks/BlockReader.h"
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
    /// And waits until the chat has its place: on X11 a window gets its size later
    void startChat(const std::string& script) {
        startWith(withBlocks(std::string(CHAT) + script));
        EXPECT_TRUE(xoj::test::waitFor(
                [&]() {
                    runMainLoop(20);
                    const auto all = messages();
                    return column() && gtk_widget_get_width(column()) > 0 &&
                           (all.empty() || gtk_widget_get_width(all.back()) > 0);
                },
                30));
        settle();
    }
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
    static GtkWidget* textView(GtkWidget* in) {
        return findWidget(in, [](GtkWidget* w) { return GTK_IS_TEXT_VIEW(w); });
    }
    static std::string bufferText(GtkWidget* view) {
        GtkTextBuffer* buffer = gtk_text_view_get_buffer(GTK_TEXT_VIEW(view));
        GtkTextIter from, to;
        gtk_text_buffer_get_bounds(buffer, &from, &to);
        char* text = gtk_text_buffer_get_text(buffer, &from, &to, false);
        std::string result = text;
        g_free(text);
        return result;
    }
    static void select(GtkWidget* view, int from, int to) {
        GtkTextBuffer* buffer = gtk_text_view_get_buffer(GTK_TEXT_VIEW(view));
        GtkTextIter a, b;
        gtk_text_buffer_get_iter_at_offset(buffer, &a, from);
        gtk_text_buffer_get_iter_at_offset(buffer, &b, to);
        gtk_text_buffer_select_range(buffer, &a, &b);
    }
    static std::pair<int, int> selected(GtkWidget* view) {
        GtkTextIter a, b;
        gtk_text_buffer_get_selection_bounds(gtk_text_view_get_buffer(GTK_TEXT_VIEW(view)), &a, &b);
        return {gtk_text_iter_get_offset(&a), gtk_text_iter_get_offset(&b)};
    }
    static void press(GtkWidget* widget, double x, double y) {
        GListModel* controllers = gtk_widget_observe_controllers(widget);
        for (guint i = 0; i < g_list_model_get_n_items(controllers); ++i) {
            auto* c = static_cast<GtkEventController*>(g_list_model_get_item(controllers, i));
            if (GTK_IS_GESTURE_CLICK(c)) {
                g_signal_emit_by_name(c, "pressed", 1, x, y);
            }
            g_object_unref(c);
        }
        g_object_unref(controllers);
    }
    std::string clipboard() const {
        std::string got = "(nothing)";
        bool done = false;
        std::pair<std::string*, bool*> to{&got, &done};
        gdk_clipboard_read_text_async(
                gtk_widget_get_clipboard(GTK_WIDGET(gtkWindow())), nullptr,
                +[](GObject* c, GAsyncResult* r, gpointer d) {
                    auto* t = static_cast<std::pair<std::string*, bool*>*>(d);
                    char* text = gdk_clipboard_read_text_finish(GDK_CLIPBOARD(c), r, nullptr);
                    if (text) {
                        *t->first = text;
                    }
                    g_free(text);
                    *t->second = true;
                },
                &to);
        xoj::test::waitFor([&]() { return done; }, 5);
        return got;
    }
    /// The height of all rows, after each has been in sight
    double heightAfterSeeingAll() const {
        for (double v = gtk_adjustment_get_upper(scroll()); v > 0; v -= 200) {
            gtk_adjustment_set_value(scroll(), v);
            runMainLoop(20);
        }
        gtk_adjustment_set_value(scroll(), 0);
        settle();
        return gtk_adjustment_get_upper(scroll());
    }
};

/// Of a widget for a screen reader: whether the property says this
bool says(GtkWidget* widget, GtkAccessibleProperty property, const char* what) {
    char* other = gtk_test_accessible_check_property(GTK_ACCESSIBLE(widget), property, what);
    const bool same = other == nullptr;
    g_free(other);
    return same;
}

TEST_F(PluginMessages, ownWordsInABubbleAtTheEndAnswersOverTheWholeWidth) {
    startChat(R"LUA(
add{ from = 'user', text = 'Why?' }
add{ name = 'Assistant', markdown = true, text = 'Because **light** is taken in by the leaf, and green is not.' }
add{ from = 'user', text = 'And why are leaves green, when the light of the sun has every color in it, not just one?' }
add{ from = 'user', text = 'Say it short.' }
show()
)LUA");
    ASSERT_TRUE(column());
    const auto all = messages();
    ASSERT_EQ(all.size(), 4u);
    const float width = static_cast<float>(gtk_widget_get_width(all[0]));
    const auto question = inView(find(all[0], "Why?"));
    EXPECT_GT(question.origin.x, width / 2) << "a short bubble stands at the end";
    EXPECT_NEAR(question.origin.x + question.size.width, width - 12, 1)
            << "the padding of the bubble, in a narrow panel";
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
    // The focus ring is drawn around the column, inside of the padding of the scrolled window: nothing of that may
    // stick out of the panel, where it would be cut off
    GtkWidget* scroller = gtk_widget_get_parent(column());
    graphene_rect_t bounds;
    ASSERT_TRUE(gtk_widget_compute_bounds(scroller, gtk_widget_get_parent(scroller), &bounds));
    EXPECT_LE(bounds.origin.x + bounds.size.width, gtk_widget_get_width(gtk_widget_get_parent(scroller)));
    EXPECT_NEAR(inView(column()).size.width - width, 1, 1) << "the texts keep the room at the end";
}

TEST_F(PluginMessages, anEmptyChatSaysSo) {
    startChat("show()");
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
            {"{ { kind = 'messages', id = 'm', items = { { id = 1, text = 'a', from = 5 } } } }", "message 1:"},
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
    startChat("for i = 1, 620 do add{ text = 'n' .. i } end show()");
    ASSERT_TRUE(waitForAll(500));
    EXPECT_TRUE(find(messages().front(), "n121"));
    EXPECT_TRUE(find(column(), "Older messages are not shown"));
}

TEST_F(PluginMessages, fiveHundredAtOnce) {
    startChat(R"LUA(
cmd('fill', function() fill(500) end)
show()
)LUA");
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
    xoj::blocks::takeLongestIdleStep();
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
    // No bound: how long it takes is the machine's. Measured on 31 December: 35 to 55 ms and 5 to 11 ms
    std::printf("longest step in idle time %.1f ms\n", xoj::blocks::takeLongestIdleStep());
    // Up to the oldest one, and back
    gtk_adjustment_set_value(scroll(), 0);
    settle();
    EXPECT_TRUE(gtk_widget_get_child_visible(messages().front()));
    EXPECT_FALSE(gtk_widget_get_child_visible(messages().back()) && messages().size() < 500);
}

TEST_F(PluginMessages, whoReadsTheEndStaysThereWhoScrolledUpStays) {
    startChat(R"LUA(
fill(60)
local answer = add{ markdown = true, busy = true, text = 'Start' }
cmd('grow', function() for i = 1, 12 do answer.text = answer.text .. '\n\nAnd a further paragraph of words.' end show() end)
cmd('more', function() add{ text = 'Another' } show() end)
cmd('ask', function() add{ from = 'user', text = 'And?' } show() end)
show()
)LUA");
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
    // A new question of the user brings the view to the end
    run("ask");
    EXPECT_EQ(distanceToEnd(), 0);
}

TEST_F(PluginMessages, theRowInSightStaysWhileOlderOnesCome) {
    startChat("cmd('fill', function() fill(200) end) show()");
    ASSERT_TRUE(control->getCommands().run("calltest.fill"));
    // Wait until the first frame has laid out the initial messages at the end, before all 200 are made
    ASSERT_TRUE(
            xoj::test::waitFor([&]() { return !messages().empty() && gtk_adjustment_get_value(scroll()) > 0; }, 10));
    ASSERT_LT(messages().size(), 200u) << "nothing to see: all are made already";
    GtkWidget* first = messages().front();
    gtk_adjustment_set_value(scroll(), 0);  // As far up as there is something
    // Wait for a layout frame so the view really is at `first` before the remaining older messages arrive
    GdkFrameClock* clock = gtk_widget_get_frame_clock(column());
    ASSERT_NE(clock, nullptr);
    const gint64 before = gdk_frame_clock_get_frame_counter(clock);
    gdk_frame_clock_request_phase(clock, GDK_FRAME_CLOCK_PHASE_LAYOUT);
    ASSERT_TRUE(xoj::test::waitFor([&]() { return gdk_frame_clock_get_frame_counter(clock) > before; }, 5));
    ASSERT_TRUE(gtk_widget_get_child_visible(first)) << "what is remembered really is in sight";
    ASSERT_NEAR(inView(first).origin.y, 0, 1) << "what is remembered really was at the top";
    ASSERT_LT(messages().size(), 200u) << "nothing to see: all are made already";
    ASSERT_TRUE(waitForAll(200));
    settle();
    EXPECT_TRUE(gtk_widget_get_child_visible(first)) << "what was at the top is still in sight";
    EXPECT_NEAR(inView(first).origin.y, 0, 40) << "what was at the top is there still";
    EXPECT_GT(gtk_adjustment_get_value(scroll()), 0);
}

TEST_F(PluginMessages, whatIsMarkedStaysMarkedWhileTheAnswerGrows) {
    startChat(R"LUA(
add{ markdown = true, text = 'An older answer with **words** to mark.' }
local answer = add{ markdown = true, busy = true, text = 'Start of **the' }
cmd('grow', function() answer.text = answer.text .. ' answer** which goes on.' show() end)
show()
)LUA");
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
    const size_t before = xoj::blocks::countBubbleMeasures();
    startChat(R"LUA(
for i = 1, 20 do add{ from = 'user', text = 'Question number ' .. i } end
local answer = add{ busy = true, text = 'Start' }
cmd('grow', function() answer.text = answer.text .. ' and more' show() end)
show()
)LUA");
    ASSERT_TRUE(waitForAll(21));
    settle();
    const size_t measured = xoj::blocks::countBubbleMeasures();
    // GTK asks a message more than once for its height: its text is measured for the first of these only
    EXPECT_EQ(measured - before, 20U);
    for (int i = 0; i < 5; ++i) {
        run("grow");
    }
    EXPECT_EQ(xoj::blocks::countBubbleMeasures(), measured);
}

TEST_F(PluginMessages, aNarrowerPanelKeepsTheEndAndAllInside) {
    startChat("fill(80)");
    ASSERT_TRUE(waitForAll(80));
    setWidth(320);
    settle();
    const int wide = gtk_widget_get_width(column());
    setWidth(180);
    settle();
    ASSERT_LT(gtk_widget_get_width(column()), wide);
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
    startChat("add{ markdown = true, text = 'Say **this** aloud' } show()");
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

TEST_F(PluginMessages, tabGoesPastTheMessagesAndBack) {
    startChat(R"LUA(
fill(6)
set{ { kind = 'messages', id = 'log', items = items }, { kind = 'button', id = 'send', label = 'Send', run = function() end } }
)LUA");
    ASSERT_TRUE(gtk_widget_grab_focus(column()));
    settle();
    ASSERT_EQ(focusedKey(), "messages log");
    bool reached = false;
    for (int i = 0; i < 6 && !reached; ++i) {
        g_signal_emit_by_name(gtkWindow(), "move-focus", GTK_DIR_TAB_FORWARD);
        settle();
        reached = focusedKey() == "button send";
    }
    ASSERT_TRUE(reached) << "Tab stays in the messages";
    for (int i = 0; i < 6 && gtk_window_get_focus(gtkWindow()) != column(); ++i) {
        g_signal_emit_by_name(gtkWindow(), "move-focus", GTK_DIR_TAB_BACKWARD);
        settle();
    }
    EXPECT_EQ(gtk_window_get_focus(gtkWindow()), column());
}

/// A label would break such a word after every letter to say how narrow it can be: seconds, and again for each piece
TEST_F(PluginMessages, aLongWordIsInATextViewWithPlacesToBreakWhichCopyingDoesNotSee) {
    startChat(R"LUA(
add{ markdown = true, busy = true, text = 'See ' .. string.rep('a', 3000) }
show()
)LUA");
    ASSERT_EQ(messages().size(), 1u);
    EXPECT_FALSE(find(column(), std::string(201, 'a'))) << "a label with a long word";
    GtkWidget* view = textView(column());
    ASSERT_TRUE(view);
    const std::string shown = bufferText(view);
    EXPECT_NE(shown.find("\u200b"), std::string::npos);
    EXPECT_EQ(shown.find(std::string(61, 'a')), std::string::npos) << "a word without a place to break";
    EXPECT_LE(inView(view).size.width, static_cast<float>(gtk_widget_get_width(column())) + 0.5F);
    select(view, 0, static_cast<int>(g_utf8_strlen(shown.c_str(), -1)));
    press(column(), inView(view).origin.x + 2, std::max(2.0F, inView(view).origin.y + 2));
    ASSERT_TRUE(gtk_widget_activate_action(column(), "message.copy", nullptr));
    EXPECT_EQ(clipboard(), "See " + std::string(3000, 'a'));
}

TEST_F(PluginMessages, aLongParagraphIsInATextViewAndKeepsWhatIsMarkedWhenItGetsLong) {
    startChat(R"LUA(
a = add{ markdown = true, busy = true, text = 'Short **first** paragraph.\n\n' .. string.rep('word ', 200) }
cmd('long', function() a.text = a.text .. string.rep('word ', 400) show() end)
cmd('more', function() a.text = a.text .. 'end' show() end)
show()
)LUA");
    GtkWidget* first = find(column(), "first");
    GtkWidget* second = find(column(), "word word");
    ASSERT_TRUE(first && second);
    gtk_label_select_region(GTK_LABEL(second), 5, 9);
    run("long");
    GtkWidget* view = textView(column());
    ASSERT_TRUE(view) << "a paragraph of 3000 letters in a label";
    EXPECT_FALSE(find(column(), "word word"));
    EXPECT_EQ(selected(view), std::make_pair(5, 9));
    run("more");
    EXPECT_EQ(textView(column()), view);
    EXPECT_EQ(find(column(), "first"), first) << "what did not change is not made anew";
    EXPECT_EQ(selected(view), std::make_pair(5, 9));
    EXPECT_TRUE(bufferText(view).ends_with("end"));
}

/// Each of these alone fills the panel: the others come while there is nothing else to do
TEST_F(PluginMessages, ofHugeMessagesOneIsMadeForTheFirstFrame) {
    startChat(R"LUA(
show()
cmd('fill', function() for i = 1, 6 do add{ markdown = true, text = string.rep('word ', 9900) } end show() end)
)LUA");
    GdkFrameClock* clock = gtk_widget_get_frame_clock(column());
    struct First {
        PluginMessages* test;
        size_t made = 0;
    } first{this};
    const gulong handler = g_signal_connect(clock, "after-paint", G_CALLBACK(+[](GdkFrameClock*, gpointer d) {
                                                auto* f = static_cast<First*>(d);
                                                if (!f->made) {
                                                    f->made = f->test->messages().size();
                                                }
                                            }),
                                            &first);
    ASSERT_TRUE(control->getCommands().run("calltest.fill"));
    ASSERT_TRUE(xoj::test::waitFor([&]() { return first.made > 0; }, 30));
    g_signal_handler_disconnect(clock, handler);
    EXPECT_EQ(first.made, 1u);
    ASSERT_TRUE(waitForAll(6));
    settle();
    EXPECT_EQ(distanceToEnd(), 0);
}

TEST_F(PluginMessages, theViewGoesToTheEndForAQuestionAnotherConversationAndWhenAllFits) {
    startChat(R"LUA(
fill(40)
cmd('answer', function() add{ text = long(1) } show() end)
cmd('ask', function() add{ from = 'user', text = 'Why?' } show() end)
cmd('other', function() items = {} for i = 1, 40 do add{ id = 'b' .. i, text = long(i) } end show() end)
cmd('new', function() items = {} show() end)
cmd('first', function() answer = add{ id = 'a', busy = true, text = 'Because' } show() end)
cmd('grow', function() answer.text = string.rep('Because of the light. ', 300) show() end)
)LUA");
    ASSERT_TRUE(waitForAll(40));
    settle();
    const auto up = [&]() {
        gtk_adjustment_set_value(scroll(), 100);
        settle();
    };
    up();
    run("answer");
    EXPECT_EQ(gtk_adjustment_get_value(scroll()), 100) << "an answer does not take the reader away";
    run("ask");
    EXPECT_EQ(distanceToEnd(), 0) << "the user's new question";
    up();
    run("other");
    ASSERT_TRUE(waitForAll(40));
    settle();
    EXPECT_EQ(distanceToEnd(), 0) << "no message of before is left";
    up();
    run("new");
    run("first");
    run("grow");
    EXPECT_GT(gtk_adjustment_get_upper(scroll()), gtk_adjustment_get_page_size(scroll()));
    EXPECT_EQ(distanceToEnd(), 0) << "all was in sight";
}

TEST_F(PluginMessages, whoSeesAllBecauseTheOthersWentIsAtTheEnd) {
    startChat(R"LUA(
fill(40)
cmd('less', function() while #items > 1 do table.remove(items) end show() end)
cmd('grow', function() add{ id = 'n', text = string.rep('Because of the light. ', 300) } show() end)
)LUA");
    ASSERT_TRUE(waitForAll(40));
    gtk_adjustment_set_value(scroll(), 0);
    settle();
    run("less");
    run("grow");
    EXPECT_EQ(distanceToEnd(), 0);
}

TEST_F(PluginMessages, whatIsMarkedInABoxDoesNotGrow) {
    startChat(R"LUA(
a = add{ markdown = true, busy = true, text = '```\nabc' }
cmd('grow', function() a.text = a.text .. ' def' show() end)
show()
)LUA");
    GtkWidget* view = textView(column());
    ASSERT_TRUE(view);
    select(view, 0, 3);
    run("grow");
    EXPECT_EQ(bufferText(view), "abc def");
    EXPECT_EQ(selected(view), std::make_pair(0, 3));
}

/// Else Ctrl+C goes to what had the keyboard before
TEST_F(PluginMessages, aBoxTakesTheKeyboardWhileItIsPressedOnly) {
    startChat("add{ markdown = true, text = '```\\nabc\\n```' } show()");
    GtkWidget* view = textView(column());
    ASSERT_TRUE(view);
    EXPECT_FALSE(gtk_widget_get_focusable(view));
    press(view, 2, 2);
    EXPECT_TRUE(gtk_widget_grab_focus(view));
    EXPECT_EQ(gtk_window_get_focus(gtkWindow()), view);
    ASSERT_TRUE(gtk_widget_grab_focus(column()));
    EXPECT_FALSE(gtk_widget_get_focusable(view));
}

TEST_F(PluginMessages, aCodeBoxHasAButtonWhichCopiesAllOfIt) {
    startChat(R"LUA(
add{ markdown = true, text = 'So:\n\n```\nlocal x = 1\n' .. string.rep('b', 100) .. '\n```' }
show()
)LUA");
    GtkWidget* button = findWidget(column(), [](GtkWidget* w) { return GTK_IS_BUTTON(w); });
    ASSERT_TRUE(button);
    EXPECT_TRUE(says(button, GTK_ACCESSIBLE_PROPERTY_LABEL, "Copy code"));
    ASSERT_TRUE(gtk_widget_grab_focus(button)) << "also by keyboard";
    g_signal_emit_by_name(button, "clicked");
    EXPECT_EQ(clipboard(), "local x = 1\n" + std::string(100, 'b'));
}

TEST_F(PluginMessages, copyGivesALongTextWhole) {
    startChat("add{ text = string.rep('abcd ', 11000) } show()");
    ASSERT_EQ(messages().size(), 1u);
    press(column(), 20, 20);
    ASSERT_TRUE(gtk_widget_activate_action(column(), "message.copy", nullptr));
    EXPECT_EQ(clipboard().size(), 55000u);
}

TEST_F(PluginMessages, theMenuCopiesWhatIsMarked) {
    startChat("add{ text = 'Say this aloud' } show()");
    GtkWidget* label = find(column(), "aloud");
    ASSERT_TRUE(label);
    gtk_label_select_region(GTK_LABEL(label), 4, 8);
    press(column(), inView(label).origin.x + 2, inView(label).origin.y + 2);
    ASSERT_TRUE(gtk_widget_activate_action(column(), "message.copy", nullptr));
    EXPECT_EQ(clipboard(), "this");
}

TEST_F(PluginMessages, theKeysScroll) {
    startChat("fill(40)");
    ASSERT_TRUE(waitForAll(40));
    settle();
    ASSERT_TRUE(gtk_widget_grab_focus(column()));
    EXPECT_TRUE(key(GDK_KEY_Home));
    EXPECT_EQ(gtk_adjustment_get_value(scroll()), 0);
    EXPECT_TRUE(key(GDK_KEY_Page_Down));
    EXPECT_GT(gtk_adjustment_get_value(scroll()), gtk_adjustment_get_page_size(scroll()) / 2);
    EXPECT_TRUE(key(GDK_KEY_End));
    EXPECT_EQ(distanceToEnd(), 0);
}

/// Not to the top of a row
TEST_F(PluginMessages, scrollingIsExact) {
    startChat("fill(40)");
    ASSERT_TRUE(waitForAll(40));
    settle();
    const double wanted = std::floor(gtk_adjustment_get_upper(scroll()) / 2) + 17;
    gtk_adjustment_set_value(scroll(), wanted);
    settle();
    EXPECT_EQ(gtk_adjustment_get_value(scroll()), wanted);
    gtk_widget_queue_allocate(column());
    settle();
    EXPECT_EQ(gtk_adjustment_get_value(scroll()), wanted);
}

TEST_F(PluginMessages, afterANewWidthTheRowsOutOfSightAreMeasuredAgain) {
    startChat("fill(60)");
    ASSERT_TRUE(waitForAll(60));
    settle();
    const int before = gtk_widget_get_width(column());
    setWidth(320);
    settle();
    runMainLoop(200);
    ASSERT_GT(gtk_widget_get_width(column()), before + 50);
    const double upper = gtk_adjustment_get_upper(scroll());
    EXPECT_NEAR(heightAfterSeeingAll(), upper, 2);
}

/// Another text size of the system while the program runs
TEST_F(PluginMessages, afterALargerTextTheBubblesAndTheRowsOutOfSightFit) {
    startChat("fill(60) add{ from = 'user', text = 'Waves' } show()");
    ASSERT_TRUE(waitForAll(61));
    settle();
    GtkSettings* settings = gtk_widget_get_settings(column());
    int dpi = 0;
    g_object_get(settings, "gtk-xft-dpi", &dpi, nullptr);
    dpi = dpi > 0 ? dpi : 96 * 1024;
    GtkWidget* word = find(messages().back(), "Waves");
    ASSERT_TRUE(word);
    ASSERT_EQ(pango_layout_get_line_count(gtk_label_get_layout(GTK_LABEL(word))), 1);
    g_object_set(settings, "gtk-xft-dpi", dpi * 3 / 2, nullptr);
    settle();
    runMainLoop(300);
    EXPECT_EQ(pango_layout_get_line_count(gtk_label_get_layout(GTK_LABEL(word))), 1);
    EXPECT_EQ(distanceToEnd(), 0);
    const double upper = gtk_adjustment_get_upper(scroll());
    EXPECT_NEAR(heightAfterSeeingAll(), upper, 2);
    g_object_set(settings, "gtk-xft-dpi", dpi, nullptr);
    settle();
}

TEST_F(PluginMessages, errorsAreRedAndWhoWroteIsSaid) {
    startChat(R"LUA(
add{ from = 'user', text = 'Why?' }
add{ from = 'assistant', name = 'Helper', text = 'Broken', error = true }
show()
)LUA");
    ASSERT_EQ(messages().size(), 2u);
    EXPECT_TRUE(says(messages()[0], GTK_ACCESSIBLE_PROPERTY_LABEL, "You"));
    EXPECT_TRUE(says(messages()[1], GTK_ACCESSIBLE_PROPERTY_LABEL, "Helper"));
    EXPECT_TRUE(says(messages()[1], GTK_ACCESSIBLE_PROPERTY_DESCRIPTION, "Error"));
    EXPECT_TRUE(gtk_widget_has_css_class(find(messages()[1], "Broken"), "error"));
    EXPECT_FALSE(gtk_widget_has_css_class(find(messages()[0], "Why?"), "error"));
}

TEST_F(PluginMessages, theSignThatMoreComesGoes) {
    startChat(R"LUA(
a = add{ busy = true, text = 'Start' }
cmd('done', function() a.busy = false show() end)
show()
)LUA");
    EXPECT_TRUE(find(column(), "Working"));
    run("done");
    EXPECT_FALSE(find(column(), "Working"));
}

TEST_F(PluginMessages, aMillionLettersAreShownAtMost) {
    startChat("for i = 1, 30 do add{ text = string.rep('word ', 9800) } end show()");
    ASSERT_TRUE(waitForAll(21));
    settle();
    EXPECT_TRUE(find(column(), "Older messages are not shown"));
}

/// What a script says about a chat: its messages, each a table of texts and truths
struct Given {
    std::string id, text, name;
    bool own = false;
    bool busy = false;
    bool markdown = false;
    bool error = false;
};

class MessageSource final: public xoj::blocks::BlockSource {
public:
    explicit MessageSource(Given given): given(std::move(given)) {}
    std::optional<std::string> takeString(std::string_view name) override {
        return name == "from" && given.own ? std::optional<std::string>("user") : std::nullopt;
    }
    std::optional<std::string> takeText(std::string_view name, size_t, bool) override {
        if (name == "text") {
            return given.text;
        }
        return name == "name" && !given.name.empty() ? std::optional(given.name) : std::nullopt;
    }
    std::optional<bool> takeBool(std::string_view name) override {
        return name == "busy" ? given.busy : name == "error" ? given.error : name == "markdown" && given.markdown;
    }
    std::optional<std::string> takeId() override { return given.id; }
    std::shared_ptr<const xoj::blocks::Action> takeAction(std::string_view) override { return nullptr; }
    std::optional<std::string> takeIcon(std::string_view) override { return std::nullopt; }
    void takeRows(xoj::blocks::ListSpec&, size_t) override {}
    size_t countChildren() override { return 0; }
    std::unique_ptr<xoj::blocks::BlockSource> child(size_t) override { return nullptr; }
    std::optional<std::string> unknownOption() const override { return std::nullopt; }

private:
    Given given;
};

/// The content of a panel which is one chat, or the chat block itself
class ChatSource final: public xoj::blocks::BlockSource {
public:
    ChatSource(std::vector<Given> messages, bool isContent): messages(std::move(messages)), isContent(isContent) {}
    std::optional<std::string> takeString(std::string_view name) override {
        return !isContent && name == "kind" ? std::optional<std::string>("messages") : std::nullopt;
    }
    std::optional<std::string> takeText(std::string_view, size_t, bool) override { return std::nullopt; }
    std::optional<bool> takeBool(std::string_view) override { return std::nullopt; }
    std::optional<std::string> takeId() override {
        return isContent ? std::nullopt : std::optional<std::string>("log");
    }
    std::shared_ptr<const xoj::blocks::Action> takeAction(std::string_view) override { return nullptr; }
    std::optional<std::string> takeIcon(std::string_view) override { return std::nullopt; }
    void takeRows(xoj::blocks::ListSpec&, size_t) override {}
    size_t countChildren() override { return isContent ? 1 : 0; }
    std::unique_ptr<xoj::blocks::BlockSource> child(size_t) override {
        return std::make_unique<ChatSource>(messages, false);
    }
    std::optional<size_t> countItems(std::string_view) override { return messages.size(); }
    std::unique_ptr<xoj::blocks::BlockSource> item(std::string_view, size_t at) override {
        return std::make_unique<MessageSource>(messages[at]);
    }
    std::optional<std::string> unknownOption() const override { return std::nullopt; }

private:
    std::vector<Given> messages;
    const bool isContent;
};

struct Host final: public xoj::blocks::BlockHost {
    void activate(const std::string&) override {}
    void leave() override {}
    void lostKeyboard() override {}
    void userChanged(const std::string&, const xoj::json::Value&, const xoj::form::PickedFile*) override {}
    void recheckFields() override {}
    xoj::json::Object values() const override { return {}; }
    int getPanelWidth() const override { return 240; }
    void notePanelWidth(int) override {}
};

class MessagesNews: public ::testing::Test {
protected:
    static void SetUpTestSuite() { ASSERT_TRUE(gtk_init_check()); }
    static std::shared_ptr<const xoj::blocks::Block> chat(const std::vector<Given>& messages) {
        ChatSource source(messages, true);
        return xoj::blocks::readContent(source)->children()[0];
    }
    std::string show(const std::vector<Given>& messages) {
        const auto block = chat(messages);
        if (!widget) {
            widget = block->makeWidget(host, "log", nullptr);
        }
        widget->update(*block);
        return widget->takeNews();
    }

    Host host;
    std::unique_ptr<xoj::blocks::BlockWidget> widget;
};

TEST_F(MessagesNews, aNewMessageIsSaidOnceWhenItIsComplete) {
    const Given old{"1", "Before", "Assistant"}, question{"2", "Why?", "", true};
    EXPECT_EQ(show({old}), "") << "what is there when the chat comes is not said";
    EXPECT_EQ(show({old, question}), "") << "the user's own words";
    Given answer{"3", "Because **of", "Assistant", false, true, true};
    EXPECT_EQ(show({old, question, answer}), "");
    answer.text = "Because **of the light";
    EXPECT_EQ(show({old, question, answer}), "") << "not word by word";
    answer.text = "Because **of the light**.";
    answer.busy = false;
    EXPECT_EQ(show({old, question, answer}), "Assistant: Because of the light.");
    EXPECT_EQ(show({old, question, answer}), "") << "the same content again";
    answer.text = "Because of the light, mostly.";
    EXPECT_EQ(show({old, question, answer}), "") << "changed afterwards: no new message";
    EXPECT_EQ(show({old, question, answer, {"4", std::string(3000, 'a')}}), std::string(1000, 'a')) << "cut";
}

TEST_F(MessagesNews, allAnswersWhichAreCompleteAtOnceAreSaid) {
    const Given question{"1", "Why?", "", true};
    EXPECT_EQ(show({question}), "");
    Given error{"3", "No answer", "Second"};
    error.error = true;
    EXPECT_EQ(show({question, {"2", "Because.", "First"}, error}), "First: Because.\nError: Second: No answer");
}

TEST_F(MessagesNews, anotherSenderDoesNotMakeAMessageNew) {
    Given answer{"1", "Because.", "Assistant"};
    EXPECT_EQ(show({}), "");
    EXPECT_EQ(show({answer}), "Assistant: Because.");
    answer.own = true;
    EXPECT_EQ(show({answer}), "");
    answer.own = false;
    EXPECT_EQ(show({answer}), "") << "said already";
}

}  // namespace

#endif
