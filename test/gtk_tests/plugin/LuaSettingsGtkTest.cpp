/*
 * Xournal++
 *
 * xoj.settings.add: what a script reads and writes, and the page of the preferences where the user changes it
 *
 * @license GNU GPLv2 or later
 */

#include <iostream>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "control/Control.h"
#include "control/settings/Settings.h"
#include "gui/MainWindow.h"
#include "gui/Toast.h"
#include "plugin/Plugin.h"
#include "plugin/PluginController.h"
#include "plugin/PluginSettings.h"

#include "FormDriver.h"
#include "InstalledPluginFixture.h"
#include "LuaApiFixture.h"
#include "PluginManagerDriver.h"
#include "WaitFor.h"

#ifdef ENABLE_PLUGINS

namespace {

using Strings = std::vector<std::string>;

void clearPluginSettings(Control& control) { control.getSettings()->getCustomElement("pluginSettings").clear(); }

/// Without the page
class LuaSettingsTest: public LuaApiTest {
protected:
    void SetUp() override {
        LuaApiTest::SetUp();
        clearPluginSettings(*control);  // The tests share the settings file of the test run
    }
    void TearDown() override {
        clearPluginSettings(*control);
        LuaApiTest::TearDown();
    }
    xoj::plugin::PluginSettings stored(const std::string& id = "test") { return {*control->getSettings(), id}; }
};

constexpr const char* FIELDS = R"LUA(
    group = xoj.settings.add{ title = "All", fields = {
        { kind = "switch", id = "switch", label = "Switch", default = true },
        { kind = "text", id = "text", label = "Text", default = "a" },
        { kind = "number", id = "whole", label = "Whole", min = 10, max = 50, default = 20 },
        { kind = "number", id = "half", label = "Half", step = 0.5, default = 20 },
        { kind = "choice", id = "choice", label = "Choice", choices = { "cm", "in" } },
        { kind = "color", id = "color", label = "Color", default = 0x102030 },
        { kind = "font", id = "font", label = "Font", default = { name = "Sans Bold", size = 12 } },
        { kind = "file", id = "file", label = "File" } } }
    function show(...)
        for _, id in ipairs{...} do
            local v = xoj.settings.get(id)
            report(id, type(v) == "table" and v.name .. " " .. v.size or v)
        end
    end
)LUA";

TEST_F(LuaSettingsTest, aFieldHasItsDefault) {
    TestPlugin& p = load(std::string("report(xoj.settings.get('text'))") + FIELDS + R"LUA(
        show("switch", "text", "whole", "half", "choice", "color", "font", "file", "other")
        report(math.type(xoj.settings.get("whole")), #xoj.settings.names()))LUA");
    ASSERT_TRUE(p.valid()) << p.loadProblem();
    EXPECT_EQ(p.output(), (Strings{"nil", "switch true", "text a", "whole 20", "half 20", "choice cm", "color 1056816",
                                   "font Sans Bold 12", "file false", "other nil", "integer 0"}));
}

TEST_F(LuaSettingsTest, whatDoesNotFitIsReadAsWhatFitsAndStays) {
    const std::vector<std::pair<const char*, const char*>> texts{
            {"switch", "3"},      {"text", "false"},  {"whole", "400"}, {"half", "2.44"},
            {"choice", "\"mm\""}, {"color", "\"x\""}, {"font", "{bro"}, {"file", "\"/gone/away.png\""}};
    for (const auto& [name, text]: texts) {
        stored().set(name, text);
    }
    TestPlugin& p = load(std::string(FIELDS) + R"LUA(
        show("switch", "text", "whole", "half", "choice", "color", "font", "file"))LUA");
    EXPECT_EQ(p.output(), (Strings{"switch true", "text a", "whole 50", "half 2.4", "choice cm", "color 1056816",
                                   "font Sans Bold 12", "file /gone/away.png"}));
    for (const auto& [name, text]: texts) {
        EXPECT_EQ(stored().get(name), text) << name;
    }
}

TEST_F(LuaSettingsTest, setTakesWhatTheFieldCanHave) {
    TestPlugin& p = load(std::string(FIELDS) + R"LUA(
        local function refused(name, value)
            local ok, e = pcall(xoj.settings.set, name, value)
            report(ok, (tostring(e):gsub("^.-: ", "")))
        end
        refused("switch", 1)
        refused("text", 1)
        refused("whole", 5)
        refused("whole", 10.5)
        refused("choice", "mm")
        refused("color", -1)
        refused("font", "Sans")
        refused("file", 1)
        report(#xoj.settings.names())
        xoj.settings.set("whole", 20)
        xoj.settings.set("choice", "in")
        xoj.settings.set("other", { 1 })
        report(table.concat(xoj.settings.names(), " "))
        show("choice")
        xoj.settings.remove("choice")
        show("choice")
        group:remove()
        group:remove()
        show("whole", "choice")
        xoj.settings.set("whole", "free again"))LUA");
    ASSERT_TRUE(p.valid()) << p.loadProblem();
    const Strings out = p.output();
    ASSERT_EQ(out.size(), 14U);
    for (size_t n = 0; n < 8; ++n) {
        EXPECT_EQ(out[n].rfind("false ", 0), 0U) << out[n];
        EXPECT_NE(out[n].find("must be"), std::string::npos) << out[n];
    }
    EXPECT_NE(out[2].find("the setting \"whole\" must be a whole number from 10 to 50"), std::string::npos) << out[2];
    EXPECT_EQ(Strings(out.begin() + 8, out.end()),
              (Strings{"0", "choice other whole", "choice in", "choice cm", "whole 20", "choice nil"}));
}

TEST_F(LuaSettingsTest, aBadGroupIsAnErrorAndAddsNothing) {
    TestPlugin& p = load(R"LUA(
        local function refused(opts)
            local ok, e = pcall(xoj.settings.add, opts)
            report(ok, (tostring(e):gsub("^.-main.lua:%d+: ", "")))
        end
        local function field(id) return { kind = "switch", id = id, label = id } end
        refused(nil)
        refused{}
        refused{ fields = {} }
        refused{ fields = { field("a") }, name = "x" }
        refused{ fields = { field("a"), field("a") } }
        refused{ fields = { field("a"), { kind = "number", id = "w", label = "W", default = 1, maximum = 3 } } }
        report(xoj.settings.get("a"))
        xoj.settings.add{ fields = { field("a") } }
        refused{ fields = { field("b"), field("a") } }
        report(xoj.settings.get("b"))
        for n = 2, 16 do last = xoj.settings.add{ fields = { field("f" .. n) } } end
        refused{ fields = { field("c") } }
        last:remove()
        xoj.settings.add{ fields = { field("c") } }
        report(pcall(last.remove))
        report(xoj.settings.get("c")))LUA");
    ASSERT_TRUE(p.valid()) << p.loadProblem();
    const Strings out = p.output();
    ASSERT_EQ(out.size(), 12U);
    for (const size_t n: {0, 1, 2, 3, 4, 5, 7, 9, 10}) {
        EXPECT_EQ(out[n].rfind("false ", 0), 0U) << out[n];
    }
    EXPECT_NE(out[5].find("xoj.settings.add: field 2 (\"w\"): a number has no option \"maximum\""), std::string::npos)
            << out[5];
    EXPECT_NE(out[7].find("the setting \"a\" is in another group"), std::string::npos) << out[7];
    EXPECT_NE(out[9].find("16 groups"), std::string::npos) << out[9];
    EXPECT_EQ(out[6], "nil");
    EXPECT_EQ(out[8], "nil");
    EXPECT_EQ(out[11], "false");
}

TEST_F(LuaSettingsTest, readingOneInAGestureIsCheap) {
    TestPlugin& p = load(std::string(FIELDS) + R"LUA(
        xoj.settings.set("font", { name = "Noto Sans Condensed Semi-Bold Italic", size = 12.5 })
        xoj.settings.set("whole", 30)
        for n = 1, 40 do xoj.settings.set("more" .. n, ("x"):rep(1000)) end
        for _, name in ipairs{ "whole", "font", "color" } do
            local before = os.clock()
            for _ = 1, 10000 do xoj.settings.get(name) end
            report(string.format("%s %.2f", name, (os.clock() - before) * 100))
        end)LUA");
    ASSERT_TRUE(p.valid()) << p.loadProblem();
    for (const std::string& line: p.output()) {
        printf("[ MEASURED ] xoj.settings.get: %s microseconds\n", line.c_str());
    }
    EXPECT_EQ(p.output().size(), 3U);
}

/// The preferences which are open, or nullptr
GtkWindow* preferences() {
    GtkWindow* found = nullptr;
    GListModel* windows = gtk_window_get_toplevels();
    for (guint i = 0; i < g_list_model_get_n_items(windows); i++) {
        auto* w = static_cast<GtkWindow*>(g_list_model_get_item(windows, i));
        if (ADW_IS_PREFERENCES_WINDOW(w) && gtk_widget_get_visible(GTK_WIDGET(w))) {
            found = w;
        }
        g_object_unref(w);
    }
    return found;
}

/// The preferences with the page of the plugins
class PageDriver: public FormDriver {
public:
    explicit PageDriver(Control& control): FormDriver(nullptr) {
        if (!preferences()) {
            control.showSettings();
            ToolFixture::pump();
        }
        root = GTK_WIDGET(preferences());
        EXPECT_TRUE(root);
        if (GtkWidget* p = page()) {
            adw_preferences_window_set_visible_page(ADW_PREFERENCES_WINDOW(root), ADW_PREFERENCES_PAGE(p));
            ToolFixture::pump();
        }
    }

    GtkWidget* page() const {
        return findWidget(root, [](GtkWidget* w) {
            return ADW_IS_PREFERENCES_PAGE(w) &&
                   std::string("Plugins") == adw_preferences_page_get_title(ADW_PREFERENCES_PAGE(w));
        });
    }
    Strings headings() const {
        Strings result;
        if (GtkWidget* p = page()) {
            findWidget(p, [&](GtkWidget* w) {
                if (ADW_IS_PREFERENCES_GROUP(w)) {
                    result.emplace_back(adw_preferences_group_get_title(ADW_PREFERENCES_GROUP(w)));
                }
                return false;
            });
        }
        return result;
    }
    void close() const {
        gtk_window_close(GTK_WINDOW(root));
        ToolFixture::pump();
        EXPECT_FALSE(preferences());
    }
};

/// The texts on the toast of this overlay
std::string toastText(GtkWidget* overlay) {
    std::string text;
    findWidget(overlay, [&](GtkWidget* w) {
        if (GTK_IS_LABEL(w) && gtk_widget_get_mapped(w)) {
            for (GtkWidget* p = gtk_widget_get_parent(w); p && p != overlay; p = gtk_widget_get_parent(p)) {
                if (std::string("toast") == gtk_widget_get_css_name(p)) {
                    text += gtk_label_get_text(GTK_LABEL(w));
                    break;
                }
            }
        }
        return false;
    });
    return text;
}

class LuaSettingsPageTest: public InstalledPluginTest {
protected:
    void TearDown() override {
        if (GtkWindow* w = preferences()) {
            gtk_window_destroy(w);
            pump();
        }
        clearPluginSettings(*control);
        InstalledPluginTest::TearDown();
    }
    void startWith(const std::string& script) {
        install(script);
        clearPluginSettings(*control);
    }
    PluginController& plugins() const { return *control->getPluginController(); }
    xoj::plugin::PluginSettings stored(const std::string& id = "calltest") { return {*control->getSettings(), id}; }
    /// Runs a function of the script
    void call(const std::string& function, const std::string& id = "calltest") {
        const Plugin* plugin = plugins().find(id);
        ASSERT_TRUE(plugin);
        EXPECT_TRUE(const_cast<Plugin*>(plugin)->call(function));
        pump();
    }
};

constexpr const char* STAMP = R"LUA(
xoj.settings.add{ title = "Stamp", description = "a < b & c", fields = {
    { kind = "number", id = "width", label = "Width", min = 10, max = 400, default = 48 },
    { kind = "text", id = "name", label = "Name", default = "me",
      check = function(v, all) if v == "bad" then return "Not with " .. all.width end end },
    { kind = "switch", id = "center", label = "Center", default = true } } }
xoj.events.on("settingsChanged", function(c) report("[" .. c.origin .. "] " .. table.concat(c.names, ";")) end)
function set() xoj.settings.set("width", 70) xoj.settings.set("name", "script") end
)LUA";

TEST_F(LuaSettingsPageTest, itIsThereOnlyWithSettings) {
    startWith("function add() group = xoj.settings.add{ fields = { { kind = 'switch', id = 'a', label = 'A' } } } end\n"
              "function drop() group:remove() end");
    const PageDriver driver(*control);
    EXPECT_FALSE(driver.page());
    call("add");
    EXPECT_TRUE(xoj::test::waitFor([&]() { return driver.page() != nullptr; }));
    EXPECT_EQ(driver.headings(), Strings{"calltest"});
    call("drop");
    EXPECT_TRUE(xoj::test::waitFor([&]() { return driver.page() == nullptr; }));
    call("add");
    EXPECT_TRUE(xoj::test::waitFor([&]() { return driver.page() != nullptr; }));
    driver.close();
    EXPECT_FALSE(messageDialogs().size());
}

TEST_F(LuaSettingsPageTest, theGroupsStandUnderTheirPlugins) {
    const std::string two = "for _, n in ipairs{ 'Z', 'A' } do xoj.settings.add{ title = n, fields = {"
                            "{ kind = 'switch', id = n, label = n .. name } } } end";
    addPlugin("beta", "name = 'beta'\n" + two);
    addPlugin("alpha", "name = 'alpha'\n" + two);
    start();
    const PageDriver driver(*control);
    EXPECT_EQ(driver.headings(), (Strings{"alpha: Z", "alpha: A", "beta: Z", "beta: A"}));
    // Behind the pages which people know
    EXPECT_EQ(gtk_widget_get_next_sibling(driver.page()), nullptr);
}

TEST_F(LuaSettingsPageTest, whatTheUserChangedIsStoredTogetherAtTheClose) {
    startWith(STAMP);
    const PageDriver driver(*control);
    driver.type("Width", "60");  // Not finished with Enter
    driver.turn("Center", false);
    EXPECT_FALSE(stored().get("center"));
    driver.close();
    EXPECT_EQ(stored().get("width"), "60");
    EXPECT_EQ(stored().get("center"), "false");
    EXPECT_FALSE(stored().get("name")) << "nobody touched it";
    EXPECT_EQ(output(), Strings{"[] center;width"});
}

TEST_F(LuaSettingsPageTest, nothingChangedStoresNothing) {
    startWith(STAMP);
    stored().set("width", "1000");
    {
        const PageDriver driver(*control);
        EXPECT_EQ(driver.text("Width"), "400");
        driver.turn("Center", false);
        driver.turn("Center", true);
        driver.close();
    }
    EXPECT_EQ(stored().get("width"), "1000") << "reading does not repair";
    EXPECT_FALSE(stored().get("center"));
    EXPECT_EQ(output(), Strings{});
}

TEST_F(LuaSettingsPageTest, backToTheDefaultForgetsTheSetting) {
    startWith(STAMP);
    stored().set("width", "60");
    const PageDriver driver(*control);
    driver.type("Width", "48");
    driver.close();
    EXPECT_FALSE(stored().get("width"));
    EXPECT_EQ(output(), Strings{"[] width"});
}

TEST_F(LuaSettingsPageTest, theScriptWritesWhileItIsOpen) {
    startWith(STAMP);
    const PageDriver driver(*control);
    driver.type("Name", "user");
    call("set");
    EXPECT_TRUE(xoj::test::waitFor([&]() { return driver.text("Width") == "70"; }));
    EXPECT_EQ(driver.text("Name"), "user");
    EXPECT_EQ(output(), Strings{"[calltest] name;width"});
    driver.close();
    EXPECT_EQ(stored().get("name"), "\"user\"");
    EXPECT_EQ(stored().get("width"), "70");
    EXPECT_EQ(output(), (Strings{"[calltest] name;width", "[] name"}));
}

TEST_F(LuaSettingsPageTest, theUserAndTheScriptAtOnceHaveNoOrigin) {
    startWith(STAMP);
    const PageDriver driver(*control);
    driver.turn("Center", false);
    ASSERT_TRUE(const_cast<Plugin*>(plugins().find("calltest"))->call("set"));
    gtk_window_close(preferences());
    EXPECT_TRUE(xoj::test::waitFor([&]() { return !output().empty(); }));
    EXPECT_EQ(output(), Strings{"[] center;name;width"});
}

TEST_F(LuaSettingsPageTest, aRefusedValueIsToldAndNotStored) {
    startWith(STAMP);
    const PageDriver driver(*control);
    driver.type("Name", "bad");
    driver.turn("Center", false);
    driver.close();
    EXPECT_FALSE(stored().get("name"));
    EXPECT_EQ(stored().get("center"), "false") << "the others are stored";
    auto* overlay = GTK_WIDGET(window->getToastOverlay());
    EXPECT_TRUE(xoj::test::waitFor([&]() { return !toastText(overlay).empty(); }));
    EXPECT_EQ(toastText(overlay), "\"Name\" of calltest was not changed: Not with 48");
}

TEST_F(LuaSettingsPageTest, aTextWhichIsTooLargeIsToldAndNotStored) {
    startWith(STAMP);
    stored().set("name", "\"before\"");
    const PageDriver driver(*control);
    // An entry takes less than the limit, but each of these needs two bytes when it is stored
    driver.type("Name", std::string(xoj::plugin::PluginSettings::MAX_VALUE_BYTES / 2, '"'));
    driver.close();
    EXPECT_EQ(stored().get("name"), "\"before\"");
    EXPECT_EQ(output(), Strings{});
    auto* overlay = GTK_WIDGET(window->getToastOverlay());
    EXPECT_TRUE(xoj::test::waitFor([&]() { return !toastText(overlay).empty(); }));
    EXPECT_EQ(toastText(overlay), "\"Name\" of calltest was not changed: It is too large to be stored");
}

TEST_F(LuaSettingsPageTest, aRefusedValueIsMarkedOnThePage) {
    startWith(STAMP);
    const PageDriver driver(*control);
    gtk_widget_grab_focus(driver.row("Name"));
    driver.type("Name", "bad");
    EXPECT_EQ(driver.message("Name"), "");
    gtk_widget_grab_focus(driver.row("Center"));
    EXPECT_TRUE(xoj::test::waitFor([&]() { return driver.message("Name") == "Not with 48"; }));
    driver.type("Name", "good");
    EXPECT_EQ(driver.message("Name"), "");
    driver.close();
    EXPECT_EQ(stored().get("name"), "\"good\"");
}

TEST_F(LuaSettingsPageTest, checkAddsNothing) {
    startWith(R"LUA(
        xoj.settings.add{ fields = { { kind = "switch", id = "a", label = "A", check = function()
            report(pcall(xoj.settings.add, { fields = { { kind = "switch", id = "b", label = "B" } } }))
            error("broken")
        end } } })LUA");
    const PageDriver driver(*control);
    driver.turn("A", true);
    driver.close();
    EXPECT_EQ(stored().get("a"), "true") << "a broken check accepts";
    ASSERT_FALSE(output().empty());
    EXPECT_EQ(output()[0], "false");
}

TEST_F(LuaSettingsPageTest, thePluginGoesAndComesWhileItIsOpen) {
    startWith(STAMP);
    const PageDriver driver(*control);
    driver.turn("Center", false);
    driver.type("Name", "bad");
    plugins().setOn("calltest", false);
    EXPECT_TRUE(xoj::test::waitFor([&]() { return driver.page() == nullptr; }));
    EXPECT_EQ(stored().get("center"), "false");
    EXPECT_FALSE(stored().get("name"));
    plugins().setOn("calltest", true);
    EXPECT_TRUE(xoj::test::waitFor([&]() { return driver.page() != nullptr; }));
    EXPECT_FALSE(driver.isOn("Center"));
    EXPECT_EQ(driver.text("Name"), "me");
    driver.close();
}

TEST_F(LuaSettingsPageTest, aRefusedValueIsToldAlsoWhenThePluginGoes) {
    startWith(STAMP);
    const PageDriver driver(*control);
    driver.type("Name", "bad");
    plugins().setOn("calltest", false);
    EXPECT_TRUE(xoj::test::waitFor([&]() { return driver.page() == nullptr; }));
    EXPECT_FALSE(stored().get("name"));
    ASSERT_TRUE(preferences());
    EXPECT_TRUE(xoj::test::waitFor([&]() { return !toastText(GTK_WIDGET(preferences())).empty(); }))
            << "in the window in which the user is";
    EXPECT_EQ(toastText(GTK_WIDGET(preferences())), "\"Name\" of calltest was not changed: Not with 48");
    driver.close();
}

TEST_F(LuaSettingsPageTest, aNewGroupLeavesTheKeyboardAndTheOthersAlone) {
    addPlugin("other", "function add() group = xoj.settings.add{ title = 'New', fields = {"
                       "{ kind = 'switch', id = 'new', label = 'New one' } } } end\n"
                       "function drop() group:remove() end");
    addPlugin("aaa", "function add() xoj.settings.add{ fields = { { kind = 'switch', id = 'x', label = 'X' } } } end");
    startWith(STAMP);
    const PageDriver driver(*control);
    driver.type("Name", "user");
    ASSERT_TRUE(xoj::test::waitFor([&]() {
        gtk_widget_grab_focus(driver.row("Name"));
        return driver.hasFocus("Name");
    }));
    GtkWidget* focus = gtk_window_get_focus(preferences());
    call("add", "aaa");
    EXPECT_TRUE(xoj::test::waitFor([&]() { return driver.headings().size() == 2; }));
    EXPECT_EQ(driver.headings(), (Strings{"aaa", "calltest: Stamp"}));
    call("add", "other");
    EXPECT_TRUE(xoj::test::waitFor([&]() { return driver.headings().size() == 3; }));
    EXPECT_EQ(gtk_window_get_focus(preferences()), focus);
    call("drop", "other");
    EXPECT_TRUE(xoj::test::waitFor([&]() { return driver.headings().size() == 2; }));
    EXPECT_EQ(gtk_window_get_focus(preferences()), focus);
    EXPECT_EQ(driver.text("Name"), "user");
    driver.close();
    EXPECT_EQ(stored().get("name"), "\"user\"");
}

/// The button of the plugin with this name in the manager, which opens its settings
GtkWidget* settingsButton(const PluginManagerDriver& manager, const std::string& name) {
    return findWidget(manager.row(name), [](GtkWidget* w) {
        const char* icon = GTK_IS_BUTTON(w) ? gtk_button_get_icon_name(GTK_BUTTON(w)) : nullptr;
        return icon && std::string("emblem-system-symbolic") == icon;
    });
}

TEST_F(LuaSettingsPageTest, theManagerHasAButtonForThem) {
    addPlugin("aaa", "xoj.settings.add{ fields = { { kind = 'switch', id = 'x', label = 'X' } } }");
    addPlugin("plain", "");
    startWith(STAMP);
    const PluginManagerDriver manager(control.get());
    GtkWidget* button = settingsButton(manager, "calltest");
    ASSERT_TRUE(button);
    EXPECT_TRUE(gtk_widget_get_visible(button));
    EXPECT_FALSE(gtk_widget_get_visible(settingsButton(manager, "plain")));
    manager.setOn("calltest", false);
    EXPECT_FALSE(gtk_widget_get_visible(button));
    manager.setOn("calltest", true);
    EXPECT_TRUE(gtk_widget_get_visible(button));

    g_signal_emit_by_name(button, "clicked");
    pump();
    ASSERT_TRUE(preferences());
    EXPECT_EQ(gtk_window_get_transient_for(preferences()), manager.getWindow());
    EXPECT_STREQ(adw_preferences_page_get_title(
                         adw_preferences_window_get_visible_page(ADW_PREFERENCES_WINDOW(preferences()))),
                 "Plugins");
    const PageDriver driver(*control);
    // The focus moves when the window has drawn twice. Xwayland under cage draws a second window only once: there
    // is nothing to look at then
    int frames = 0;
    const guint counter = gtk_widget_add_tick_callback(
            GTK_WIDGET(preferences()),
            +[](GtkWidget*, GdkFrameClock*, gpointer count) -> gboolean {
                ++*static_cast<int*>(count);
                return G_SOURCE_CONTINUE;
            },
            &frames, nullptr);
    const bool focused = xoj::test::waitFor([&]() { return driver.hasFocus("Width"); });
    gtk_widget_remove_tick_callback(GTK_WIDGET(preferences()), counter);
    if (focused || frames >= 2) {
        EXPECT_TRUE(focused) << G_OBJECT_TYPE_NAME(gtk_window_get_focus(preferences()));
    } else {
        std::cout << "Focus not looked at: the window has drawn " << frames << " times" << std::endl;
    }

    // What was refused is told where the user is after the close
    driver.type("Name", "bad");
    driver.close();
    EXPECT_TRUE(gtk_widget_get_visible(GTK_WIDGET(manager.getWindow())));
    EXPECT_TRUE(xoj::test::waitFor([&]() { return !toastText(GTK_WIDGET(manager.getWindow())).empty(); }));
    EXPECT_EQ(toastText(GTK_WIDGET(manager.getWindow())), "\"Name\" of calltest was not changed: Not with 48");
    EXPECT_EQ(toastText(GTK_WIDGET(window->getToastOverlay())), "");
}

TEST_F(LuaSettingsPageTest, aLongSentenceFitsOnItsToast) {
    startWith("");
    const std::string sentence =
            "\"Name on the stamp\" of Agenda was not changed: Diesen Namen gibt es nicht mehr. Bitte "
            "geben Sie einen anderen Namen ein, oder legen Sie zuerst einen neuen Stempel an.";
    GtkWidget* narrow = gtk_window_new();
    gtk_window_set_transient_for(GTK_WINDOW(narrow), gtkWindow());
    gtk_window_present(GTK_WINDOW(narrow));
    for (const int width: {300, 340, 380, 420, 480, 560, 640, 1200}) {
        // Laid out here, not by the window: whether a compositor resizes a second window is its own matter
        GtkWidget* overlay = adw_toast_overlay_new();
        gtk_window_set_child(GTK_WINDOW(narrow), overlay);
        const xoj::gui::Toast toast = xoj::gui::showLongToast(ADW_TOAST_OVERLAY(overlay), sentence, 0);
        GtkWidget* label = adw_toast_get_custom_title(toast.get());
        gtk_widget_measure(overlay, GTK_ORIENTATION_HORIZONTAL, -1, nullptr, nullptr, nullptr, nullptr);
        gtk_widget_measure(overlay, GTK_ORIENTATION_VERTICAL, width, nullptr, nullptr, nullptr, nullptr);
        gtk_widget_allocate(overlay, width, 400, -1, nullptr);
        ASSERT_EQ(gtk_widget_get_width(overlay), width);
        ASSERT_GT(gtk_widget_get_height(label), 0) << width;
        int needed = 0;
        gtk_widget_measure(label, GTK_ORIENTATION_VERTICAL, gtk_widget_get_width(label), &needed, nullptr, nullptr,
                           nullptr);
        // What is measured has the margins, the height has not
        const int margins = gtk_widget_get_margin_top(label) + gtk_widget_get_margin_bottom(label);
        EXPECT_GE(gtk_widget_get_height(label) + margins, needed) << width;
    }
    gtk_window_destroy(GTK_WINDOW(narrow));
    pump();
}

}  // namespace

#endif
