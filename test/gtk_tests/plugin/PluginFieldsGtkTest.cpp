/*
 * Xournal++
 *
 * The fields in the panel of a plugin: what the user types stays, what the script hears of it
 *
 * @license GNU GPLv2 or later
 */

#include <clocale>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include "../gui/SidebarGtkFixture.h"  // for PoisonFreedMemory
#include "control/Control.h"
#include "control/settings/Settings.h"
#include "control/tools/EditSelection.h"
#include "control/toolstyle/ToolController.h"
#include "gui/form/Field.h"
#include "gui/form/FieldRow.h"
#include "gui/sidebar/BuiltInTabs.h"

#include "BlocksDriver.h"
#include "ChooserDriver.h"
#include "RealInput.h"

#ifdef ENABLE_PLUGINS

using xoj::test::runMainLoop;
using xoj::test::waitFor;

namespace {

/// A field of each kind, with the least which it needs
const std::map<std::string, std::string> SAMPLES = {
        {"switch", "{ kind = 'switch', id = 'switch', label = 'Switch' }"},
        {"text", "{ kind = 'text', id = 'text', label = 'Text', default = 'a' }"},
        {"number", "{ kind = 'number', id = 'number', label = 'Number', min = 1, max = 50, default = 3 }"},
        {"choice", "{ kind = 'choice', id = 'choice', label = 'Choice', choices = { 'cm', 'in' } }"},
        {"color", "{ kind = 'color', id = 'color', label = 'Color', default = 0x102030 }"},
        {"font", "{ kind = 'font', id = 'font', label = 'Font', default = { name = 'Sans Bold', size = 12 } }"},
        {"file", "{ kind = 'file', id = 'file', label = 'File' }"},
};

/// An input method of the test: while `composing`, letters are marked text, and Enter takes it into the field
struct TestInput {
    GtkIMContextSimple parent;
};
struct TestInputClass {
    GtkIMContextSimpleClass parent;
};
bool composing = false;
std::string imText;  ///< What is composed
int givenUp = 0;     ///< How often the marked text was thrown away

GType testInputType() {
    static const GType type = []() {
        const GType made = g_type_register_static_simple(
                GTK_TYPE_IM_CONTEXT_SIMPLE, "XojTestInput", sizeof(TestInputClass),
                +[](gpointer given, gpointer) {
                    auto* context = GTK_IM_CONTEXT_CLASS(given);
                    static gboolean (*usual)(GtkIMContext*, GdkEvent*) = nullptr;
                    usual = context->filter_keypress;
                    context->filter_keypress = +[](GtkIMContext* self, GdkEvent* event) -> gboolean {
                        const guint key = gdk_key_event_get_keyval(event);
                        const bool down = gdk_event_get_event_type(event) == GDK_KEY_PRESS;
                        if (down && composing && key >= GDK_KEY_a && key <= GDK_KEY_z) {
                            if (imText.empty()) {
                                g_signal_emit_by_name(self, "preedit-start");
                            }
                            imText += static_cast<char>(key);
                            g_signal_emit_by_name(self, "preedit-changed");
                            return true;
                        }
                        if (down && !imText.empty() && key == GDK_KEY_Return) {
                            const std::string taken = std::exchange(imText, {});
                            g_signal_emit_by_name(self, "preedit-changed");
                            g_signal_emit_by_name(self, "preedit-end");
                            g_signal_emit_by_name(self, "commit", taken.c_str());
                            return true;
                        }
                        return usual(self, event);
                    };
                    context->get_preedit_string =
                            +[](GtkIMContext*, char** text, PangoAttrList** attributes, int* cursor) {
                                if (text) {
                                    *text = g_strdup(imText.c_str());
                                }
                                if (attributes) {
                                    *attributes = pango_attr_list_new();
                                }
                                if (cursor) {
                                    *cursor = static_cast<int>(imText.size());
                                }
                            };
                    context->reset = +[](GtkIMContext* self) {
                        if (!imText.empty()) {
                            ++givenUp;
                            imText.clear();
                            g_signal_emit_by_name(self, "preedit-changed");
                        }
                    };
                },
                sizeof(TestInput), nullptr, GTypeFlags(0));
        g_io_extension_point_implement("gtk-im-module", made, "xoj-test", 0);
        return made;
    }();
    return type;
}

class PluginFields: public PluginBlocks {
protected:
    /// The first widget inside of the block which `is` matches
    template <class Is>
    GtkWidget* inField(const std::string& key, Is is) const {
        GtkWidget* b = block(key);
        GtkWidget* found = b ? findWidget(b, is) : nullptr;
        EXPECT_TRUE(found) << key;
        return found;
    }
    GtkWidget* textOfField(const std::string& key) const {
        return inField(key, [](GtkWidget* w) { return GTK_IS_TEXT(w) || GTK_IS_TEXT_VIEW(w); });
    }
    std::string typed(const std::string& key) const {
        GtkWidget* w = textOfField(key);
        if (GTK_IS_TEXT(w)) {
            return gtk_editable_get_text(GTK_EDITABLE(w));
        }
        GtkTextBuffer* buffer = gtk_text_view_get_buffer(GTK_TEXT_VIEW(w));
        GtkTextIter from, to;
        gtk_text_buffer_get_bounds(buffer, &from, &to);
        g_autofree char* text = gtk_text_buffer_get_text(buffer, &from, &to, true);
        return text;
    }
    /// As typing at the end does
    void type(const std::string& key, const std::string& text) {
        GtkWidget* w = textOfField(key);
        if (GTK_IS_TEXT(w)) {
            int at = static_cast<int>(g_utf8_strlen(gtk_editable_get_text(GTK_EDITABLE(w)), -1));
            gtk_editable_insert_text(GTK_EDITABLE(w), text.c_str(), -1, &at);
            gtk_editable_set_position(GTK_EDITABLE(w), at);
        } else {
            gtk_text_buffer_insert_at_cursor(gtk_text_view_get_buffer(GTK_TEXT_VIEW(w)), text.c_str(), -1);
        }
        pump();
    }
    void enter(const std::string& key) {
        g_signal_emit_by_name(textOfField(key), "activate");
        settle();
    }
    /// Enter in a text of several lines: its controller takes it, and there is no event which GTK would know
    void enterInLines(const std::string& key, GdkModifierType mods = GdkModifierType(0)) {
        GtkWidget* view = textOfField(key);
        gtk_widget_grab_focus(view);
        gboolean handled = false;
        GListModel* all = gtk_widget_observe_controllers(view);
        for (guint i = 0; i < g_list_model_get_n_items(all); ++i) {
            auto* c = static_cast<GtkEventController*>(g_list_model_get_item(all, i));
            if (!handled && GTK_IS_EVENT_CONTROLLER_KEY(c) &&
                gtk_event_controller_get_propagation_phase(c) == GTK_PHASE_CAPTURE) {
                g_signal_emit_by_name(c, "key-pressed", GDK_KEY_Return, 0U, mods, &handled);
            }
            g_object_unref(c);
        }
        g_object_unref(all);
        settle();
    }
    std::string messageOf(const std::string& key) const {
        GtkWidget* label = findWidget(block(key), [](GtkWidget* w) {
            return GTK_IS_LABEL(w) && gtk_widget_has_css_class(w, "error") && gtk_widget_get_visible(w);
        });
        return label ? gtk_label_get_text(GTK_LABEL(label)) : "";
    }
};

TEST_F(PluginFields, everyKindOfFieldIsABlock) {
    std::string content;
    for (const xoj::form::FieldKind& kind: xoj::form::fieldKinds()) {
        ASSERT_TRUE(SAMPLES.contains(kind.name)) << "say here what a " << kind.name << " needs";
        content += SAMPLES.at(kind.name) + ",\n";
    }
    startWith(withBlocks("set{" + content + R"LUA(}
for _, id in ipairs{ 'switch', 'text', 'number', 'choice', 'color', 'font', 'file' } do
    local v = p:value(id)
    report(id .. ' ' .. tostring(type(v) == 'table' and v.name or v))
end
)LUA"));
    for (const xoj::form::FieldKind& kind: xoj::form::fieldKinds()) {
        EXPECT_TRUE(block(std::string(kind.name) + " " + kind.name)) << kind.name;
    }
    EXPECT_EQ(output(), (Lines{"switch false", "text a", "number 3", "choice cm", "color 1056816", "font Sans Bold",
                               "file false"}));
    expectInside();
}

TEST_F(PluginFields, errorsNameThePlaceAndTheId) {
    const std::vector<std::pair<std::string, std::string>> WRONG = {
            {"{ { kind = 'text', label = 'A' } }",
             "block 1: \"text\" is a field in which the user types and needs an \"id\"; a text to read is a \"label\""},
            {"{ { kind = 'switch', label = 'A' } }", "block 1: a switch needs an \"id\""},
            {"{ { kind = 'switch', id = 'a' } }", "block 1 (\"a\"): it needs a \"label\""},
            {"{ { kind = 'number', id = 'a', label = 'A' } }", "block 1 (\"a\"): it needs a \"default\""},
            {"{ { kind = 'switch', id = 'a', label = 'A', run = print } }",
             "block 1 (\"a\"): a switch has no option \"run\""},
            {"{ { kind = 'switch', id = 'a', label = 'A', txt = 1 } }",
             "block 1 (\"a\"): a switch has no option \"txt\""},
            {"{ { kind = 'switch', id = 'a', label = 'A', change = 1 } }",
             "block 1 (\"a\"): \"change\" must be a function"},
            {"{ { kind = 'switch', id = 'a', label = 'A', check = 1 } }",
             "block 1 (\"a\"): \"check\" must be a function"},
            {"{ { kind = 'text', id = 'a', label = 'A', lines = 11 } }",
             "block 1 (\"a\"): \"lines\" must be a whole number from 2 to 10"},
            {"{ { kind = 'number', id = 'a', label = 'A', lines = 2, default = 1 } }",
             "a number has no option \"lines\""},
            {"{ { kind = 'row', { kind = 'choice', id = 'a', label = 'A' } } }",
             "block 1, 1 (\"a\"): it needs \"choices\""},
            {"{ { kind = 'switch', id = 'a', label = 'A' }, { kind = 'switch', id = 'a', label = 'B' } }",
             "block 2 (\"a\"): there is another block with this id"},
            {"{ 'nothing' }",
             "block 1 (\"nothing\"): there is no setting with this name: add it with xoj.settings.add"},
            {"{ { kind = 'button', label = 'B', run = print, needsValid = 1 } }",
             "block 1: \"needsValid\" must be true or false"},
    };
    std::string script = "set{ { kind = 'label', text = 'Kept' } }\n";
    for (const auto& [given, message]: WRONG) {
        script += "try(" + given + ")\n";
    }
    startWith(withBlocks(script + R"LUA(
for _, f in ipairs{ function() p:value('x') end, function() p:setValue('x', 1) end,
                    function() p:focus('x') end } do
    local ok, message = pcall(f)
    report(message)
end
local ok, message = pcall(xoj.settings.add, { fields = { { kind = 'text', id = 'a', label = 'A', lines = 3 } } })
report(message)
)LUA"));
    const Lines messages = output();
    ASSERT_EQ(messages.size(), WRONG.size() + 4);
    for (size_t i = 0; i < WRONG.size(); ++i) {
        EXPECT_NE(messages[i].find(WRONG[i].second), std::string::npos)
                << WRONG[i].first << "\n  said: " << messages[i];
    }
    EXPECT_NE(messages[WRONG.size()].find("there is no field with the id \"x\""), std::string::npos);
    EXPECT_NE(messages[WRONG.size() + 1].find("there is no field with the id \"x\""), std::string::npos);
    EXPECT_NE(messages[WRONG.size() + 2].find("after an action of the user"), std::string::npos);
    EXPECT_NE(messages[WRONG.size() + 3].find("\"lines\" is for a panel"), std::string::npos) << messages.back();
    EXPECT_TRUE(text("Kept"));
}

/// The content with a field to type in; `how` says what is around it
constexpr const char* TYPING = R"LUA(
local function field(extra) local f = { kind = 'text', id = 'q', label = 'Question', default = 'start' }
    for k, v in pairs(extra or {}) do f[k] = v end return f end
function plain() set{ field() } end
plain()
cmd('again', function() set{ { kind = 'label', id = 't', text = 'New' }, field{ label = 'Ask', default = 'other' } } end)
cmd('moved', function() set{ { kind = 'row', id = 'r', field{ default = 'other' } } } end)
cmd('lines', function() set{ field{ lines = 4 } } end)
cmd('linesMoved', function() set{ { kind = 'column', id = 'c', field{ lines = 4 } } } end)
cmd('gone', function() set{ { kind = 'button', id = 'b', label = 'B', run = print } } end)
cmd('ask', function() report(p:value('q')) end)
local need = { kind = 'text', id = 'r', label = 'R', required = true, default = 'x' }
cmd('requiredField', function() set{ need } end)
cmd('requiredMoved', function() set{ { kind = 'row', id = 'w', need } } end)
cmd('put', function() p:setValue('q', 'put') end)
)LUA";

TEST_F(PluginFields, whatTheUserTypesStaysWithItsCursorAndMarkedText) {
    startWith(withBlocks(TYPING));
    GtkWidget* w = textOfField("text q");
    ASSERT_TRUE(gtk_text_grab_focus_without_selecting(GTK_TEXT(w)));
    gtk_editable_set_position(GTK_EDITABLE(w), -1);
    type("text q", " more");
    gtk_editable_select_region(GTK_EDITABLE(w), 8, 2);
    for (const char* how: {"again", "moved", "again"}) {
        SCOPED_TRACE(how);
        run(how);
        w = textOfField("text q");
        EXPECT_EQ(typed("text q"), "start more");
        EXPECT_EQ(focusedKey(), "text q");
        int from = 0, to = 0;
        ASSERT_TRUE(gtk_editable_get_selection_bounds(GTK_EDITABLE(w), &from, &to));
        EXPECT_EQ(from, 2);
        EXPECT_EQ(to, 8);
        EXPECT_EQ(gtk_editable_get_position(GTK_EDITABLE(w)), 2) << "the cursor is where it was";
    }
    run("ask");
    EXPECT_EQ(output(), Lines{"start more"});
    run("put");
    EXPECT_EQ(typed("text q"), "put") << "setValue goes over what is typed";
}

TEST_F(PluginFields, aTextOfSeveralLinesKeepsItsCursorToo) {
    startWith(withBlocks(TYPING));
    run("lines");
    GtkWidget* w = textOfField("text q");
    ASSERT_TRUE(GTK_IS_TEXT_VIEW(w));
    gtk_widget_grab_focus(w);
    type("text q", "\nsecond");
    GtkTextBuffer* buffer = gtk_text_view_get_buffer(GTK_TEXT_VIEW(w));
    const int length = gtk_text_buffer_get_char_count(buffer);
    GtkTextIter at;
    gtk_text_buffer_get_iter_at_offset(buffer, &at, 3);
    gtk_text_buffer_place_cursor(buffer, &at);
    run("linesMoved");
    EXPECT_EQ(typed("text q"), "start\nsecond");
    EXPECT_EQ(focusedKey(), "text q");
    buffer = gtk_text_view_get_buffer(GTK_TEXT_VIEW(textOfField("text q")));
    gtk_text_buffer_get_iter_at_mark(buffer, &at, gtk_text_buffer_get_insert(buffer));
    EXPECT_EQ(gtk_text_iter_get_offset(&at), 3);
    EXPECT_EQ(gtk_text_buffer_get_char_count(buffer), length);
}

/// Digits which are not yet the value: the user is at it
TEST_F(PluginFields, aHalfTypedNumberStaysWhenTheContentIsSet) {
    startWith(withBlocks(R"LUA(
local function show(label) set{ { kind = 'number', id = 'n', label = label, max = 500, default = 1 } } end
show('N')
cmd('again', function() show('Number') end)
)LUA"));
    GtkWidget* number = inField("number n", [](GtkWidget* w) { return GTK_IS_SPIN_BUTTON(w); });
    ASSERT_TRUE(gtk_widget_grab_focus(number));
    gtk_editable_set_text(GTK_EDITABLE(number), "42");
    run("again");
    EXPECT_STREQ(gtk_editable_get_text(GTK_EDITABLE(number)), "42");
    EXPECT_EQ(focusedKey(), "number n");
}

/// As in the design: a number is no wider than its bounds need, so a short name stands beside it at 180 px
TEST_F(PluginFields, aShortNameStandsBesideASmallNumberAt180Pixels) {
    startWith(withBlocks(R"LUA(
set{ { kind = 'number', id = 'from', label = 'To', min = -10, max = 10, default = -10 },
     { kind = 'number', id = 'count', label = 'At', min = 1, max = 40, default = 12 } }
)LUA"));
    setWidth(180);
    for (const char* key: {"number from", "number count"}) {
        SCOPED_TRACE(key);
        GtkWidget* number = inField(key, [](GtkWidget* w) { return GTK_IS_SPIN_BUTTON(w); });
        graphene_rect_t at;
        ASSERT_TRUE(gtk_widget_compute_bounds(number, block(key), &at));
        EXPECT_GT(at.origin.x, 0) << "the name is beside it";
    }
}

/// One of them has a name which does not fit beside it: then all of a group stand below their names, also the others
TEST_F(PluginFields, numbersWhichFollowEachOtherStandAlike) {
    startWith(withBlocks(R"LUA(
set{ { kind = 'number', id = 'a', label = 'At', min = 1, max = 40, default = 1 },
     { kind = 'number', id = 'b', label = 'Extraordinarily', min = 1, max = 40, default = 2 },
     { kind = 'label', id = 'l', text = 'Another group' },
     { kind = 'number', id = 'c', label = 'At', min = 1, max = 40, default = 3 } }
)LUA"));
    setWidth(180);
    const auto beside = [&](const std::string& key) {
        GtkWidget* number = inField(key, [](GtkWidget* w) { return GTK_IS_SPIN_BUTTON(w); });
        graphene_rect_t at;
        EXPECT_TRUE(gtk_widget_compute_bounds(number, block(key), &at));
        return at.origin.x > 0;
    };
    EXPECT_FALSE(beside("number b")) << "the long name leaves no room";
    EXPECT_FALSE(beside("number a")) << "as the one below it";
    EXPECT_TRUE(beside("number c")) << "it is alone";
}

TEST_F(PluginFields, valuesAreThereWithoutAWidget) {
    startWith(withBlocks(TYPING));
    control->getSidebar()->selectTab(xoj::sidebar::PAGES_TAB);
    ASSERT_FALSE(content() && gtk_widget_get_mapped(content()));
    settle();
    run("put");
    run("ask");
    openPanel();
    EXPECT_EQ(typed("text q"), "put");
    type("text q", "!");
    control->getSidebar()->selectTab(xoj::sidebar::PAGES_TAB);
    ASSERT_FALSE(content() && gtk_widget_get_mapped(content()));
    settle();
    run("again");
    run("ask");
    EXPECT_EQ(output(), (Lines{"put", "put!"}));
}

TEST_F(PluginFields, otherOptionsRepairTheValue) {
    startWith(withBlocks(R"LUA(
local function show(max, choices)
    set{ { kind = 'number', id = 'n', label = 'N', max = max, default = 3 },
         { kind = 'choice', id = 'c', label = 'C', choices = choices },
         { kind = 'text', id = 't', label = 'T', default = 'x' } }
end
show(10, { 'a', 'b' })
cmd('less', function() show(5, { 'z', 'y' }) end)
cmd('change', function() p:setValue('c', 'b') p:setValue('n', 7) end)
cmd('ask', function() report(p:value('n') .. ' ' .. p:value('c') .. ' ' .. p:value('t')) end)
)LUA"));
    run("change");
    gtk_widget_grab_focus(textOfField("text t"));
    type("text t", "y");
    run("less");
    run("ask");
    EXPECT_EQ(output(), Lines{"5 z xy"});
    EXPECT_EQ(typed("text t"), "xy");
    EXPECT_EQ(focusedKey(), "text t");
    GtkWidget* number = inField("number n", [](GtkWidget* w) { return GTK_IS_SPIN_BUTTON(w); });
    EXPECT_EQ(gtk_spin_button_get_value(GTK_SPIN_BUTTON(number)), 5);
}

constexpr const char* ENTER = R"LUA(
local function run(value, values) report('run ' .. (value:gsub('\n', '/')) .. ' ' .. (values.other or '-')) end
set{ { kind = 'text', id = 'one', label = 'One', run = run },
     { kind = 'text', id = 'no', label = 'No' },
     { kind = 'text', id = 'many', label = 'Many', lines = 3, run = run },
     { kind = 'text', id = 'other', label = 'Other', default = 'o' },
     { kind = 'number', id = 'n', label = 'N', default = 1, run = function(value, values) report('n ' .. value) end } }
)LUA";

TEST_F(PluginFields, enterRunsAndShiftEnterMakesALine) {
    startWith(withBlocks(ENTER));
    gtk_widget_grab_focus(textOfField("text one"));
    type("text one", "x");
    enter("text one");
    enter("text no");
    EXPECT_EQ(output(), Lines{"run x o"});

    gtk_widget_grab_focus(textOfField("text many"));
    type("text many", "a");
    enterInLines("text many");
    EXPECT_EQ(output(), (Lines{"run x o", "run a o"}));

    // What is typed in the number and not finished is taken first
    GtkWidget* number = inField("number n", [](GtkWidget* w) { return GTK_IS_SPIN_BUTTON(w); });
    gtk_editable_set_text(GTK_EDITABLE(number), "7");
    enter("number n");
    EXPECT_EQ(output().back(), "n 7");
}

TEST_F(PluginFields, aHeldEnterRunsOnce) {
    startWith(withBlocks(ENTER));
    gtk_widget_grab_focus(textOfField("text many"));
    for (int i = 0; i < 3; ++i) {
        keyDown(GDK_KEY_Return);
        runMainLoop(50);
    }
    keyUp(GDK_KEY_Return);
    EXPECT_EQ(output(), Lines{"run  o"});
}

constexpr const char* CHANGES = R"LUA(
local n = 0
local function change(value, values) n = n + 1 report('change ' .. tostring(value) .. ' ' .. tostring(values.s)) if fail then error('broken') end end
function show(fn)
    set{ { kind = 'text', id = 't', label = 'T', change = fn },
         { kind = 'switch', id = 's', label = 'S', change = fn },
         { kind = 'button', id = 'b', label = 'Go', run = function(values) report('run ' .. values.t) end } }
end
show(change)
cmd('fail', function() fail = true end)
cmd('same', function() show(change) end)
cmd('other', function() show(function(v) report('new ' .. tostring(v)) end) end)
)LUA";

TEST_F(PluginFields, changeComesAfterTheLastKeyAndBeforeRun) {
    startWith(withBlocks(CHANGES));
    letButtonsAge();
    for (const char* c: {"a", "b", "c"}) {
        type("text t", c);
        runMainLoop(100);
    }
    EXPECT_EQ(output(), Lines{}) << "not while the user types";
    EXPECT_TRUE(waitFor([&]() { return output().size() == 1; }, 2));
    EXPECT_EQ(output(), Lines{"change abc false"});
    type("text t", "d");
    click("Go");
    EXPECT_EQ(output(), (Lines{"change abc false", "change abcd false", "run abcd"}));
    gtk_switch_set_active(GTK_SWITCH(inField("switch s", [](GtkWidget* w) { return GTK_IS_SWITCH(w); })), true);
    settle();
    EXPECT_EQ(output().back(), "change true true") << "a switch is heard of at once";
}

TEST_F(PluginFields, aChangeWhichFailsIsShownOnceAndStopsAfterThree) {
    startWith(withBlocks(CHANGES));
    letButtonsAge();
    run("fail");
    GtkWidget* on = inField("switch s", [](GtkWidget* w) { return GTK_IS_SWITCH(w); });
    for (int i = 0; i < 6; ++i) {
        gtk_switch_set_active(GTK_SWITCH(on), !gtk_switch_get_active(GTK_SWITCH(on)));
        settle();
    }
    EXPECT_EQ(output().size(), 3U);
    EXPECT_EQ(messageDialogs().size(), 1U);
    destroyMessageDialogs();
    run("same");
    EXPECT_EQ(output().size(), 3U) << "nothing is called without the user";
    for (int i = 0; i < 6; ++i) {
        gtk_switch_set_active(GTK_SWITCH(on), !gtk_switch_get_active(GTK_SWITCH(on)));
        settle();
    }
    EXPECT_EQ(output().size(), 6U) << "the content was set again, and the user is at it again";
    EXPECT_EQ(messageDialogs().size(), 1U);
    destroyMessageDialogs();
}

TEST_F(PluginFields, aChangeMaySetTheContentAgainOrTakeThePanelAway) {
    startWith(withBlocks(R"LUA(
local function show(extra, value)
    set{ { kind = 'label', id = 'l', text = extra }, { kind = 'text', id = 't', label = 'T', change = function(v)
        if v == 'away' then p:remove() report('gone')
        else show('after ' .. v) p:setValue('t', v) report(v) end
    end } }
end
show('before')
)LUA"));
    gtk_widget_grab_focus(textOfField("text t"));
    type("text t", "x");
    EXPECT_TRUE(waitFor([&]() { return output() == Lines{"x"}; }, 2));
    settle();
    EXPECT_TRUE(text("after x"));
    EXPECT_EQ(focusedKey(), "text t");
    gtk_editable_set_text(GTK_EDITABLE(textOfField("text t")), "away");
    EXPECT_TRUE(waitFor([&]() { return output().size() == 2; }, 2));
    settle();
    EXPECT_EQ(output().back(), "gone");
    EXPECT_FALSE(content());
}

TEST_F(PluginFields, needsValidAsksTheFieldsAndGoesToTheFirstRefused) {
    startWith(withBlocks(R"LUA(
set{ { kind = 'text', id = 'name', label = 'Name', required = true },
     { kind = 'number', id = 'from', label = 'From', default = 1 },
     { kind = 'number', id = 'to', label = 'To', default = 5,
       check = function(v, all) if v < all.from then return 'From ' .. all.from .. ' to ' .. v .. ' is empty' end end },
     { kind = 'button', id = 'strict', label = 'Draw', needsValid = true, run = function(v) report('draw ' .. v.name) end },
     { kind = 'button', id = 'any', label = 'Stop', run = function() report('stop') end } }
)LUA"));
    letButtonsAge();
    GtkWidget* from = inField("number from", [](GtkWidget* w) { return GTK_IS_SPIN_BUTTON(w); });
    gtk_editable_set_text(GTK_EDITABLE(from), "9");  // Not finished
    click("Stop");
    EXPECT_EQ(output(), Lines{"stop"}) << "a button does not ask the fields";
    click("Draw");
    EXPECT_EQ(output(), Lines{"stop"});
    EXPECT_EQ(messageOf("text name"), "Enter something here");
    EXPECT_EQ(messageOf("number to"), "From 9 to 5 is empty");
    EXPECT_EQ(focusedKey(), "text name");
    type("text name", "x");
    EXPECT_EQ(messageOf("text name"), "");
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(from), 2);
    pump();
    EXPECT_EQ(messageOf("number to"), "") << "another field was why it was refused";
    click("Draw");
    EXPECT_EQ(output(), (Lines{"stop", "draw x"}));
    // The message stays with a new content, and goes when the panel is built anew
    gtk_editable_set_text(GTK_EDITABLE(textOfField("text name")), "");
    control->getSidebar()->selectTab(xoj::sidebar::PAGES_TAB);
    ASSERT_FALSE(content() && gtk_widget_get_mapped(content()));
    settle();
    openPanel();
    EXPECT_EQ(messageOf("text name"), "Enter something here");
}

TEST_F(PluginFields, aDisabledFieldCannotBeUsed) {
    startWith(withBlocks("set{ { kind = 'text', id = 't', label = 'T', enabled = false } }"));
    EXPECT_FALSE(gtk_widget_is_sensitive(textOfField("text t")));
}

TEST_F(PluginFields, focusAfterAnActionOfTheUser) {
    startWith(withBlocks(R"LUA(
set{ { kind = 'button', id = 'b', label = 'B', run = function() set{ { kind = 'button', id = 'b', label = 'B', run = print },
                                                                   { kind = 'text', id = 't', label = 'T' } } p:focus('t') end } }
cmd('go', function() p:focus('t') end)
)LUA"));
    letButtonsAge();
    click("B");
    EXPECT_EQ(focusedKey(), "text t");
    gtk_widget_grab_focus(xournal->getWidget());
    run("go");
    EXPECT_EQ(focusedKey(), "text t");
}

constexpr const char* SETTINGS_SCRIPT = R"LUA(
xoj.settings.add{ title = 'Stamp', fields = {
    { kind = 'text', id = 'word', label = 'Word', default = 'Paid', required = true },
    { kind = 'number', id = 'width', label = 'Width', min = 1, max = 100, default = 10 } } }
set{ 'word', 'width' }
cmd('again', function() set{ { kind = 'label', id = 'l', text = 'x' }, 'word', 'width' } end)
cmd('ask', function() report(xoj.settings.get('word') .. ' ' .. p:value('word') .. ' ' .. xoj.settings.get('width')) end)
cmd('script', function() xoj.settings.set('word', 'Seen') end)
cmd('put', function() p:setValue('width', 40) end)
)LUA";

TEST_F(PluginFields, aSettingIsShownAndStoredAtOnce) {
    startWith(withBlocks(SETTINGS_SCRIPT));
    EXPECT_EQ(typed("text word"), "Paid");
    type("text word", "!");
    run("ask");
    EXPECT_EQ(output(), Lines{"Paid! Paid! 10"});
    run("script");
    EXPECT_EQ(typed("text word"), "Seen") << "what was stored elsewhere is shown";
    run("put");
    run("ask");
    EXPECT_EQ(output().back(), "Seen Seen 40");

    // A refused value is not stored, and stays in the field
    gtk_editable_set_text(GTK_EDITABLE(textOfField("text word")), "");
    pump();
    run("again");
    run("ask");
    EXPECT_EQ(output().back(), "Seen  40");
    EXPECT_EQ(typed("text word"), "");
}

TEST_F(PluginFields, aSettingFollowsThePreferences) {
    startWith(withBlocks(SETTINGS_SCRIPT));
    control->showSettings();
    pump();
    GtkWidget* preferences = nullptr;
    GListModel* windows = gtk_window_get_toplevels();
    for (guint i = 0; i < g_list_model_get_n_items(windows); i++) {
        auto* w = static_cast<GtkWidget*>(g_list_model_get_item(windows, i));
        if (ADW_IS_PREFERENCES_WINDOW(w)) {
            preferences = w;
        }
        g_object_unref(w);
    }
    ASSERT_TRUE(preferences);
    GtkWidget* row = findWidget(preferences, [](GtkWidget* w) {
        return ADW_IS_ENTRY_ROW(w) && std::string(adw_preferences_row_get_title(ADW_PREFERENCES_ROW(w))) == "Word";
    });
    ASSERT_TRUE(row);
    // In the panel while the window is open: it shows that too
    type("text word", "?");
    settle();
    EXPECT_STREQ(gtk_editable_get_text(GTK_EDITABLE(row)), "Paid?");
    gtk_editable_set_text(GTK_EDITABLE(row), "Final");
    gtk_window_close(GTK_WINDOW(preferences));
    settle();
    EXPECT_EQ(typed("text word"), "Final");
}

/// Each kind, so that a new one cannot be forgotten: what is refused is marked, and nothing of it gets another size
TEST_F(PluginFields, aRefusedControlOfEveryKindHasTheMarkAndKeepsItsSize) {
    std::string content;
    for (const xoj::form::FieldKind& kind: xoj::form::fieldKinds()) {
        std::string f = SAMPLES.at(std::string(kind.name));
        f.insert(f.rfind('}'), ", check = function() return 'no' end ");
        content += f + ",\n";
    }
    startWith(withBlocks("set{" + content +
                         "{ kind = 'button', id = 'all', label = 'Check', needsValid = true, run = print } }"));
    const auto marked = [&](const std::string& key) {
        return findWidget(block(key), [](GtkWidget* w) { return gtk_widget_has_css_class(w, "field-refused"); });
    };
    const auto control = [&](const std::string& key) {
        GtkWidget* b = block(key);
        // The name, then the control
        return gtk_widget_get_next_sibling(gtk_widget_get_first_child(b));
    };
    std::map<std::string, std::pair<int, int>> sizes;
    for (const xoj::form::FieldKind& kind: xoj::form::fieldKinds()) {
        const std::string key = std::string(kind.name) + " " + std::string(kind.name);
        EXPECT_FALSE(marked(key)) << key;
        sizes[key] = {gtk_widget_get_width(control(key)), gtk_widget_get_height(control(key))};
    }
    runMainLoop(600);  // A button which has just appeared takes no click
    g_signal_emit_by_name(findWidget(block("button all"), [](GtkWidget* w) { return GTK_IS_BUTTON(w); }), "clicked");
    settle();
    for (const auto& [key, size]: sizes) {
        SCOPED_TRACE(key);
        EXPECT_EQ(messageOf(key), "no");
        EXPECT_TRUE(marked(key));
        EXPECT_EQ(gtk_widget_get_width(control(key)), size.first);
        EXPECT_EQ(gtk_widget_get_height(control(key)), size.second);
    }
}

TEST_F(PluginFields, at180PixelsAndWithLargeTextAndRightToLeft) {
    startWith(withBlocks(R"LUA(
set{ { kind = 'number', id = 'from', label = 'From', default = -10 },
     { kind = 'number', id = 'to', label = 'To', default = 10 },
     { kind = 'text', id = 't', label = 'A very long name of a field which needs lines', default = 'sin(x)' },
     { kind = 'switch', id = 's', label = 'Write the formula beside the graph', description = 'In small letters' },
     { kind = 'color', id = 'c', label = 'Color', default = 0x3584e4 },
     { kind = 'choice', id = 'o', label = 'Line', choices = { 'A very long choice which does not fit in the panel' } },
     { kind = 'font', id = 'f', label = 'Font', default = { name = 'Sans Bold Italic Condensed', size = 12 } },
     { kind = 'file', id = 'i', label = 'Picture' },
     { kind = 'row', id = 'r', { kind = 'text', id = 'w', label = 'Add', lines = 3 },
       { kind = 'button', id = 'add', label = 'Add', icon = 'list-add-symbolic', run = print } } }
)LUA"));
    const auto checkNumbers = [&]() {
        const auto a = boundsOf(inField("number from", [](GtkWidget* w) { return GTK_IS_SPIN_BUTTON(w); }));
        const auto b = boundsOf(inField("number to", [](GtkWidget* w) { return GTK_IS_SPIN_BUTTON(w); }));
        EXPECT_EQ(a.origin.x, b.origin.x) << "numbers which follow each other stand alike";
        EXPECT_EQ(a.size.width, b.size.width);
    };
    for (const int width: {180, 240, 320}) {
        SCOPED_TRACE(width);
        setWidth(width);
        expectInside();
        checkNumbers();
    }
    setWidth(180);
    // In a row, a field is not narrower than 100 px
    EXPECT_GE(gtk_widget_get_width(block("text w")), 100);
    int dpi = 0;
    GtkSettings* settings = gtk_settings_get_default();
    g_object_get(settings, "gtk-xft-dpi", &dpi, nullptr);
    g_object_set(settings, "gtk-xft-dpi", dpi * 3 / 2, nullptr);
    settle();
    expectInside();
    checkNumbers();
    gtk_widget_set_default_direction(GTK_TEXT_DIR_RTL);
    settle();
    expectInside();
    const auto name = boundsOf(text("Color"));
    const auto button = boundsOf(inField("color c", [](GtkWidget* w) { return GTK_IS_COLOR_DIALOG_BUTTON(w); }));
    EXPECT_GT(name.origin.x, button.origin.x) << "the name is at the start, which is on the right";
    gtk_widget_set_default_direction(GTK_TEXT_DIR_LTR);
    g_object_set(settings, "gtk-xft-dpi", dpi, nullptr);
    settle();
}

/// With the keys of the X server, which go through the window, its accelerators and the input method
TEST_F(PluginFields, keysInAFieldChooseNoToolAndEnterOfTheInputMethodRunsNothing) {
    startWith(withBlocks(ENTER));
    xoj::test::RealInput input;
    if (!input.open(gtkWindow())) {
        GTEST_SKIP() << "needs an X server";
    }
    testInputType();
    composing = false;
    imText.clear();
    const auto tool = control->getToolHandler()->getToolType();
    for (const char* key: {"text one", "text many"}) {
        g_object_set(textOfField(key), "im-module", "xoj-test", nullptr);
    }
    gtk_widget_grab_focus(textOfField("text one"));
    for (const unsigned long k: {'e', 'h', 'p'}) {
        input.tap(k);
    }
    EXPECT_EQ(typed("text one"), "ehp");
    EXPECT_EQ(control->getToolHandler()->getToolType(), tool);
    constexpr unsigned long CONTROL = 0xffe3;
    input.key(CONTROL, true);
    input.tap('z');
    input.key(CONTROL, false);
    EXPECT_NE(typed("text one"), "ehp") << "Ctrl+Z works in the text";

    for (const char* key: {"text one", "text many"}) {
        SCOPED_TRACE(key);
        gtk_widget_grab_focus(textOfField(key));
        gtk_editable_set_text(GTK_EDITABLE(textOfField("text one")), "");
        pump();
        const size_t heard = output().size();
        composing = true;
        input.tap('a');
        input.tap('b');
        input.tap(xoj::test::RealInput::RETURN);
        composing = false;
        EXPECT_EQ(typed(key), "ab") << "composed";
        EXPECT_EQ(output().size(), heard) << "no run";
        input.tap(xoj::test::RealInput::RETURN);
        EXPECT_EQ(output().size(), heard + 1) << "the next Enter is the field's";
    }
}

/// Marked text of an input method, while the script sets the content
TEST_F(PluginFields, markedTextStaysWhenTheContentIsSet) {
    startWith(withBlocks(TYPING));
    xoj::test::RealInput input;
    if (!input.open(gtkWindow())) {
        GTEST_SKIP() << "needs an X server";
    }
    testInputType();
    imText.clear();
    GtkWidget* w = textOfField("text q");
    g_object_set(w, "im-module", "xoj-test", nullptr);
    gtk_widget_grab_focus(w);
    composing = true;
    input.tap('a');
    input.tap('b');
    composing = false;
    ASSERT_EQ(imText, "ab");
    givenUp = 0;
    run("again");
    EXPECT_EQ(imText, "ab");
    EXPECT_EQ(givenUp, 0);
    EXPECT_EQ(textOfField("text q"), w);
    EXPECT_EQ(focusedKey(), "text q");
}

/// A key which is held in a field which goes away runs nothing in what comes under the keyboard
TEST_F(PluginFields, aHeldKeyDoesNotRunOn) {
    startWith(withBlocks(R"LUA(
set{ { kind = 'text', id = 't', label = 'T', run = function()
    report('run')
    set{ { kind = 'button', id = 'b', label = 'Next', run = function() report('next') end } }
end } }
)LUA"));
    xoj::test::RealInput input;
    if (!input.open(gtkWindow())) {
        GTEST_SKIP() << "needs an X server";
    }
    gtk_widget_grab_focus(textOfField("text t"));
    input.hold(xoj::test::RealInput::RETURN, 1500);
    EXPECT_EQ(output(), Lines{"run"});
}


/// Each kind: the block moves and gets other words while the user is at it
TEST_F(PluginFields, everyKindKeepsValueAndKeyboardWhenItMovesAndChanges) {
    // What the user has chosen; a file cannot be chosen by a script
    const std::map<std::string, std::string> CHOSEN = {{"switch", "true"}, {"text", "'t'"},
                                                       {"number", "4"},    {"choice", "'in'"},
                                                       {"color", "255"},   {"font", "{ name = 'Serif', size = 10 }"}};
    std::string script;
    for (const xoj::form::FieldKind& kind: xoj::form::fieldKinds()) {
        const std::string name(kind.name);
        const std::string value = CHOSEN.contains(name) ? CHOSEN.at(name) : "";
        const std::string f = SAMPLES.at(name);
        script += "cmd('one_" + name + "', function() set{ " + f + " } " +
                  (value.empty() ? "" : "p:setValue('" + name + "', " + value + ") ") + "end)\n";
        script += "cmd('moved_" + name + "', function() set{ { kind = 'column', id = 'c', " + f + " } } end)\n";
        script += "cmd('words_" + name + "', function() local f = " + f +
                  " f.label = 'Other words' f.description = 'and more' set{ { kind = 'label', text = 'New' }, f } "
                  "end)\n";
        script += "cmd('ask_" + name + "', function() local v = p:value('" + name +
                  "') report(tostring(type(v) == 'table' and v.name or v)) end)\n";
    }
    startWith(withBlocks(script));
    for (const xoj::form::FieldKind& kind: xoj::form::fieldKinds()) {
        const std::string name(kind.name);
        SCOPED_TRACE(name);
        const std::string key = name + " " + name;
        run("one_" + name);
        ASSERT_TRUE(block(key));
        if (focusedKey() != key) {  // It may have been taken over from the block which went
            ASSERT_TRUE(gtk_widget_child_focus(block(key), GTK_DIR_TAB_FORWARD));
        }
        ASSERT_EQ(focusedKey(), key);
        const size_t before = output().size();
        run("ask_" + name);
        for (const char* how: {"moved_", "words_", "one_"}) {
            SCOPED_TRACE(how);
            run(how + name);
            run("ask_" + name);
            EXPECT_EQ(focusedKey(), key);
            expectInside();
        }
        const Lines all = output();
        const Lines said(all.begin() + static_cast<long>(before), all.end());
        ASSERT_EQ(said.size(), 4U);
        EXPECT_EQ(said[1], said[0]);
        EXPECT_EQ(said[2], said[0]);
        EXPECT_EQ(said[3], said[0]);
    }
}

/// A key held on a switch whose `change` puts a button in its place presses nothing
TEST_F(PluginFields, aHeldKeyOnASwitchPressesNoButtonWhichComesInItsPlace) {
    startWith(withBlocks(R"LUA(
set{ { kind = 'switch', id = 's', label = 'S', change = function()
    report('change')
    set{ { kind = 'button', id = 'b', label = 'Next', run = function() report('next') end } }
end } }
)LUA"));
    xoj::test::RealInput input;
    if (!input.open(gtkWindow())) {
        GTEST_SKIP() << "needs an X server";
    }
    ASSERT_TRUE(gtk_widget_child_focus(block("switch s"), GTK_DIR_TAB_FORWARD));
    input.hold(' ', 1500);
    EXPECT_EQ(output(), Lines{"change"});
}

TEST_F(PluginFields, setValueCancelsAChangeWhichWaits) {
    startWith(withBlocks(R"LUA(
set{ { kind = 'text', id = 't', label = 'T', change = function(v) report('change ' .. v) end } }
cmd('put', function() p:setValue('t', 'put') end)
)LUA"));
    type("text t", "a");
    run("put");
    runMainLoop(600);
    EXPECT_EQ(output(), Lines{});
}

TEST_F(PluginFields, aRefusedSettingGivesWayWhenItIsStoredElsewhere) {
    startWith(withBlocks(SETTINGS_SCRIPT));
    gtk_editable_set_text(GTK_EDITABLE(textOfField("text word")), "");
    pump();
    run("script");
    EXPECT_EQ(typed("text word"), "Seen");
    EXPECT_EQ(messageOf("text word"), "");
}

TEST_F(PluginFields, aFileWhichTheUserPicksMayBeReadAsAPicture) {
    const fs::path picture = fs::temp_directory_path() / "xoj-b2-picked.png";
    cairo_surface_t* made = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 3, 2);
    ASSERT_EQ(cairo_surface_write_to_png(made, picture.string().c_str()), CAIRO_STATUS_SUCCESS);
    cairo_surface_destroy(made);
    // Without the permission for files, so it cannot write the report either: what it found is shown in the panel
    addPlugin("calltest",
              withBlocks(R"LUA(
local field = { kind = 'file', id = 'f', label = 'F' }
set{ field }
cmd('name', function() p:setValue('f', PICTURE) end)
cmd('read', function() set{ field, { kind = 'label', id = 'l', text = pcall(xoj.image, p:value('f')) and 'read' or 'refused' } } end)
)LUA") + "PICTURE = [==[" +
                      picture.string() + "]==]\n",
              "api=2\npermissions=\n");
    startWindow();
    openPanel();
    run("name");  // A script which names the file has not picked it
    run("read");
    EXPECT_TRUE(text("refused"));
    g_signal_emit_by_name(inField("file f", [](GtkWidget* w) { return GTK_IS_BUTTON(w); }), "clicked");
    answerChooser(picture);
    settle();
    run("read");
    EXPECT_TRUE(text("read"));
    fs::remove(picture);
}

TEST_F(PluginFields, aFocusWhichWasAskedLongAgoIsDropped) {
    startWith(withBlocks(R"LUA(
set{ { kind = 'text', id = 't', label = 'T' }, { kind = 'text', id = 'u', label = 'U' } }
cmd('go', function() p:focus('u') end)
)LUA"));
    control->getSidebar()->selectTab(xoj::sidebar::PAGES_TAB);
    ASSERT_FALSE(content() && gtk_widget_get_mapped(content()));
    settle();
    gtk_widget_grab_focus(xournal->getWidget());
    run("go");
    runMainLoop(1200);
    openPanel();
    settle();
    EXPECT_NE(focusedKey(), "text u");
    // Asked and looked at at once, it gets the keyboard
    run("go");
    EXPECT_EQ(focusedKey(), "text u");
}

TEST_F(PluginFields, aFieldWhichOnlyMovesIsNotAskedAsOneWhichWasLeft) {
    startWith(withBlocks(TYPING));
    run("requiredField");
    GtkWidget* w = textOfField("text r");
    gtk_widget_grab_focus(w);
    gtk_editable_set_text(GTK_EDITABLE(w), "");
    pump();
    run("requiredMoved");
    runMainLoop(500);
    EXPECT_EQ(focusedKey(), "text r");
    EXPECT_EQ(messageOf("text r"), "");
}

TEST_F(PluginFields, anOptionOfAToolWhichThePreferencesDoNotShowIsNoField) {
    startWith(withBlocks(R"LUA(
xoj.tools.add{ id = 't', label = 'T', press = function() end,
               options = { { kind = 'text', id = 'own', label = 'Own' } } }
try{ 'own' }
)LUA"));
    ASSERT_EQ(output().size(), 1U);
    EXPECT_NE(output().front().find("there is no setting with this name"), std::string::npos) << output().front();
}

GtkWidget* spinOf(GtkWidget* block);

/// The decimal mark of another language, while this is there. The program itself sets "C" for numbers when it starts
class DecimalComma {
public:
    DecimalComma(): before(setlocale(LC_NUMERIC, nullptr)), there(setlocale(LC_NUMERIC, "de_DE.utf8")) {}
    ~DecimalComma() { setlocale(LC_NUMERIC, before.c_str()); }
    const std::string before;
    const bool there;
};

TEST_F(PluginFields, aNumberWithADecimalCommaIsTypedAndStaysOverAMove) {
    startWith(withBlocks(R"LUA(
local n = { kind = 'number', id = 'n', label = 'N', min = 0, max = 10, step = 0.5, default = 1 }
set{ n }
cmd('moved', function() set{ { kind = 'row', id = 'r', n } } end)
-- Not as a text: Lua writes numbers with the comma of the locale too
cmd('ask', function() report(p:value('n') == 2.5 and 'two and a half' or 'another value') end)
)LUA"));
    const DecimalComma comma;
    if (!comma.there) {
        GTEST_SKIP() << "no locale de_DE here";
    }
    GtkWidget* number = spinOf(block("number n"));
    ASSERT_TRUE(gtk_widget_grab_focus(number));
    gtk_editable_set_text(GTK_EDITABLE(number), "2,5");
    run("moved");
    EXPECT_STREQ(gtk_editable_get_text(GTK_EDITABLE(number)), "2,5");
    gtk_spin_button_update(GTK_SPIN_BUTTON(number));
    settle();
    run("ask");
    EXPECT_EQ(output(), Lines{"two and a half"});
    EXPECT_STREQ(gtk_editable_get_text(GTK_EDITABLE(number)), "2,5");
}

TEST_F(PluginFields, aHalfTypedNumberDoesNoHarmWhenThePluginIsSwitchedOffOrTheProgramEnds) {
    startWith(withBlocks(R"LUA(
xoj.settings.add{ title = 'T', fields = { { kind = 'number', id = 'w', label = 'W', min = 10, max = 500,
                                            default = 100 } } }
set{ 'w', { kind = 'number', id = 'n', label = 'N', min = 10, max = 500, default = 100,
            change = function(v) report('change ' .. v) end } }
)LUA"));
    const auto halfType = [&]() {
        for (const char* key: {"number w", "number n"}) {
            GtkWidget* number = spinOf(block(key));
            ASSERT_TRUE(gtk_widget_grab_focus(number));
            gtk_editable_set_text(GTK_EDITABLE(number), "4");
        }
    };
    halfType();
    plugins().setOn("calltest", false);
    settle();
    runMainLoop(500);
    EXPECT_FALSE(content());
    plugins().setOn("calltest", true);
    settle();
    openPanel();
    halfType();  // And so the test ends: the program does too
}

GtkWidget* spinOf(GtkWidget* block) {
    GtkWidget* found = nullptr;
    const std::function<void(GtkWidget*)> visit = [&](GtkWidget* w) {
        found = !found && GTK_IS_SPIN_BUTTON(w) ? w : found;
        for (GtkWidget* c = gtk_widget_get_first_child(w); c && !found; c = gtk_widget_get_next_sibling(c)) {
            visit(c);
        }
    };
    visit(block);
    return found;
}

TEST_F(PluginFields, setValueTakesBackATextWithATab) {
    startWith(withBlocks(R"LUA(
set{ { kind = 'text', id = 't', label = 'T', lines = 3 } }
cmd('back', function() local ok, m = pcall(p.setValue, p, 't', p:value('t')) report(ok and 'ok' or m) end)
)LUA"));
    type("text t", "if x then\n\treturn");
    run("back");
    EXPECT_EQ(output(), Lines{"ok"});
}

TEST_F(PluginFields, theLongestTextIsShownWholeAndALongerOneIsAnError) {
    startWith(withBlocks(R"LUA(
set{ { kind = 'text', id = 't', label = 'T', lines = 3 }, { kind = 'text', id = 'one', label = 'One' } }
cmd('put', function() p:setValue('t', ('x'):rep(65000)) p:setValue('one', ('x'):rep(65000)) end)
cmd('more', function()
    for _, id in ipairs{ 't', 'one' } do
        local ok, message = pcall(p.setValue, p, id, ('x'):rep(65001))
        report(not ok and message:find('"' .. id .. '"', 1, true) and 'refused ' .. id or tostring(message))
    end
    local ok = pcall(set, { { kind = 'text', id = 'd', label = 'D', default = ('x'):rep(65001) } })
    report(ok and 'taken' or 'refused default')
end)
cmd('ask', function() report(#p:value('t') .. ' ' .. #p:value('one')) end)
)LUA"));
    run("put");
    run("ask");
    EXPECT_EQ(typed("text t").size(), 65000U);
    EXPECT_EQ(typed("text one").size(), 65000U);
    type("text t", "y");  // It is full
    type("text one", "y");
    run("ask");
    run("more");
    EXPECT_EQ(output(), (Lines{"65000 65000", "65000 65000", "refused t", "refused one", "refused default"}));
}

/// A setting may have been stored before there was a limit, or by hand: it is never cut and stored back
TEST_F(PluginFields, aStoredSettingWhichIsTooLongIsNeverCut) {
    addPlugin("calltest", withBlocks(R"LUA(
xoj.settings.add{ title = 'T', fields = { { kind = 'text', id = 't', label = 'T' } } }
set{ { kind = 'label', id = 'l', text = 'x' } }
cmd('show', function() set{ 't' } end)
cmd('ask', function() report(#p:value('t') .. ' ' .. #xoj.settings.get('t')) end)
)LUA"),
              "api=2\npermissions=files\n");
    startWindow();
    // As by hand: the program itself stores no more than 64 KiB
    control->getSettings()
            ->getCustomElement("pluginSettings")
            .child("calltest")
            .setString("t", "\"" + std::string(150000, 'x') + "\"");
    openPanel();
    run("show");
    EXPECT_GT(typed("text t").size(), 65000U) << "as much as an entry holds, which is not all of it";
    EXPECT_FALSE(gtk_editable_get_editable(GTK_EDITABLE(textOfField("text t"))));
    run("ask");
    EXPECT_EQ(output(), Lines{"150000 150000"});
}

TEST_F(PluginFields, ofATooLongPasteAsMuchAsFitsIsInserted) {
    startWith(withBlocks("set{ { kind = 'text', id = 't', label = 'T', lines = 3, default = 'mine' } }"));
    GtkWidget* view = textOfField("text t");
    gtk_widget_grab_focus(view);
    GtkTextBuffer* buffer = gtk_text_view_get_buffer(GTK_TEXT_VIEW(view));
    GtkTextIter from, to;
    gtk_text_buffer_get_bounds(buffer, &from, &to);
    gtk_text_buffer_select_range(buffer, &from, &to);
    GdkClipboard* clipboard = gtk_widget_get_clipboard(view);
    gdk_clipboard_set_text(clipboard, std::string(65001, 'x').c_str());
    gtk_text_buffer_paste_clipboard(buffer, clipboard, nullptr, true);
    runMainLoop(300);
    EXPECT_EQ(typed("text t"), std::string(65000, 'x'));
}

TEST_F(PluginFields, aRefusedSettingIsStoredWhenAnotherValueMakesItValid) {
    startWith(withBlocks(R"LUA(
xoj.settings.add{ title = 'Range', fields = {
    { kind = 'number', id = 'from', label = 'From', max = 100, default = 5 },
    { kind = 'number', id = 'to', label = 'To', max = 100, default = 10,
      check = function(v, all) if v < all.from then return 'too small' end end } } }
set{ 'from', 'to' }
cmd('ask', function() report(p:value('to') .. ' ' .. xoj.settings.get('to')) end)
)LUA"));
    GtkWidget* to = spinOf(block("number to"));
    gtk_widget_grab_focus(to);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(to), 3);
    gtk_widget_grab_focus(spinOf(block("number from")));
    ASSERT_TRUE(waitFor([&]() { return messageOf("number to") == "too small"; }, 2));
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(spinOf(block("number from"))), 1);
    settle();
    ASSERT_EQ(messageOf("number to"), "") << "it says that all is well";
    run("ask");
    EXPECT_EQ(output(), Lines{"3 3"});
}

TEST_F(PluginFields, restoreTheDefaultTakesThatOfTheNewContent) {
    startWith(withBlocks(R"LUA(
local function show(default) set{ { kind = 'file', id = 'f', label = 'F', default = default } } end
show('/tmp/a.png')
cmd('other', function() show('/tmp/b.png') p:setValue('f', '/tmp/c.png') end)
cmd('ask', function() report(tostring(p:value('f'))) end)
)LUA"));
    run("other");
    GtkWidget* reset =
            inField("file f", [](GtkWidget* w) { return GTK_IS_BUTTON(w) && gtk_button_get_icon_name(GTK_BUTTON(w)); });
    g_signal_emit_by_name(reset, "clicked");
    settle();
    run("ask");
    EXPECT_EQ(output(), Lines{"/tmp/b.png"});
}

TEST_F(PluginFields, aScreenReaderHearsTheColorAndTheFile) {
    startWith(withBlocks(R"LUA(
set{ { kind = 'color', id = 'c', label = 'C', default = 0x102030 },
     { kind = 'file', id = 'f', label = 'F', default = '/tmp/a.png' } }
)LUA"));
    GtkWidget* color = inField("color c", [](GtkWidget* w) { return GTK_IS_COLOR_DIALOG_BUTTON(w); });
    g_autofree char* a =
            gtk_test_accessible_check_property(GTK_ACCESSIBLE(color), GTK_ACCESSIBLE_PROPERTY_DESCRIPTION, "#102030");
    EXPECT_FALSE(a) << a;
    GtkWidget* file = inField("file f", [](GtkWidget* w) { return GTK_IS_BUTTON(w); });
    g_autofree char* b =
            gtk_test_accessible_check_property(GTK_ACCESSIBLE(file), GTK_ACCESSIBLE_PROPERTY_DESCRIPTION, "a.png");
    EXPECT_FALSE(b) << b;
}

TEST_F(PluginFields, aChangeWhichFallsIntoASaveIsCalledAfterIt) {
    startWith(withBlocks(CHANGES));
    type("text t", "a");
    control->block("Save");
    runMainLoop(600);
    control->unblock("Save");
    runMainLoop(600);
    EXPECT_EQ(output(), Lines{"change a false"});
}

TEST_F(PluginFields, aDisabledFieldDoesNotStopAButtonWhichNeedsValidFields) {
    startWith(withBlocks(R"LUA(
set{ { kind = 'text', id = 't', label = 'Title', required = true, enabled = false },
     { kind = 'button', id = 'b', label = 'Draw', needsValid = true, run = function() report('draw') end } }
)LUA"));
    letButtonsAge();
    click("Draw");
    EXPECT_EQ(output(), Lines{"draw"});
}

TEST_F(PluginFields, aKeyRightAfterSetValueGoesIntoTheNewText) {
    startWith(withBlocks(TYPING));
    EXPECT_TRUE(control->getCommands().run("calltest.put"));
    // The next key is handled before the view is brought up to date: events go first in the main loop
    GtkWidget* w = textOfField("text q");
    int at = -1;
    gtk_editable_insert_text(GTK_EDITABLE(w), "x", 1, &at);
    settle();
    run("ask");
    EXPECT_EQ(output(), Lines{"putx"});
}

TEST_F(PluginFields, aFieldWhichTheScriptEmptiesIsNotAnError) {
    startWith(withBlocks(R"LUA(
set{ { kind = 'text', id = 't', label = 'T', required = true },
     { kind = 'button', id = 'b', label = 'Add', needsValid = true, run = function() report('add') p:setValue('t', '') end } }
)LUA"));
    letButtonsAge();
    click("Add");
    ASSERT_EQ(messageOf("text t"), "Enter something here");
    type("text t", "x");
    click("Add");
    ASSERT_EQ(output(), Lines{"add"});
    EXPECT_EQ(messageOf("text t"), "") << "it was added, and nobody has typed since";
}

TEST_F(PluginFields, aHalfTypedNumberStaysWhenItsBlockMoves) {
    startWith(withBlocks(R"LUA(
local n = { kind = 'number', id = 'n', label = 'N', min = 10, max = 500, default = 100 }
set{ n }
cmd('moved', function() set{ { kind = 'row', id = 'r', n } } end)
cmd('ask', function() report(tostring(p:value('n'))) end)
)LUA"));
    GtkWidget* number = spinOf(block("number n"));
    ASSERT_TRUE(gtk_widget_grab_focus(number));
    gtk_editable_set_text(GTK_EDITABLE(number), "4");  // The first digit of 42
    run("moved");
    EXPECT_STREQ(gtk_editable_get_text(GTK_EDITABLE(number)), "4");
    EXPECT_EQ(focusedKey(), "number n");
    run("ask");
    EXPECT_EQ(output(), Lines{"100"});
}

TEST_F(PluginFields, aCheckCannotSetAValue) {
    startWith(withBlocks(R"LUA(
calls = 0
set{ { kind = 'text', id = 't', label = 'T', check = function(v)
    calls = calls + 1
    if calls < 3000 then pcall(p.setValue, p, 't', v) end
    return 'no' end },
     { kind = 'button', id = 'b', label = 'Go', needsValid = true, run = print } }
cmd('ask', function() report(calls < 100 and 'few' or 'many ' .. calls) end)
)LUA"));
    letButtonsAge();
    click("Go");
    runMainLoop(300);
    run("ask");
    EXPECT_EQ(output(), Lines{"few"});
}

/// Each change of the user is a new start here, as the change before has set the content: nothing runs without the user
TEST_F(PluginFields, aChangeWhichSetsTheContentAndFailsIsCalledOnceForEachChangeOfTheUser) {
    startWith(withBlocks(R"LUA(
local function show()
    set{ { kind = 'switch', id = 's', label = 'S', change = function(on) report('change') show2() error('broken') end } }
end
show2 = show
show()
)LUA"));
    GtkWidget* on = inField("switch s", [](GtkWidget* w) { return GTK_IS_SWITCH(w); });
    size_t shown = 0;
    for (int i = 0; i < 5; ++i) {
        gtk_switch_set_active(GTK_SWITCH(on), !gtk_switch_get_active(GTK_SWITCH(on)));
        settle();
        shown += messageDialogs().size();
        destroyMessageDialogs();
    }
    EXPECT_EQ(shown, 5U);
    EXPECT_EQ(output().size(), 5U);
    runMainLoop(600);
    EXPECT_EQ(output().size(), 5U);
}

TEST_F(PluginFields, composedTextStaysWhenItsBlockWouldMove) {
    startWith(withBlocks(TYPING));
    xoj::test::RealInput input;
    if (!input.open(gtkWindow())) {
        GTEST_SKIP() << "needs an X server";
    }
    testInputType();
    imText.clear();
    GtkWidget* w = textOfField("text q");
    g_object_set(w, "im-module", "xoj-test", nullptr);
    gtk_widget_grab_focus(w);
    composing = true;
    input.tap('a');
    input.tap('b');
    composing = false;
    ASSERT_EQ(imText, "ab");
    run("moved");
    EXPECT_EQ(imText, "ab");
}

TEST_F(PluginFields, anOpenDialogStaysWhenItsBlockWouldMove) {
    startWith(withBlocks(R"LUA(
local c = { kind = 'color', id = 'c', label = 'C', default = 0x102030 }
set{ c }
cmd('again', function() set{ { kind = 'label', id = 'l', text = 'x' }, c } end)
cmd('moved', function() set{ { kind = 'row', id = 'r', c } } end)
)LUA"));
    GtkWidget* color = inField("color c", [](GtkWidget* w) { return GTK_IS_COLOR_DIALOG_BUTTON(w); });
    const auto windows = []() { return g_list_model_get_n_items(gtk_window_get_toplevels()); };
    const guint before = windows();
    GtkWidget* press = findWidget(color, [](GtkWidget* w) { return GTK_IS_BUTTON(w); });
    ASSERT_TRUE(press);
    g_signal_emit_by_name(press, "clicked");
    settle();
    ASSERT_EQ(windows(), before + 1);
    run("again");
    EXPECT_EQ(windows(), before + 1) << "set again";
    run("moved");
    EXPECT_EQ(windows(), before + 1) << "moved";
}

/// Each number asks all numbers beside it, so their cost grows with the square
TEST_F(PluginFields, sameContentAgainIsAsFastForOneKindAsForTwo) {
    startWith(withBlocks(R"LUA(
local function show(mixed)
    local all = {}
    for i = 1, 200 do all[i] = { kind = (mixed and i % 2 == 0) and 'switch' or 'number', id = 'f' .. i, label = 'Name ' .. i }
        if all[i].kind == 'number' then all[i].default = i end end
    set(all)
end
cmd('same', function() show(false) end)
cmd('mixed', function() show(true) end)
)LUA"));
    const auto milliseconds = [&](const char* name) {
        run(name);
        // The same content again: nothing is new
        EXPECT_TRUE(control->getCommands().run(std::string("calltest.") + name));
        const gint64 start = g_get_monotonic_time();
        while (g_main_context_iteration(nullptr, false)) {}
        gtk_widget_queue_resize(content());
        int least = 0;
        gtk_widget_measure(content(), GTK_ORIENTATION_VERTICAL, 240, &least, nullptr, nullptr, nullptr);
        return (g_get_monotonic_time() - start) / 1000;
    };
    const auto mixed = milliseconds("mixed");
    EXPECT_LT(milliseconds("same"), 10 * mixed + 50) << "numbers and switches in turn need " << mixed << " ms";
}

/// As `run`: the user has asked
TEST_F(PluginFields, aChangeMayEditTheDocument) {
    startWith(withBlocks(R"LUA(
set{ { kind = 'switch', id = 's', label = 'S', change = function()
    local ok, message = pcall(xoj.document.edit, 'By change', function()
        xoj.document.page(1):layers()[1]:insert{ kind = 'text', text = 'x', x = 10, y = 10 } end)
    report(ok and 'edited' or 'refused: ' .. tostring(message)) end } }
)LUA"));
    gtk_switch_set_active(GTK_SWITCH(inField("switch s", [](GtkWidget* w) { return GTK_IS_SWITCH(w); })), true);
    settle();
    ASSERT_EQ(output().size(), 1U);
    EXPECT_EQ(output().front(), "edited");
}

// ---- Second review ----

constexpr const char* RANGE = R"LUA(
xoj.settings.add{ title = 'Range', fields = {
    { kind = 'number', id = 'from', label = 'From', max = 100, default = 5 },
    { kind = 'number', id = 'to', label = 'To', max = 100, default = 10,
      check = function(v, all) if v < all.from then return 'too small' end end } } }
cmd('both', function() set{ 'from', 'to' } end)
cmd('one', function() set{ 'to' } end)
cmd('oneAgain', function() set{ { kind = 'label', id = 'l', text = 'x' }, 'to' } end)
cmd('fromElsewhere', function() xoj.settings.set('from', 1) end)
cmd('toElsewhere', function() xoj.settings.set('to', 50) end)
cmd('ask', function() report(p:value('to') .. ' ' .. xoj.settings.get('to')) end)
)LUA";

TEST_F(PluginFields, r2_aFieldWhichWasLeftAndThenEmptiedByTheScriptIsNotAnError) {
    startWith(withBlocks(R"LUA(
set{ { kind = 'text', id = 't', label = 'T', required = true },
     { kind = 'button', id = 'b', label = 'Add', run = function() report('add') p:setValue('t', '') end } }
)LUA"));
    letButtonsAge();
    gtk_widget_grab_focus(textOfField("text t"));
    type("text t", "x");
    gtk_widget_grab_focus(button("Add"));  // As a click does
    click("Add");
    ASSERT_EQ(output(), Lines{"add"});
    runMainLoop(600);
    EXPECT_EQ(messageOf("text t"), "");
}

TEST_F(PluginFields, r2_needsValidSeesWhatAChangeDoesBeforeTheRun) {
    startWith(withBlocks(R"LUA(
set{ { kind = 'text', id = 'a', label = 'A', change = function() p:setValue('b', '') end },
     { kind = 'text', id = 'b', label = 'B', required = true, default = 'b' },
     { kind = 'button', id = 'go', label = 'Go', needsValid = true, run = function(v) report('go "' .. v.b .. '"') end } }
)LUA"));
    letButtonsAge();
    type("text a", "x");
    click("Go");
    EXPECT_EQ(output(), Lines{}) << "b is required";
}

TEST_F(PluginFields, r2_refusedSettingsWhichWaitForEachOtherAreAllStored) {
    startWith(withBlocks(R"LUA(
local fields, names = {}, {}
for i = 1, 6 do
    local after = 'n' .. (i + 1)
    names[i] = 'n' .. i
    fields[i] = { kind = 'number', id = 'n' .. i, label = 'N' .. i, max = 100, default = i,
                  check = i < 6 and function(v, all) if v > all[after] then return 'too large' end end or nil }
end
xoj.settings.add{ title = 'Row', fields = fields }
set(names)
cmd('ask', function() for i = 1, 6 do report(p:value('n' .. i) .. ' ' .. xoj.settings.get('n' .. i)) end end)
)LUA"));
    for (int i = 1; i <= 5; ++i) {
        GtkWidget* n = spinOf(block("number n" + std::to_string(i)));
        gtk_widget_grab_focus(n);
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(n), 50 + i);
        pump();
    }
    GtkWidget* last = spinOf(block("number n6"));
    gtk_widget_grab_focus(last);
    runMainLoop(500);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(last), 90);
    settle();
    for (int i = 1; i <= 5; ++i) {
        EXPECT_EQ(messageOf("number n" + std::to_string(i)), "") << i;
    }
    run("ask");
    EXPECT_EQ(output(), (Lines{"51 51", "52 52", "53 53", "54 54", "55 55", "90 90"}));
}

TEST_F(PluginFields, r2_aRefusedSettingIsStoredWhenASettingWhichIsNotShownMakesItValid) {
    startWith(withBlocks(std::string(RANGE) + "set{ 'to' }"));
    GtkWidget* to = spinOf(block("number to"));
    gtk_widget_grab_focus(to);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(to), 3);
    gtk_widget_grab_focus(xournal->getWidget());
    ASSERT_TRUE(waitFor([&]() { return messageOf("number to") == "too small"; }, 2));
    run("fromElsewhere");
    run("oneAgain");
    EXPECT_EQ(messageOf("number to"), "");
    run("ask");
    EXPECT_EQ(output(), Lines{"3 3"}) << "no message, so what is shown is stored";
}

TEST_F(PluginFields, r2_aRefusedValueDoesNotGoOverWhatWasStoredLater) {
    startWith(withBlocks(std::string(RANGE) + "set{ 'from', 'to' }"));
    GtkWidget* to = spinOf(block("number to"));
    gtk_widget_grab_focus(to);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(to), 3);
    pump();
    control->getSidebar()->selectTab(xoj::sidebar::PAGES_TAB);
    settle();
    run("toElsewhere");  // As the Preferences do
    run("fromElsewhere");
    run("ask");
    EXPECT_EQ(output().back().substr(output().back().find(' ')), " 50");
}

TEST_F(PluginFields, r2_setValueTakesBackAPasteWithWindowsLineEnds) {
    startWith(withBlocks(R"LUA(
set{ { kind = 'text', id = 't', label = 'T', lines = 3 } }
cmd('back', function() local ok, m = pcall(p.setValue, p, 't', p:value('t')) report(ok and 'ok' or m) end)
)LUA"));
    type("text t", "one\r\ntwo");
    run("back");
    EXPECT_EQ(output(), Lines{"ok"});
}

TEST_F(PluginFields, r2_aChoiceFromAnOldListIsNoValueOfTheNewOne) {
    startWith(withBlocks(R"LUA(
local function show(a, b) set{ { kind = 'choice', id = 'c', label = 'C', choices = { a, b },
                                 change = function(v) report('change ' .. v) end } } end
show('cm', 'in')
cmd('other', function() show('mm', 'ft') end)
cmd('ask', function() report(p:value('c')) end)
)LUA"));
    GtkWidget* list = inField("choice c", [](GtkWidget* w) { return GTK_IS_DROP_DOWN(w); });
    GtkWidget* press = findWidget(list, [](GtkWidget* w) { return GTK_IS_TOGGLE_BUTTON(w); });
    ASSERT_TRUE(press);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(press), true);
    settle();
    run("other");
    ASSERT_EQ(inField("choice c", [](GtkWidget* w) { return GTK_IS_DROP_DOWN(w); }), list) << "it waits";
    gtk_drop_down_set_selected(GTK_DROP_DOWN(list), 1);
    gtk_popover_popdown(GTK_POPOVER(findWidget(list, [](GtkWidget* w) { return GTK_IS_POPOVER(w); })));
    runMainLoop(600);
    run("ask");
    for (const std::string& line: output()) {
        EXPECT_FALSE(line.ends_with("in")) << line;
    }
    GtkWidget* now = inField("choice c", [](GtkWidget* w) { return GTK_IS_DROP_DOWN(w); });
    EXPECT_NE(gtk_drop_down_get_selected(GTK_DROP_DOWN(now)), GTK_INVALID_LIST_POSITION);
}

TEST_F(PluginFields, r2_aNarrowerPanelLaysOutAsIfItHadAlwaysBeenNarrow) {
    startWith(withBlocks(R"LUA(
local function show(what)
    local all = {}
    for i = 1, 45 do
        all[#all + 1] = { kind = 'number', id = 'n' .. i, label = ('i'):rep(i), min = 1, max = 40, default = 1 }
        all[#all + 1] = { kind = 'label', id = 'l' .. i, text = what }
    end
    set(all)
end
show('a')
cmd('again', function() show('b') end)
)LUA"));
    setWidth(300);
    run("again");
    setWidth(180);
    const auto beside = [&]() {
        std::string all;
        for (int i = 1; i <= 45; ++i) {
            GtkWidget* b = block("number n" + std::to_string(i));
            graphene_rect_t at;
            EXPECT_TRUE(gtk_widget_compute_bounds(spinOf(b), b, &at));
            all += at.origin.x > 0 ? '1' : '0';
        }
        return all;
    };
    const std::string before = beside();
    run("again");
    EXPECT_EQ(before, beside()) << "the same content at the same width";
}

TEST_F(PluginFields, r2_theRowOfADialogHasTheLimitToo) {
    xoj::json::Object options;
    xoj::form::put(options, "kind", {std::string("text")});
    xoj::form::put(options, "id", {std::string("t")});
    xoj::form::put(options, "label", {std::string("T")});
    const auto field = xoj::form::readField(options);
    const auto row = field->makeRow();
    row->show({std::string()});
    gtk_editable_set_text(GTK_EDITABLE(row->getWidget()), std::string(65400, 'x').c_str());
    EXPECT_TRUE(field->accept(row->getValue())) << std::get<std::string>(row->getValue().data).size();
    row->show(row->getValue());
    EXPECT_TRUE(gtk_editable_get_editable(GTK_EDITABLE(row->getWidget()))) << "the user can shorten what was typed";
}

TEST_F(PluginFields, r2_aHalfTypedNumberStaysWhenItsRangeChanges) {
    startWith(withBlocks(R"LUA(
local function show(max) set{ { kind = 'number', id = 'n', label = 'N', min = 10, max = max, default = 100 } } end
show(500)
cmd('range', function() show(600) end)
)LUA"));
    GtkWidget* number = spinOf(block("number n"));
    ASSERT_TRUE(gtk_widget_grab_focus(number));
    gtk_editable_set_text(GTK_EDITABLE(number), "4");
    run("range");
    EXPECT_STREQ(gtk_editable_get_text(GTK_EDITABLE(spinOf(block("number n")))), "4");
}

TEST_F(PluginFields, r2_anotherChangeUnderTheSameIdIsCalled) {
    startWith(withBlocks(R"LUA(
local function show(label, change) set{ { kind = 'switch', id = 's', label = label, change = change } } end
show('First question', function() error('broken') end)
cmd('next', function() show('Second question', function() report('second') end) end)
)LUA"));
    const auto turn = [&]() {
        GtkSwitch* on = GTK_SWITCH(inField("switch s", [](GtkWidget* w) { return GTK_IS_SWITCH(w); }));
        gtk_switch_set_active(on, !gtk_switch_get_active(on));
        settle();
        destroyMessageDialogs();
    };
    for (int i = 0; i < 3; ++i) {
        turn();
    }
    run("next");
    turn();
    EXPECT_EQ(output(), Lines{"second"});
}

TEST_F(PluginFields, r2_anOpenFontOrFileDialogStaysWhenItsBlockWouldMove) {
    startWith(withBlocks(R"LUA(
local f = { kind = 'font', id = 'f', label = 'F', default = { name = 'Sans', size = 12 } }
local o = { kind = 'file', id = 'o', label = 'O' }
set{ f, o }
cmd('font', function() set{ { kind = 'row', id = 'r', f }, o } end)
cmd('file', function() set{ { kind = 'row', id = 'r', f }, { kind = 'row', id = 's', o } } end)
)LUA"));
    const auto windows = []() { return g_list_model_get_n_items(gtk_window_get_toplevels()); };
    const auto close = [&]() {
        GListModel* all = gtk_window_get_toplevels();
        for (guint i = g_list_model_get_n_items(all); i-- > 0;) {
            auto* w = static_cast<GtkWindow*>(g_list_model_get_item(all, i));
            if (w != gtkWindow() && gtk_widget_get_visible(GTK_WIDGET(w))) {
                gtk_window_close(w);
            }
            g_object_unref(w);
        }
        runMainLoop(500);
    };
    const auto press = [&](GtkWidget* in) {
        GtkWidget* b = GTK_IS_BUTTON(in) ? in : findWidget(in, [](GtkWidget* w) { return GTK_IS_BUTTON(w); });
        g_signal_emit_by_name(b, "clicked");
        runMainLoop(300);
    };
    const guint before = windows();
    GtkWidget* font = inField("font f", [](GtkWidget* w) { return GTK_IS_FONT_DIALOG_BUTTON(w); });
    press(font);
    ASSERT_GT(windows(), before);
    run("font");
    EXPECT_EQ(inField("font f", [](GtkWidget* w) { return GTK_IS_FONT_DIALOG_BUTTON(w); }), font);
    EXPECT_FALSE(block("row r")) << "it waits";
    close();
    EXPECT_TRUE(block("row r"));

    press(inField("file o", [](GtkWidget* w) { return GTK_IS_BUTTON(w); }));
    run("file");
    EXPECT_FALSE(block("row s")) << "it waits";
    close();
    EXPECT_TRUE(block("row s"));
}

TEST_F(PluginFields, r2_contentWhichWaitsIsShownWhenThePanelIsHidden) {
    startWith(withBlocks(R"LUA(
local c = { kind = 'color', id = 'c', label = 'C', default = 0x102030 }
set{ c }
cmd('moved', function() set{ { kind = 'row', id = 'r', c } } end)
)LUA"));
    GtkWidget* color = inField("color c", [](GtkWidget* w) { return GTK_IS_COLOR_DIALOG_BUTTON(w); });
    g_signal_emit_by_name(findWidget(color, [](GtkWidget* w) { return GTK_IS_BUTTON(w); }), "clicked");
    settle();
    run("moved");
    ASSERT_FALSE(block("row r"));
    control->getSidebar()->selectTab(xoj::sidebar::PAGES_TAB);
    runMainLoop(300);
    openPanel();
    settle();
    EXPECT_TRUE(block("row r"));
}

TEST_F(PluginFields, r2_theDescriptionIsSaidBesideTheValue) {
    startWith(withBlocks(R"LUA(
set{ { kind = 'color', id = 'c', label = 'C', description = 'The ink', default = 0x102030 } }
)LUA"));
    GtkWidget* color = inField("color c", [](GtkWidget* w) { return GTK_IS_COLOR_DIALOG_BUTTON(w); });
    g_autofree char* wrong = gtk_test_accessible_check_property(
            GTK_ACCESSIBLE(color), GTK_ACCESSIBLE_PROPERTY_DESCRIPTION, "#102030\nThe ink");
    EXPECT_FALSE(wrong) << wrong;
}

TEST_F(PluginFields, r2_aSettingCannotBeStoredOrRemovedInACheck) {
    startWith(withBlocks(R"LUA(
xoj.settings.add{ title = 'T', fields = { { kind = 'number', id = 'a', label = 'A', max = 100, default = 1 } } }
set{ { kind = 'text', id = 't', label = 'T', check = function()
    report((pcall(xoj.settings.set, 'x', 1) and 'set' or 'no') .. ' ' ..
           (pcall(xoj.settings.remove, 'a') and 'removed' or 'no'))
    return 'no' end },
     { kind = 'button', id = 'b', label = 'Go', needsValid = true, run = print } }
)LUA"));
    letButtonsAge();
    click("Go");
    ASSERT_FALSE(output().empty());
    EXPECT_EQ(output().front(), "no no");
}

TEST_F(PluginFields, r2_whatIsTypedInASettingStaysUntilTheUserLeaves) {
    startWith(withBlocks(std::string(RANGE) + "set{ 'from', 'to' }"));
    GtkWidget* to = spinOf(block("number to"));
    gtk_widget_grab_focus(to);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(to), 3);
    pump();
    run("toElsewhere");
    EXPECT_EQ(gtk_spin_button_get_value(GTK_SPIN_BUTTON(to)), 3) << "the user is here";
    run("ask");
    EXPECT_EQ(output().back(), "3 50");
    run("fromElsewhere");  // Now 3 is valid, but the user is still here
    run("ask");
    EXPECT_EQ(output().back(), "3 50");
    gtk_widget_grab_focus(xournal->getWidget());
    runMainLoop(500);
    run("ask");
    EXPECT_EQ(output().back(), "3 3");
    EXPECT_EQ(messageOf("number to"), "");
}

/// GTK reads its button when it answers: see xoj::gui::keepWhileAsking
TEST_F(PluginFields, aPanelWhichGoesWhileItsColorOrFontWindowIsOpenDoesNoHarm) {
    startWith(withBlocks(R"LUA(
set{ { kind = 'color', id = 'c', label = 'C', default = 0x102030 },
     { kind = 'font', id = 'f', label = 'F', default = { name = 'Sans', size = 12 } } }
)LUA"));
    const xoj::sidebar_test::PoisonFreedMemory poisoned;
    GtkWidget* color = inField("color c", [](GtkWidget* w) { return GTK_IS_COLOR_DIALOG_BUTTON(w); });
    GtkWidget* font = inField("font f", [](GtkWidget* w) { return GTK_IS_FONT_DIALOG_BUTTON(w); });
    g_signal_emit_by_name(gtk_widget_get_first_child(color), "clicked");
    g_signal_emit_by_name(gtk_widget_get_first_child(font), "clicked");
    settle();
    plugins().setOn("calltest", false);
    settle();
    runMainLoop(500);
    EXPECT_FALSE(content());
}

// Expected to hold

TEST_F(PluginFields, r2ok_theNewestContentIsShownAfterADialogAndASwitchOffWhileItIsOpenDoesNoHarm) {
    startWith(withBlocks(R"LUA(
local c = { kind = 'color', id = 'c', label = 'C', default = 0x102030 }
set{ c }
n = 0
cmd('moved', function() n = n + 1 set{ { kind = 'row', id = 'r' .. n, c }, { kind = 'label', id = 'l', text = 'Text ' .. n } } end)
)LUA"));
    const auto windows = []() { return g_list_model_get_n_items(gtk_window_get_toplevels()); };
    const guint before = windows();
    const auto open = [&]() {
        GtkWidget* color = inField("color c", [](GtkWidget* w) { return GTK_IS_COLOR_DIALOG_BUTTON(w); });
        g_signal_emit_by_name(findWidget(color, [](GtkWidget* w) { return GTK_IS_BUTTON(w); }), "clicked");
        settle();
    };
    const auto closeDialog = [&]() {
        GListModel* all = gtk_window_get_toplevels();
        for (guint i = g_list_model_get_n_items(all); i-- > 0;) {
            auto* w = static_cast<GtkWindow*>(g_list_model_get_item(all, i));
            if (w != gtkWindow() && gtk_window_get_transient_for(w) == gtkWindow()) {
                gtk_window_close(w);
            }
            g_object_unref(w);
        }
        runMainLoop(400);
    };
    open();
    ASSERT_EQ(windows(), before + 1);
    for (int i = 0; i < 20; ++i) {
        EXPECT_TRUE(control->getCommands().run("calltest.moved"));
        runMainLoop(30);
    }
    EXPECT_FALSE(text("Text 20"));
    closeDialog();
    EXPECT_TRUE(text("Text 20"));
    open();
    run("moved");
    plugins().setOn("calltest", false);
    settle();
    runMainLoop(500);
    EXPECT_FALSE(content());
}

TEST_F(PluginFields, r2_aCheckWhichStoresASettingEndsAndThePanelStillFollows) {
    startWith(withBlocks(R"LUA(
calls = 0
xoj.settings.add{ title = 'T', fields = {
    { kind = 'number', id = 'a', label = 'A', max = 100, default = 0 },
    { kind = 'text', id = 't', label = 'T', check = function(v)
        calls = calls + 1
        if calls < 3000 then pcall(xoj.settings.set, 'a', calls % 50 + 1) end
        return 'no' end } } }
set{ 'a', 't' }
cmd('ask', function() report(calls < 100 and 'few' or 'many ' .. calls) end)
cmd('other', function() xoj.settings.set('a', 77) end)
)LUA"));
    type("text t", "x");
    runMainLoop(1000);
    run("ask");
    EXPECT_EQ(output(), Lines{"few"});
    run("other");
    runMainLoop(300);
    EXPECT_EQ(gtk_spin_button_get_value(GTK_SPIN_BUTTON(spinOf(block("number a")))), 77);
}

TEST_F(PluginFields, r2ok_noFunctionWhichChangesThePanelWorksInACheck) {
    startWith(withBlocks(R"LUA(
local button = { kind = 'button', id = 'b', label = 'Go', needsValid = true, run = print }
set{ { kind = 'text', id = 't', label = 'T', check = function(v)
    report((pcall(set, { button }) and 'content' or 'no') .. ' ' .. (pcall(p.setRows, p, {}) and 'rows' or 'no'))
    return 'no' end }, button }
)LUA"));
    letButtonsAge();
    click("Go");
    ASSERT_FALSE(output().empty());
    EXPECT_EQ(output().front(), "no no");
    EXPECT_TRUE(block("text t"));
}

TEST_F(PluginFields, r2ok_twoPanelsWithTheSameFieldsDoNotMix) {
    startWith(withBlocks(R"LUA(
xoj.settings.add{ title = 'T', fields = { { kind = 'number', id = 'a', label = 'A', max = 100, default = 1 } } }
q = xoj.panels.add{ id = 'q', label = 'Second', icon = 'view-list-symbolic' }
local function content(name) return { 'a', { kind = 'text', id = 't', label = 'T',
    change = function(v) report(name .. ' ' .. v) if name == 'p' then error('broken') end end } } end
set(content('p')) q:setContent(content('q'))
cmd('ask', function() report(p:value('a') .. ' ' .. q:value('a') .. ' ' .. p:value('t') .. ' "' .. q:value('t') .. '"') end)
)LUA"));
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(spinOf(block("number a"))), 9);
    type("text t", "x");
    runMainLoop(600);
    destroyMessageDialogs();
    run("ask");
    EXPECT_EQ(output(), (Lines{"p x", "9 9 x \"\""}));
}

/// As the one above, the other way around: the order in which they are tried must not matter
TEST_F(PluginFields, r2_refusedSettingsWhichWaitForEachOtherAreAllStoredBackwards) {
    startWith(withBlocks(R"LUA(
local fields, names = {}, {}
for i = 1, 6 do
    local before = 'n' .. (i - 1)
    names[i] = 'n' .. i
    fields[i] = { kind = 'number', id = 'n' .. i, label = 'N' .. i, max = 100, default = i,
                  check = i > 1 and function(v, all) if v > all[before] + 1 then return 'too large' end end or nil }
end
xoj.settings.add{ title = 'Row', fields = fields }
set(names)
cmd('ask', function() for i = 1, 6 do report(p:value('n' .. i) .. ' ' .. xoj.settings.get('n' .. i)) end end)
)LUA"));
    for (int i = 6; i >= 2; --i) {
        GtkWidget* n = spinOf(block("number n" + std::to_string(i)));
        gtk_widget_grab_focus(n);
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(n), 50 + i);
        pump();
    }
    GtkWidget* first = spinOf(block("number n1"));
    gtk_widget_grab_focus(first);
    runMainLoop(500);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(first), 90);
    settle();
    for (int i = 2; i <= 6; ++i) {
        EXPECT_EQ(messageOf("number n" + std::to_string(i)), "") << i;
    }
    run("ask");
    EXPECT_EQ(output(), (Lines{"90 90", "52 52", "53 53", "54 54", "55 55", "56 56"}));
}

/// An entry holds 65535 bytes, not letters
TEST_F(PluginFields, r2_aLongThaiTextIsNotCutByTheNextKey) {
    startWith(withBlocks(R"LUA(
set{ { kind = 'text', id = 't', label = 'T' } }
cmd('put', function() report(pcall(p.setValue, p, 't', ('ก'):rep(30000)) and 'taken' or 'refused') end)
cmd('fits', function() p:setValue('t', ('ก'):rep(21844)) end)
cmd('ask', function() report(utf8.len(p:value('t'))) end)
)LUA"));
    run("put");
    run("fits");
    GtkWidget* w = textOfField("text t");
    ASSERT_TRUE(gtk_editable_get_editable(GTK_EDITABLE(w)));
    gtk_editable_delete_text(GTK_EDITABLE(w), 0, 1);  // Delete
    pump();
    run("ask");
    EXPECT_EQ(output(), (Lines{"refused", "21843"}));
}

TEST_F(PluginFields, r2_aSettingWhoseTextIsTooLargeWhenItIsWrittenSaysSo) {
    startWith(withBlocks(R"LUA(
xoj.settings.add{ title = 'T', fields = { { kind = 'text', id = 't', label = 'T' } } }
set{ 't' }
cmd('ask', function() report(#p:value('t') .. ' ' .. #xoj.settings.get('t')) end)
)LUA"));
    gtk_widget_grab_focus(textOfField("text t"));
    gtk_editable_set_text(GTK_EDITABLE(textOfField("text t")), std::string(40000, '"').c_str());
    pump();
    gtk_widget_grab_focus(xournal->getWidget());
    runMainLoop(600);
    run("ask");
    EXPECT_TRUE(output() == Lines{"40000 40000"} || !messageOf("text t").empty())
            << "shown and stored: " << output().front() << ", and no message";
}

}  // namespace

#endif
