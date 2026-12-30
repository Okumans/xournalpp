/*
 * Xournal++
 *
 * The options of a plugin's tool in the style bar: those with a font, a text and a file
 *
 * @license GNU GPLv2 or later
 */

#include <string>
#include <vector>

#include "gui/FontWindows.h"

#include "ToolOptionsFixture.h"

#ifdef ENABLE_PLUGINS

namespace {

constexpr const char* THREE = R"LUA(
    { kind = "number", id = "number", label = "Number", default = 48 },
    { kind = "font", id = "font", label = "Letters", default = { name = "Sans", size = 12 } },
    { kind = "text", id = "text", label = "Words", default = "To do",
      check = function(v, all) if v == "bad" then return "Not with " .. all.number end end },
    { kind = "file", id = "file", label = "Picture" }
)LUA";

class LuaToolOptionsWithWindows: public ToolOptionsFixture {};

TEST_F(LuaToolOptionsWithWindows, theyShowTheirValues) {
    startWith(toolWith(THREE));
    EXPECT_EQ(options(), (Lines{"number", "font", "text", "file"}));
    EXPECT_EQ(text("font"), "Letters|Sans 12");
    EXPECT_EQ(text("text"), "Words|To do");
    EXPECT_EQ(text("file"), "Picture|No file chosen");
}

TEST_F(LuaToolOptionsWithWindows, aTextIsKeptByEnterAndByAClickElsewhereButNotByEscape) {
    startWith(toolWith(THREE));
    GtkPopover* p = open("text");
    EXPECT_STREQ(gtk_editable_get_text(entry(p)), "To do");
    gtk_editable_set_text(entry(p), "one");
    pump();
    EXPECT_EQ(stored("text"), "") << "not each letter";
    g_signal_emit_by_name(entry(p), "activate");
    pump();
    EXPECT_FALSE(isOpen(p));
    EXPECT_EQ(stored("text"), "\"one\"");
    EXPECT_EQ(text("text"), "Words|one");

    open("text");
    gtk_editable_set_text(entry(p), "two");
    gtk_popover_popdown(p);
    pump();
    EXPECT_EQ(stored("text"), "\"two\"");

    open("text");
    gtk_editable_set_text(entry(p), "three");
    escape(p);
    EXPECT_EQ(stored("text"), "\"two\"");
    open("text");
    EXPECT_STREQ(gtk_editable_get_text(entry(p)), "two");
    gtk_popover_popdown(p);
    pump();
    EXPECT_EQ(toast(), "");
}

TEST_F(LuaToolOptionsWithWindows, aRefusedText) {
    startWith(toolWith(THREE));
    GtkPopover* p = open("text");
    enter(p, "bad");
    EXPECT_TRUE(isOpen(p));
    EXPECT_EQ(message(p), "Not with 48");
    EXPECT_TRUE(gtk_widget_has_css_class(GTK_WIDGET(entry(p)), "error"));
    EXPECT_EQ(text("text"), "Words|To do") << "the bar shows only what holds";
    gtk_editable_set_text(entry(p), "bade");
    EXPECT_EQ(message(p), "");
    gtk_editable_set_text(entry(p), "bad");
    escape(p);
    EXPECT_EQ(toast(), "");

    open("text");
    gtk_editable_set_text(entry(p), "bad");
    gtk_popover_popdown(p);
    EXPECT_TRUE(waitFor([&]() { return !toast().empty(); }));
    EXPECT_EQ(toast(), "\"Words\" of calltest was not changed: Not with 48");
    EXPECT_EQ(stored("text"), "");
    EXPECT_EQ(output(), Lines{});
}

/// The window for fonts, or nullptr
GtkWindow* fontWindow() {
    return findWindow(
            [](GtkWindow* w) -> bool { return g_strcmp0(G_OBJECT_TYPE_NAME(w), "GtkFontChooserDialog") == 0; });
}

/// Chooses an installed font in 20 points and returns its family
std::string answerFontWindow() {
    GtkWindow* window = fontWindow();
    PangoFontFamily** families = nullptr;
    int count = 0;
    pango_context_list_families(gtk_widget_get_pango_context(GTK_WIDGET(window)), &families, &count);
    std::string chosen;
    G_GNUC_BEGIN_IGNORE_DEPRECATIONS
    for (int i = 0; i < count && chosen.empty(); ++i) {
        const std::string name = pango_font_family_get_name(families[i]);
        gtk_font_chooser_set_font(GTK_FONT_CHOOSER(window), (name + " 20").c_str());
        if (char* font = gtk_font_chooser_get_font(GTK_FONT_CHOOSER(window))) {
            chosen = name;
            g_free(font);
        }
    }
    g_free(families);
    EXPECT_NE(chosen, "");
    gtk_dialog_response(GTK_DIALOG(window), GTK_RESPONSE_OK);
    G_GNUC_END_IGNORE_DEPRECATIONS
    return chosen;
}

TEST_F(LuaToolOptionsWithWindows, theFontWindowHasTheFontWhichIsDrawnAndKeepsTheName) {
    if (!xoj::fonts::windowSelectsTheFont()) {
        GTEST_SKIP() << "this GTK selects the first family of its list, whatever it is given";
    }
    startWith(toolWith(THREE));
    press(option("font"), "Sans 12");
    ASSERT_TRUE(waitFor([]() { return fontWindow() != nullptr; }));
    G_GNUC_BEGIN_IGNORE_DEPRECATIONS
    // The window fills its list bit by bit, and has a font when it gets to the one it was given
    std::string family;
    waitFor(
            [&]() {
                PangoFontDescription* chosen = gtk_font_chooser_get_font_desc(GTK_FONT_CHOOSER(fontWindow()));
                family = chosen ? pango_font_description_get_family(chosen) : "";
                pango_font_description_free(chosen);
                return !family.empty();
            },
            20);
    const xoj::fonts::Description sans(pango_font_description_from_string("Sans"));
    EXPECT_EQ(family, pango_font_description_get_family(xoj::fonts::shownFont(sans.get()).get()));
    EXPECT_NE(family, "Sans");
    gtk_dialog_response(GTK_DIALOG(fontWindow()), GTK_RESPONSE_OK);
    G_GNUC_END_IGNORE_DEPRECATIONS
    EXPECT_TRUE(waitFor([&]() { return fontWindow() == nullptr; }));
    pump();
    EXPECT_EQ(text("font"), "Letters|Sans 12") << "no other was chosen";
}

TEST_F(LuaToolOptionsWithWindows, aFont) {
    startWith(toolWith(THREE));
    const auto openWindow = [&]() {
        press(option("font"), "Sans 12");
        ASSERT_TRUE(waitFor([]() { return fontWindow() != nullptr; }));
    };
    openWindow();
    const std::string family = answerFontWindow();
    EXPECT_TRUE(waitFor([&]() { return !stored("font").empty(); }));
    EXPECT_NE(stored("font").find("\"size\":20"), std::string::npos) << stored("font");
    EXPECT_NE(stored("font").find(family), std::string::npos) << stored("font");
    EXPECT_TRUE(text("font").starts_with("Letters|" + family)) << text("font");
    xoj::plugin::PluginSettings(*control->getSettings(), "calltest").remove("font");

    // The window goes with the plugin
    chooseTool();
    control->getToolController().selectTool("xournalpp.pen");
    pump();
    chooseTool();
    openWindow();
    plugins().setOn("calltest", false);
    EXPECT_TRUE(waitFor([]() { return !fontWindow(); }));
    EXPECT_EQ(stored("font"), "");
}

TEST_F(LuaToolOptionsWithWindows, aCheckTakesItsToolAwayWhenAWindowAnswers) {
    // It refuses the value as well: there is nobody left to tell it
    const std::string rest = ", label = 'Own', check = function() tool:remove() return 'No' end }";
    startWith(toolWith("{ kind = 'font', id = 'own', default = { name = 'Sans', size = 12 }" + rest));
    press(option("own"), "Sans 12");
    ASSERT_TRUE(waitFor([]() { return fontWindow() != nullptr; }));
    answerFontWindow();
    EXPECT_TRUE(waitFor([&]() { return options().empty(); }));
    EXPECT_EQ(stored("own"), "");
}

TEST_F(LuaToolOptionsWithWindows, aCheckTakesItsToolAwayWhenAFileIsChosen) {
    startWith(toolWith("{ kind = 'file', id = 'own', label = 'Own', "
                       "check = function() tool:remove() return 'No' end }"));
    ASSERT_TRUE(chooserOpens("own"));
    answerChooser(plugins().find("calltest")->getPath() / "main.lua");
    EXPECT_TRUE(waitFor([&]() { return options().empty(); }));
    EXPECT_EQ(stored("own"), "");
}

TEST_F(LuaToolOptionsWithWindows, thePluginGoesWithAnOpenPopover) {
    startWith(toolWith(THREE));
    for (const bool reload: {true, false}) {
        for (const char* id: {"text", "file"}) {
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
            EXPECT_EQ(stored("text") + stored("number"), "");
            g_object_unref(p);
            plugins().setOn("calltest", true);
        }
    }
}

TEST_F(LuaToolOptionsWithWindows, thePluginGoesWithAnOpenChooser) {
    startWith(toolWith(THREE));
    for (const bool wait: {false, true}) {
        chooseTool();
        ASSERT_TRUE(chooserOpens("file"));
        if (wait) {
            settle(1100);  // An old one closes at once, a young one a moment later
        }
        plugins().setOn("calltest", false);
        EXPECT_TRUE(waitFor([]() { return !fileChooser(); }));
        EXPECT_EQ(stored("file"), "");
        plugins().setOn("calltest", true);
    }
}

}  // namespace

#endif
