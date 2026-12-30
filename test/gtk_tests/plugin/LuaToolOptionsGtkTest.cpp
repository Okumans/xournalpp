/*
 * Xournal++
 *
 * The options of a plugin's tool in the style bar: what is stored and when, a refused value, and what
 * happens when the tool, the setting or the plugin goes while something of it is open
 *
 * @license GNU GPLv2 or later
 */

#include <string>
#include <vector>

#include "../StyleBarTestPeer.h"
#include "control/actions/ActionDatabase.h"
#include "gui/toolbarMenubar/model/ColorPalette.h"

#include "ToolOptionsFixture.h"

#ifdef ENABLE_PLUGINS

namespace {

constexpr const char* FOUR = R"LUA(
    { kind = "number", id = "number", label = "Number", min = 10, max = 400, step = 0.5, default = 48,
      check = function(v, all) if v == 99 then return "Not with " .. all.choice end end },
    { kind = "switch", id = "switch", label = "Center on it", shortLabel = "Centered", description = "Or not" },
    { kind = "choice", id = "choice", label = "Shape", choices = { "one", { id = "two", label = "Second" } } },
    { kind = "color", id = "color", label = "Paper", default = 0x123456 }
)LUA";

class LuaToolOptions: public ToolOptionsFixture {};

TEST_F(LuaToolOptions, theyStandInTheirOrderAndShowTheirValues) {
    startWith(toolWith(FOUR));
    EXPECT_EQ(options(), (Lines{"number", "switch", "choice", "color"}));
    EXPECT_EQ(text("number"), "Number|48.0");
    EXPECT_EQ(text("switch"), "Centered");
    EXPECT_EQ(text("choice"), "Shape|one");
    EXPECT_STREQ(gtk_widget_get_tooltip_text(GTK_WIDGET(toggle("switch"))), "Center on it\nOr not");
    control->getToolController().selectTool("xournalpp.pen");
    pump();
    EXPECT_EQ(options(), Lines{});
    EXPECT_EQ(option("number", true), nullptr);
}

TEST_F(LuaToolOptions, aNumber) {
    startWith(toolWith(FOUR));
    press(option("number"), "list-add-symbolic");
    EXPECT_EQ(stored("number"), "48.5");
    EXPECT_EQ(text("number"), "Number|48.5");
    GtkPopover* p = open("number");
    EXPECT_TRUE(hasFocus(entry(p)));
    enter(p, "9999");
    EXPECT_FALSE(isOpen(p));
    EXPECT_EQ(stored("number"), "400") << "the nearest it can have";
    GtkWidget* more = findWidget(option("number"), [](GtkWidget* w) {
        return GTK_IS_BUTTON(w) && g_strcmp0(gtk_button_get_icon_name(GTK_BUTTON(w)), "list-add-symbolic") == 0;
    });
    EXPECT_FALSE(gtk_widget_get_sensitive(more));
    open("number");
    enter(p, "many");
    EXPECT_TRUE(isOpen(p));
    EXPECT_EQ(message(p), "Enter a number");
    escape(p);

    // The slider: a step as with a key
    open("number");
    auto* slider = GTK_RANGE(findWidget(GTK_WIDGET(p), [](GtkWidget* w) { return GTK_IS_SCALE(w); }));
    EXPECT_EQ(gtk_range_get_value(slider), 400);
    gtk_editable_set_text(entry(p), "77");
    gtk_range_set_value(slider, 20.2);
    EXPECT_EQ(stored("number"), "20");
    gtk_popover_popdown(p);
    pump();
    EXPECT_EQ(stored("number"), "20") << "the slider came after the typing";
    open("number");
    EXPECT_TRUE(hasFocus(entry(p))) << "also after the slider was used";
    escape(p);

    // Back to the default forgets it
    open("number");
    enter(p, "48");
    EXPECT_EQ(stored("number"), "");
    EXPECT_EQ(text("number"), "Number|48.0");
}

TEST_F(LuaToolOptions, aSwitchAndAChoice) {
    startWith(toolWith(FOUR));
    gtk_toggle_button_set_active(toggle("switch"), true);
    EXPECT_EQ(stored("switch"), "true");
    EXPECT_TRUE(gtk_toggle_button_get_active(toggle("switch", true))) << "the one in the menu follows";
    gtk_toggle_button_set_active(toggle("switch", true), false);
    EXPECT_EQ(stored("switch"), "");
    EXPECT_FALSE(gtk_toggle_button_get_active(toggle("switch")));

    GtkPopover* p = open("choice");
    press(GTK_WIDGET(p), "Second");
    EXPECT_FALSE(isOpen(p));
    EXPECT_EQ(stored("choice"), "\"two\"");
    EXPECT_EQ(text("choice"), "Shape|Second");
    // Changes which come together are heard together
    EXPECT_TRUE(waitFor([&]() { return !output().empty(); }));
    EXPECT_EQ(output().back().substr(0, 3), "[] ");
}

TEST_F(LuaToolOptions, aColor) {
    startWith(toolWith(FOUR));
    GtkPopover* p = open("color");
    GtkWidget* swatch =
            findWidget(GTK_WIDGET(p), [](GtkWidget* w) { return gtk_widget_has_css_class(w, "style-bar-swatch"); });
    ASSERT_TRUE(swatch);
    const auto color = GPOINTER_TO_UINT(g_object_get_data(G_OBJECT(swatch), "xoj-swatch-color")) & 0xffffffU;
    g_signal_emit_by_name(swatch, "clicked");
    pump();
    EXPECT_FALSE(isOpen(p));
    EXPECT_EQ(stored("color"), std::to_string(color));
    open("color");
    EXPECT_TRUE(gtk_widget_has_css_class(swatch, "selected"));
    gtk_popover_popdown(p);
}

TEST_F(LuaToolOptions, whatIsTypedIsKeptByEnterAndByAClickElsewhereButNotByEscape) {
    startWith(toolWith(FOUR));
    GtkPopover* p = open("number");
    EXPECT_STREQ(gtk_editable_get_text(entry(p)), "48.0");
    gtk_editable_set_text(entry(p), "50");
    pump();
    EXPECT_EQ(stored("number"), "") << "not each letter";
    g_signal_emit_by_name(entry(p), "activate");
    pump();
    EXPECT_FALSE(isOpen(p));
    EXPECT_EQ(stored("number"), "50");

    open("number");
    gtk_editable_set_text(entry(p), "60");
    gtk_popover_popdown(p);
    pump();
    EXPECT_EQ(stored("number"), "60");

    open("number");
    gtk_editable_set_text(entry(p), "70");
    escape(p);
    EXPECT_EQ(stored("number"), "60");
    open("number");
    EXPECT_STREQ(gtk_editable_get_text(entry(p)), "60.0");
    gtk_popover_popdown(p);
    pump();
    EXPECT_EQ(toast(), "");
}

TEST_F(LuaToolOptions, whatIsTypedIsRefused) {
    startWith(toolWith(FOUR));
    GtkPopover* p = open("number");
    enter(p, "99");
    EXPECT_TRUE(isOpen(p));
    EXPECT_EQ(message(p), "Not with one");
    EXPECT_TRUE(gtk_widget_has_css_class(GTK_WIDGET(entry(p)), "error"));
    EXPECT_EQ(text("number"), "Number|48.0") << "the bar shows only what holds";
    gtk_editable_set_text(entry(p), "98");
    EXPECT_EQ(message(p), "");
    gtk_editable_set_text(entry(p), "99");
    escape(p);
    EXPECT_EQ(toast(), "");

    open("number");
    gtk_editable_set_text(entry(p), "99");
    gtk_popover_popdown(p);
    EXPECT_TRUE(waitFor([&]() { return !toast().empty(); }));
    EXPECT_EQ(toast(), "\"Number\" of calltest was not changed: Not with one");
    EXPECT_EQ(stored("number"), "");
    EXPECT_EQ(output(), Lines{});
}

TEST_F(LuaToolOptions, aRefusedSwitchAndStepGoBack) {
    startWith(toolWith(R"LUA(
        { kind = "switch", id = "a", label = "A", check = function() return "No" end },
        { kind = "number", id = "n", label = "N", default = 1, check = function(v) if v > 1 then return "Low" end end }
    )LUA"));
    gtk_toggle_button_set_active(toggle("a"), true);
    EXPECT_FALSE(gtk_toggle_button_get_active(toggle("a")));
    EXPECT_TRUE(waitFor([&]() { return toast() == "\"A\" of calltest was not changed: No"; })) << toast();
    press(option("n"), "list-add-symbolic");
    EXPECT_EQ(text("n"), "N|1");
    EXPECT_TRUE(waitFor([&]() { return toast() == "\"N\" of calltest was not changed: Low"; })) << toast();
    EXPECT_EQ(stored("a") + stored("n"), "");
}

TEST_F(LuaToolOptions, theScriptWritesWhileSomethingIsTyped) {
    startWith(toolWith(FOUR) + R"LUA(
        local function both(number, choice) xoj.settings.set("number", number) xoj.settings.set("choice", choice) end
        function set() both(70, "two") end
        function again() both(60, "one") end
    )LUA");
    GtkPopover* p = open("number");
    call("set");
    EXPECT_TRUE(waitFor([&]() { return text("choice") == "Shape|Second"; }));
    EXPECT_STREQ(gtk_editable_get_text(entry(p)), "70.0");
    gtk_editable_set_text(entry(p), "80");
    call("again");
    EXPECT_TRUE(waitFor([&]() { return text("choice") == "Shape|one"; }));
    EXPECT_EQ(text("number"), "Number|60.0") << "the bar shows what holds";
    EXPECT_STREQ(gtk_editable_get_text(entry(p)), "80");
    g_signal_emit_by_name(entry(p), "activate");
    EXPECT_EQ(stored("number"), "80");
}

class LuaHeldSlider: public LuaToolOptions {
protected:
    static GtkRange* slider(GtkPopover* p) {
        return GTK_RANGE(findWidget(GTK_WIDGET(p), [](GtkWidget* w) { return GTK_IS_SCALE(w); }));
    }
    void hold(GtkPopover* p, bool down) const { xoj::stylebar::StyleBarTestPeer::hold(bar(), slider(p), down); }
    /// Opens the popover and drags the slider there, without letting go
    GtkPopover* drag(double to) const {
        GtkPopover* p = open("number");
        hold(p, true);
        gtk_range_set_value(slider(p), to);
        return p;
    }
};

TEST_F(LuaHeldSlider, itStoresItsPlaceWhenItsPopoverCloses) {
    startWith(toolWith(FOUR) + "function set() xoj.settings.set('number', 60) end");
    GtkPopover* p = drag(242);
    EXPECT_EQ(text("number"), "Number|242.0") << "the number follows";
    EXPECT_EQ(stored("number"), "");
    escape(p);
    EXPECT_EQ(stored("number"), "242");
    EXPECT_EQ(text("number"), "Number|242.0");

    call("set");
    EXPECT_TRUE(waitFor([&]() { return text("number") == "Number|60.0"; }));
    open("number");
    EXPECT_EQ(gtk_range_get_value(slider(p)), 60);
    EXPECT_STREQ(gtk_editable_get_text(entry(p)), "60.0");
    hold(p, true);
    hold(p, false);
    EXPECT_EQ(stored("number"), "60") << "a press without a move changes nothing";
    gtk_popover_popdown(p);
}

TEST_F(LuaHeldSlider, theOneInTheMenuToo) {
    startWith(toolWith(FOUR));
    // Room for none of them
    auto* clamp = ADW_CLAMP(gtk_widget_get_ancestor(row(), ADW_TYPE_CLAMP));
    adw_clamp_set_maximum_size(clamp, 100);
    adw_clamp_set_tightening_threshold(clamp, 100);
    settle(100);
    gtk_menu_button_popup(GTK_MENU_BUTTON(bar().moreButton()));
    pump();
    GtkWidget* button = findWidget(option("number", true), [](GtkWidget* w) { return GTK_IS_MENU_BUTTON(w); });
    GtkPopover* p = gtk_menu_button_get_popover(GTK_MENU_BUTTON(button));
    gtk_popover_popup(p);
    pump();
    ASSERT_TRUE(gtk_widget_get_mapped(GTK_WIDGET(slider(p))));
    hold(p, true);
    gtk_range_set_value(slider(p), 242);
    EXPECT_EQ(stored("number"), "");
    gtk_popover_popdown(p);
    EXPECT_EQ(stored("number"), "242");
    EXPECT_EQ(text("number"), "Number|242.0");
    gtk_menu_button_popdown(GTK_MENU_BUTTON(bar().moreButton()));
}

TEST_F(LuaHeldSlider, theScriptWritesMeanwhile) {
    startWith(toolWith(FOUR) + "function set() xoj.settings.set('number', 60) end");
    GtkPopover* p = open("number");
    hold(p, true);
    call("set");
    EXPECT_TRUE(waitFor([&]() { return text("number") == "Number|60.0"; }));
    hold(p, false);
    EXPECT_EQ(gtk_range_get_value(slider(p)), 60);
    EXPECT_EQ(stored("number"), "60");
    gtk_popover_popdown(p);
}

TEST_F(LuaHeldSlider, itsPlaceIsRefused) {
    startWith(toolWith(FOUR));
    GtkPopover* p = drag(99);
    gtk_popover_popdown(p);
    EXPECT_TRUE(waitFor([&]() { return !toast().empty(); }));
    EXPECT_EQ(toast(), "\"Number\" of calltest was not changed: Not with one");
    EXPECT_EQ(stored("number"), "");
    EXPECT_EQ(text("number"), "Number|48.0");
    EXPECT_EQ(gtk_range_get_value(slider(p)), 48);
    open("number");
    EXPECT_STREQ(gtk_editable_get_text(entry(p)), "48.0");
    gtk_popover_popdown(p);
}

TEST_F(LuaHeldSlider, itsCheckTakesTheToolAway) {
    startWith(toolWith(R"LUA({ kind = "number", id = "number", label = "Number", min = 0, max = 400, default = 48,
                               check = function() tool:remove() end })LUA"));
    for (const bool closes: {true, false}) {
        plugins().reload("calltest");
        forgetStored();
        chooseTool();
        GtkPopover* p = drag(242);
        g_object_ref(p);
        if (closes) {
            gtk_popover_popdown(p);
        } else {
            hold(p, false);
        }
        EXPECT_TRUE(waitFor([&]() { return options().empty(); }));
        EXPECT_FALSE(isOpen(p));
        EXPECT_EQ(stored("number"), "242") << "it was accepted";
        g_object_unref(p);
    }
}

/// app.changeActionState() tells the listeners of the action at once: what they do happens while the script waits
TEST_F(LuaToolOptions, aClickWhileTheScriptWaits) {
    startWith(toolWith(FOUR) + R"LUA(
        function wait()
            local start = os.clock()
            while os.clock() - start < 0.1 do end
            app.changeActionState("grid-snapping", not app.getActionState("grid-snapping"))
            report("goes on")
        end
    )LUA");
    auto action = control->getActionDatabase()->getAction(Action::GRID_SNAPPING);
    std::function<void()> user = [&]() {
        GtkPopover* p = open("number");
        gtk_editable_set_text(entry(p), "99");
        g_signal_emit_by_name(entry(p), "activate");
        EXPECT_EQ(message(p), "Not with one");
        gtk_editable_set_text(entry(p), "98");
        g_signal_emit_by_name(entry(p), "activate");
        EXPECT_FALSE(isOpen(p));
    };
    const gulong handler = g_signal_connect(
            action.get(), "notify::state",
            G_CALLBACK(+[](GObject*, GParamSpec*, gpointer fn) { (*static_cast<std::function<void()>*>(fn))(); }),
            &user);
    call("wait");
    g_signal_handler_disconnect(action.get(), handler);
    EXPECT_EQ(stored("number"), "98");
    EXPECT_TRUE(waitFor([&]() { return output().size() == 2; }));
    EXPECT_EQ(output(), (Lines{"goes on", "[] number"}));
}

TEST_F(LuaToolOptions, screenReadersGetTheNameAndTheValue) {
    startWith(toolWith(R"LUA(
        { kind = "number", id = "number", label = "Number", description = "Of all", min = 1, max = 9, default = 5 },
        { kind = "choice", id = "choice", label = "Shape", description = "Of it", choices = { "one", "two" } },
        { kind = "color", id = "color", label = "Paper", description = "Of the sheet", default = 0x123456 }
    )LUA"));
    const auto expectName = [this](const char* id, const std::string& name) {
        GtkWidget* button = findWidget(option(id), [](GtkWidget* w) { return GTK_IS_MENU_BUTTON(w); });
        g_autofree char* problem = gtk_test_accessible_check_property(
                GTK_ACCESSIBLE(button), GTK_ACCESSIBLE_PROPERTY_LABEL, name.c_str(), nullptr);
        EXPECT_STREQ(problem, nullptr) << id;
        const std::string tooltip = gtk_widget_get_tooltip_text(button);
        EXPECT_NE(tooltip.find("\nOf "), std::string::npos) << tooltip;
    };
    expectName("number", "Number, 5");
    expectName("choice", "Shape, one");
    expectName("color", "Paper, #123456");
    GtkPopover* p = open("color");
    g_signal_emit_by_name(
            findWidget(GTK_WIDGET(p), [](GtkWidget* w) { return gtk_widget_has_css_class(w, "style-bar-swatch"); }),
            "clicked");
    pump();
    expectName("color", "Paper, " + control->getPalette().getColorAt(0).getName());
}

TEST_F(LuaToolOptions, aSettingOfThePreferencesIsOneToo) {
    startWith(R"LUA(
        function group(choices)
            g = xoj.settings.add{ fields = { { kind = "choice", id = "c", label = "C", choices = choices },
                                             { kind = "switch", id = "other", label = "Other" } } }
        end
        group{ "a", "b" }
        function change() g:remove() group{ "x", "y" } end
        function drop() g:remove() end
        function back() group{ "a" } end
    )LUA" + toolWith(R"LUA("c", { kind = "switch", id = "own", label = "Own" })LUA"));
    EXPECT_EQ(options(), (Lines{"c", "own"}));
    const Plugin* plugin = plugins().find("calltest");
    ASSERT_EQ(plugin->getFieldGroups().size(), 2U);
    EXPECT_TRUE(plugin->getFieldGroups()[0]->inPreferences);
    EXPECT_FALSE(plugin->getFieldGroups()[1]->inPreferences);

    GtkPopover* p = open("c");
    g_object_ref(p);
    call("change");
    EXPECT_EQ(text("c"), "C|x");
    EXPECT_FALSE(isOpen(p));
    g_object_unref(p);
    EXPECT_EQ(options(), (Lines{"c", "own"}));
    call("drop");
    EXPECT_EQ(options(), Lines{"own"});
    call("back");
    EXPECT_EQ(options(), (Lines{"c", "own"}));
}

TEST_F(LuaToolOptions, theOnesOfAToolGoWithIt) {
    startWith(toolWith("{ kind = 'switch', id = 'own', label = 'Own', default = true }") + R"LUA(
        function drop() tool:remove() report(xoj.settings.get("own")) end
        function again() tool:remove() add() tool:select() report(xoj.settings.get("own")) end
    )LUA");
    gtk_toggle_button_set_active(toggle("own"), false);
    settle(50);
    call("again");
    settle(50);
    EXPECT_EQ(options(), Lines{"own"});
    EXPECT_EQ(output().back(), "false");
    call("drop");
    EXPECT_TRUE(waitFor([&]() { return options().empty(); })) << "they slide out with the bar";
    EXPECT_EQ(output().back(), "false") << "what is stored stays";
    EXPECT_TRUE(plugins().find("calltest")->getFieldGroups().empty());
}

TEST_F(LuaToolOptions, anotherToolDropsWhatIsTyped) {
    startWith(toolWith(FOUR));
    GtkPopover* p = open("number");
    g_object_ref(p);
    gtk_editable_set_text(entry(p), "77");
    control->getToolController().selectTool("xournalpp.pen");
    settle(50);
    EXPECT_FALSE(isOpen(p));
    EXPECT_EQ(stored("number"), "");
    g_object_unref(p);

    // Nothing piles up
    const size_t handlers = bar().handlerCount();
    for (int i = 0; i < 20; ++i) {
        chooseTool();
        EXPECT_GT(bar().handlerCount(), handlers);
        control->getToolController().selectTool("xournalpp.pen");
        pump();
        ASSERT_EQ(bar().handlerCount(), handlers) << i;
    }
}

TEST_F(LuaToolOptions, thePluginGoesWithAnOpenPopover) {
    startWith(toolWith(FOUR));
    for (const bool reload: {true, false}) {
        for (const char* id: {"number", "choice", "color"}) {
            chooseTool();
            GtkPopover* p = open(id);
            g_object_ref(p);
            if (GtkEditable* line = entry(p)) {
                gtk_editable_set_text(line, "77");
            }
            if (reload) {
                plugins().reload("calltest");
            } else {
                plugins().setOn("calltest", false);
            }
            EXPECT_FALSE(isOpen(p)) << id;
            // Whoever still holds the widgets reaches nobody
            g_signal_emit_by_name(p, "closed");
            if (GtkEditable* line = entry(p)) {
                g_signal_emit_by_name(line, "activate");
            }
            settle(20);
            EXPECT_EQ(stored("number"), "");
            g_object_unref(p);
            plugins().setOn("calltest", true);
        }
    }
}

TEST_F(LuaToolOptions, thePluginGoesBetweenTheClickAndItsDelivery) {
    startWith(toolWith(FOUR));
    for (const bool reload: {false, true}) {
        chooseTool();
        gtk_toggle_button_set_active(toggle("switch"), !gtk_toggle_button_get_active(toggle("switch")));
        EXPECT_EQ(output(), Lines{});
        if (reload) {
            plugins().reload("calltest");
        } else {
            plugins().setOn("calltest", false);
        }
        settle(50);
        EXPECT_EQ(stored("switch"), reload ? "" : "true") << "the change itself holds";
        plugins().setOn("calltest", true);
        settle(50);
    }
}

TEST_F(LuaToolOptions, aCheckMayTakeItsToolAway) {
    startWith(toolWith("{ kind = 'switch', id = 'own', label = 'Own', check = function() tool:remove() end }"));
    gtk_toggle_button_set_active(toggle("own"), true);
    EXPECT_TRUE(waitFor([&]() { return options().empty(); }));
    EXPECT_FALSE(control->getToolController().selectTool("calltest.t"));
    EXPECT_TRUE(plugins().find("calltest")->getFieldGroups().empty());
    EXPECT_EQ(stored("own"), "true") << "it was accepted";
}

/// The window for any color, or nullptr
GtkWindow* colorWindow() {
    GtkWindow* found = nullptr;
    GListModel* windows = gtk_window_get_toplevels();
    for (guint i = 0; i < g_list_model_get_n_items(windows); ++i) {
        auto* w = static_cast<GtkWindow*>(g_list_model_get_item(windows, i));
        if (g_strcmp0(G_OBJECT_TYPE_NAME(w), "GtkColorChooserDialog") == 0 && gtk_widget_get_visible(GTK_WIDGET(w))) {
            found = w;
        }
        g_object_unref(w);
    }
    return found;
}

TEST_F(LuaToolOptions, aCheckTakesItsToolAwayWhenAWindowAnswers) {
    // It refuses the value as well: there is nobody left to tell it
    startWith(toolWith("{ kind = 'color', id = 'own', label = 'Own', default = 0x123456, "
                       "check = function() tool:remove() return 'No' end }"));
    GtkWidget* label = findWidget(GTK_WIDGET(open("own")), [](GtkWidget* w) {
        return GTK_IS_LABEL(w) && std::string("Custom Color…") == gtk_label_get_text(GTK_LABEL(w));
    });
    ASSERT_TRUE(label);
    g_signal_emit_by_name(gtk_widget_get_ancestor(label, GTK_TYPE_BUTTON), "clicked");
    ASSERT_TRUE(waitFor([]() { return colorWindow() != nullptr; }));
    G_GNUC_BEGIN_IGNORE_DEPRECATIONS
    const GdkRGBA red{1, 0, 0, 1};
    gtk_color_chooser_set_rgba(GTK_COLOR_CHOOSER(colorWindow()), &red);
    gtk_dialog_response(GTK_DIALOG(colorWindow()), GTK_RESPONSE_OK);
    G_GNUC_END_IGNORE_DEPRECATIONS
    EXPECT_TRUE(waitFor([&]() { return options().empty(); }));
    EXPECT_FALSE(colorWindow());
    EXPECT_EQ(stored("own"), "");
}

TEST_F(LuaToolOptions, theScriptTakesThemAwayWhenOneChanges) {
    // The tool and its bar stay
    startWith(R"LUA(
        local group
        function fields()
          group = xoj.settings.add{ fields = {
            { kind = "switch", id = "s", label = "S" }, { kind = "number", id = "n", label = "N", default = 0 },
          } }
        end
        fields()
        xoj.events.on("settingsChanged", function() group:remove() end)
    )LUA" + toolWith(R"LUA("s", { kind = "switch", id = "own", label = "Own" }, "n")LUA"));
    const Lines all{"s", "own", "n"};
    const auto expectGone = [&](const char* id, const char* value) {
        EXPECT_TRUE(waitFor([&]() { return options() == Lines{"own"}; })) << id;
        settle(20);
        EXPECT_EQ(option("s"), nullptr);
        EXPECT_EQ(option("n", true), nullptr);
        EXPECT_EQ(stored(id), value);
        call("fields");
        EXPECT_EQ(options(), all) << "in their old order";
    };
    ASSERT_EQ(options(), all);
    gtk_toggle_button_set_active(toggle("s"), true);
    expectGone("s", "true");
    press(option("n"), "list-add-symbolic");
    expectGone("n", "1");
    enter(open("n"), "5");
    expectGone("n", "5");
}

TEST_F(LuaToolOptions, theyDoNotCountAsGroupsOfSettings) {
    startWith("for n = 1, 16 do\n"
              "  xoj.settings.add{ fields = { { kind = 'switch', id = 's' .. n, label = 'S' } } }\nend\n" +
              toolWith("{ kind = 'switch', id = 'own', label = 'Own' }") +
              "report((pcall(xoj.settings.add, { fields = { { kind = 'switch', id = 'x', label = 'S' } } })))");
    EXPECT_EQ(options(), Lines{"own"});
    EXPECT_EQ(output(), Lines{"false"});
}

class LuaToolOptionsErrors: public LuaApiTest {};

TEST_F(LuaToolOptionsErrors, aBadOneAddsNothing) {
    struct Case {
        const char* options;
        const char* error;
    };
    const Case cases[] = {
            {"{ 'wdth' }", "xoj.tools.add: option 1 (\"wdth\"): there is no field with this id. Add it with "
                           "xoj.settings.add first"},
            {"{ 'width', { kind = 'switch', id = 'width', label = 'W' } }",
             "xoj.tools.add: option 2 (\"width\"): there is a setting with this id already. To use it, write only its "
             "id"},
            {"{ 'width', 'width' }", "xoj.tools.add: option 2 (\"width\"): it is there twice"},
            {"{ { kind = 'switch', id = 'a', label = 'A' }, { kind = 'switch', id = 'a', label = 'A' } }",
             "xoj.tools.add: option 2 (\"a\"): it is there twice"},
            {"{ { kind = 'number', id = 'a', label = 'A' } }",
             "xoj.tools.add: option 1 (\"a\"): it needs a \"default\": a whole number"},
            {"{ { kind = 'text', id = 'a', label = 'A' } }",
             "xoj.tools.add: option 1 (\"a\"): the style bar has the kinds"},
            {"{ 5 }", "xoj.tools.add: option 1: it must be a table"},
            {"{ width = 'width' }", "xoj.tools.add: \"options\" must be a list of ids of settings and of tables"},
            {"{}", "xoj.tools.add: \"options\" must be a list of ids of settings and of tables"},
            {"'width'", "xoj.tools.add: \"options\" must be a list of ids of settings and of tables"},
            {"many", "xoj.tools.add: a tool has at most 8 options"},
    };
    std::string script = "xoj.settings.add{ fields = { { kind = 'switch', id = 'width', label = 'W' } } }\n"
                         "many = {} for n = 1, 9 do many[n] = { kind = 'switch', id = 'm' .. n, label = 'M' } end\n"
                         "function try(options)\n"
                         "  local ok, e = pcall(xoj.tools.add, { id = 't', label = 'T', press = print,\n"
                         "                                       options = options })\n"
                         "  report(ok, e)\nend\n";
    for (const Case& c: cases) {
        script += "try(" + std::string(c.options) + ")\n";
    }
    script += "try{ { kind = 'switch', id = 'a', label = 'A' }, 'width' }\n";
    TestPlugin& p = load(script);
    ASSERT_TRUE(p.valid()) << p.loadProblem();
    const auto lines = p.output();
    ASSERT_EQ(lines.size(), std::size(cases) + 1);
    for (size_t n = 0; n < std::size(cases); ++n) {
        EXPECT_EQ(lines[n].substr(0, 6), "false ") << cases[n].options;
        EXPECT_NE(lines[n].find(cases[n].error), std::string::npos) << lines[n];
    }
    EXPECT_EQ(lines.back().substr(0, 4), "true") << lines.back();
}

}  // namespace

#endif
