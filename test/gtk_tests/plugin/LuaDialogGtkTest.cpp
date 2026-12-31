/*
 * Xournal++
 *
 * xoj.dialog: what it asks, what it gives, when it may come up and when it goes away
 *
 * @license GNU GPLv2 or later
 */

#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "control/Control.h"
#include "control/actions/ActionDatabase.h"
#include "control/toolstyle/ToolController.h"

#include "FormDriver.h"
#include "InstalledPluginFixture.h"
#include "LuaApiFixture.h"
#include "WaitFor.h"

#ifdef ENABLE_PLUGINS

namespace {

using Strings = std::vector<std::string>;

class LuaDialogTest: public LuaApiTest {
protected:
    void SetUp() override {
        LuaApiTest::SetUp();
        destroyMessageDialogs();
        closeLeftovers();
    }
    void TearDown() override {
        LuaApiTest::TearDown();
        destroyMessageDialogs();
    }

    /// Earlier tests of this process leave file choosers open, which keep any dialog from coming up
    static void closeLeftovers() {
        std::vector<GtkWindow*> left;
        GListModel* windows = gtk_window_get_toplevels();
        for (guint i = 0; i < g_list_model_get_n_items(windows); i++) {
            auto* w = static_cast<GtkWindow*>(g_list_model_get_item(windows, i));
            if (gtk_window_get_modal(w) && gtk_widget_get_visible(GTK_WIDGET(w))) {
                left.push_back(w);
            }
            g_object_unref(w);
        }
        for (GtkWindow* w: left) {
            gtk_window_close(w);
        }
        ASSERT_TRUE(xoj::test::waitFor([]() { return !xoj::form::FormDialog::isBusy(); }));
    }

    /// Runs the statements as a command
    TestPlugin& ask(const std::string& body, const std::string& ini = "") {
        TestPlugin& p = load("function run()\n" + body + "\nend", ini);
        EXPECT_TRUE(p.valid()) << p.loadProblem();
        EXPECT_TRUE(p.call("run"));
        pump();
        return p;
    }

    void replaceDocument() {
        control->getDocumentOpener().openFileWithoutSavingTheCurrentDocument(pdfPath, false, -1, [](bool) {});
        xoj::test::waitFor([]() { return !openFormDialog(); });
        pump();
    }
};

constexpr const char* ALL_KINDS = R"LUA(
    report(xoj.dialog{ title = "All", fields = {
        { kind = "switch", id = "switch", label = "Switch" },
        { kind = "text", id = "text", label = "Text", default = "a" },
        { kind = "number", id = "whole", label = "Whole", min = 1, max = 50, default = 3 },
        { kind = "number", id = "half", label = "Half", step = 0.5, default = 20 },
        { kind = "choice", id = "choice", label = "Choice", choices = { "cm", { id = "in", label = "Inch" } } },
        { kind = "color", id = "color", label = "Color", default = 0x102030 },
        { kind = "font", id = "font", label = "Font", default = { name = "Sans Bold", size = 12 } },
        { kind = "file", id = "file", label = "File", default = "stamp.png" },
      },
      values = { text = "last", whole = 400, half = "x", choice = "mm", unknown = 1, switch = true },
      run = function(v)
        report(v.switch, v.text, math.type(v.whole), v.whole, v.half, v.choice, string.format("%06x", v.color))
        report(v.font.name, v.font.size, v.file, v.unknown)
      end }))LUA";

TEST_F(LuaDialogTest, givesTheValuesItBeganWith) {
    TestPlugin& p = ask(ALL_KINDS);
    EXPECT_EQ(p.output(), Strings{"true"});
    const DialogDriver dialog;
    ASSERT_TRUE(dialog.window());
    EXPECT_STREQ(gtk_window_get_title(dialog.window()), "All");
    EXPECT_STREQ(gtk_button_get_label(GTK_BUTTON(dialog.okButton())), "OK");
    EXPECT_TRUE(dialog.hasFocus("Switch"));
    dialog.ok();
    EXPECT_FALSE(openFormDialog());
    EXPECT_EQ(p.output(), (Strings{"true", "true last integer 50 20 cm 102030", "Sans Bold 12 stamp.png nil"}));
}

TEST_F(LuaDialogTest, givesWhatTheUserChanged) {
    TestPlugin& p = ask(ALL_KINDS);
    const DialogDriver dialog;
    dialog.turn("Switch", false);
    dialog.type("Text", "two\nlines");
    dialog.type("Whole", "7");  // Not finished: neither Enter nor another field
    dialog.type("Half", "2.5");
    dialog.choose("Choice", 1);
    const GdkRGBA red{1.f, 0.f, 0.f, 1.f};
    auto* color =
            GTK_COLOR_DIALOG_BUTTON(dialog.inRow("Color", [](GtkWidget* w) { return GTK_IS_COLOR_DIALOG_BUTTON(w); }));
    EXPECT_STREQ(gtk_widget_get_tooltip_text(GTK_WIDGET(color)), "#102030");
    gtk_color_dialog_button_set_rgba(color, &red);
    EXPECT_STREQ(gtk_widget_get_tooltip_text(GTK_WIDGET(color)), "#ff0000");
    PangoFontDescription* serif = pango_font_description_from_string("Serif Italic 9.5");
    gtk_font_dialog_button_set_font_desc(
            GTK_FONT_DIALOG_BUTTON(dialog.inRow("Font", [](GtkWidget* w) { return GTK_IS_FONT_DIALOG_BUTTON(w); })),
            serif);
    pango_font_description_free(serif);
    dialog.ok();
    EXPECT_EQ(p.output(),
              (Strings{"true", "false two lines integer 7 2.5 in ff0000", "Serif Italic 9.5 stamp.png nil"}));
}

TEST_F(LuaDialogTest, enterInATextOrANumberIsOk) {
    for (const char* label: {"Text", "Whole"}) {
        TestPlugin& p = ask(ALL_KINDS);
        DialogDriver().enter(label);
        EXPECT_FALSE(openFormDialog()) << label;
        EXPECT_EQ(p.output().size(), 3U) << label;
    }
}

TEST_F(LuaDialogTest, withoutFieldsItIsAQuestion) {
    TestPlugin& p = ask(R"LUA(
        xoj.dialog{ title = "Remove <all>?", description = "a < b & c", ok = "Remove",
                    run = function(v) report(type(v), next(v)) end, cancel = function(x) report("cancel", x) end })LUA");
    {
        const DialogDriver dialog;
        EXPECT_STREQ(gtk_window_get_title(dialog.window()), "Remove <all>?");
        EXPECT_STREQ(gtk_button_get_label(GTK_BUTTON(dialog.okButton())), "Remove");
        EXPECT_EQ(gtk_root_get_focus(GTK_ROOT(dialog.window())), dialog.okButton());
        dialog.ok();
    }
    EXPECT_TRUE(p.call("run"));
    pump();
    DialogDriver().close();
    EXPECT_EQ(p.output(), (Strings{"table nil", "cancel nil"}));
}

TEST_F(LuaDialogTest, tellsTheAuthorWhatIsWrong) {
    TestPlugin& p = ask(R"LUA(
        local function wrong(options)
            local ok, e = pcall(xoj.dialog, options)
            report(ok, (tostring(e):gsub("^.-main.lua:%d+: ", "")))
        end
        local none = function() end
        local text = { kind = "text", id = "a", label = "A" }
        wrong{ title = "T", run = none, field = {} }
        wrong{ run = none }
        wrong{ title = "T" }
        wrong{ title = "T", run = none, cancel = 1 }
        wrong{ title = "T", run = none, fields = "x" }
        wrong{ title = "T", run = none, fields = { text, 3 } }
        wrong{ title = "T", run = none, fields = { text, text } }
        wrong{ title = "T", run = none, fields = { a = text } }
        wrong{ title = "T", run = none, fields = { text,
               { kind = "number", id = "stampWidth", label = "W", default = 1, maximum = 3 } } }
        wrong{ title = "T", run = none, fields = { { kind = "text", id = "a", label = "A", check = "x" } } }
        wrong{ title = "T", run = none, fields = { { kind = "text", id = "a", label = "A", default = none } } }
        wrong{ title = "T", run = none, values = { a = none } }
        local many = {}
        for i = 1, 51 do many[i] = { kind = "text", id = "a" .. i, label = "A" } end
        wrong{ title = "T", run = none, fields = many })LUA");
    EXPECT_EQ(p.output(),
              (Strings{
                      "false A dialog has no field \"field\"",
                      "false A dialog needs \"title\"",
                      "false A dialog needs \"run\", which must be a function",
                      "false \"cancel\" must be a function",
                      "false xoj.dialog: \"fields\" must be a list of tables",
                      "false xoj.dialog: field 2: it must be a table",
                      "false xoj.dialog: field 2 (\"a\"): there is another field with this id",
                      "false xoj.dialog: \"fields\" must be a list of at most 50 tables, with the keys 1, 2, "
                      "3 and so on",
                      "false xoj.dialog: field 2 (\"stampWidth\"): a number has no option \"maximum\"",
                      "false xoj.dialog: field 1 (\"a\"): \"check\" must be a function",
                      "false xoj.dialog: field 1 (\"a\"): a function cannot be stored",
                      "false xoj.dialog: \"values\": a function cannot be stored",
                      "false xoj.dialog: \"fields\" must be a list of at most 50 tables, with the keys 1, 2, "
                      "3 and so on",
              }));
    EXPECT_FALSE(openFormDialog());
}

TEST_F(LuaDialogTest, comesUpOnlyAfterAnActionOfTheUser) {
    TestPlugin& p = load(R"LUA(
        function try(where)
            local ok, e = pcall(xoj.dialog, { title = "T", run = function() end })
            report(where, ok, tostring(e):match("xoj%.dialog .*"))
        end
        try("load")
        xoj.events.on("settingsChanged", function() try("event") end)
        xoj.timer(50, function(timer) timer:remove() try("timer") end)
        function run()
            xoj.document.edit("Edit", function() try("edit") end)
            xoj.settings.set("a", tostring({}))
        end)LUA");
    ASSERT_TRUE(p.valid()) << p.loadProblem();
    xoj::test::waitFor([&]() { return p.output().size() >= 2; });
    EXPECT_TRUE(p.call("run"));
    xoj::test::waitFor([&]() { return p.output().size() >= 4; });
    const std::string error = " false xoj.dialog is opened after an action of the user; use xoj.toast";
    EXPECT_EQ(p.output(), (Strings{"load" + error, "timer" + error, "edit false nil", "event" + error}));
    EXPECT_FALSE(openFormDialog());
}

TEST_F(LuaDialogTest, oneAtATimeButRunMayOpenTheNext) {
    TestPlugin& p = ask(R"LUA(
        local function second(v)
            report("first", v.a)
            report(xoj.dialog{ title = "Second", run = function() report("second") end })
        end
        report(xoj.dialog{ title = "First", fields = { { kind = "text", id = "a", label = "A" } }, run = second })
        report(xoj.dialog{ title = "Third", run = second }))LUA");
    EXPECT_EQ(p.output(), (Strings{"true", "nil busy"}));
    DialogDriver().ok();
    {
        const DialogDriver dialog;
        EXPECT_STREQ(gtk_window_get_title(dialog.window()), "Second");
        dialog.ok();
    }
    EXPECT_EQ(p.output(), (Strings{"true", "nil busy", "first ", "true", "second"}));
    EXPECT_FALSE(openFormDialog());
}

TEST_F(LuaDialogTest, isBusyWhileAnotherDialogIsOpen) {
    PluginManagerDriver manager(control.get());
    EXPECT_EQ(ask("report(xoj.dialog{ title = 'T', run = function() end })").output(), Strings{"nil busy"});
}

constexpr const char* FROM_TO = R"LUA(
    local function check(value, values)
        if values.from > values.to then return "From " .. values.from .. " to " .. values.to .. " is empty" end
    end
    xoj.dialog{ title = "T", fields = {
        { kind = "text", id = "name", label = "Name", required = true },
        { kind = "number", id = "from", label = "From", default = 1 },
        { kind = "number", id = "to", label = "To", default = 5, check = check } },
      run = function(v) report(v.name, v.from, v.to) end })LUA";

TEST_F(LuaDialogTest, okGoesToTheFirstRefusedField) {
    TestPlugin& p = ask(FROM_TO);
    const DialogDriver dialog;
    EXPECT_EQ(dialog.message("Name"), "") << "nothing is refused before the user did something";
    dialog.type("From", "9");
    dialog.ok();
    EXPECT_NE(dialog.message("Name"), "");
    EXPECT_EQ(dialog.message("To"), "From 9 to 5 is empty");
    EXPECT_TRUE(dialog.hasFocus("Name"));
    EXPECT_TRUE(gtk_widget_get_sensitive(dialog.okButton()));

    // The mark goes with the change which makes it right, also if that is in another field
    dialog.type("Name", "x");
    EXPECT_EQ(dialog.message("Name"), "");
    dialog.type("Name", "");
    EXPECT_NE(dialog.message("Name"), "") << "it was refused once: the mark comes back at once";
    dialog.type("Name", "x");
    EXPECT_EQ(dialog.message("To"), "From 9 to 5 is empty");
    adw_spin_row_set_value(ADW_SPIN_ROW(dialog.row("From")), 6);
    EXPECT_EQ(dialog.message("To"), "From 6 to 5 is empty");
    adw_spin_row_set_value(ADW_SPIN_ROW(dialog.row("From")), 2);
    EXPECT_EQ(dialog.message("To"), "");
    EXPECT_EQ(p.output(), Strings{});
    dialog.ok();
    EXPECT_EQ(p.output(), Strings{"x 2 5"});
}

/// A script may open its dialog and then wait in a main loop of its own. app.changeActionState() tells the listeners of
/// the action at once: what they do happens while the script waits
TEST_F(LuaDialogTest, theChecksRefuseWhileTheScriptWaits) {
    TestPlugin& p = load("function run()\n" + std::string(FROM_TO) + R"LUA(
        local start = os.clock()
        while os.clock() - start < 0.1 do end
        app.changeActionState("grid-snapping", not app.getActionState("grid-snapping"))
        report("goes on")
    end)LUA");
    auto action = control->getActionDatabase()->getAction(Action::GRID_SNAPPING);
    const gulong handler =
            g_signal_connect(action.get(), "notify::state", G_CALLBACK(+[](GObject*, GParamSpec*, gpointer) {
                                 pump();
                                 const DialogDriver dialog;
                                 dialog.type("Name", "x");
                                 dialog.type("From", "9");
                                 dialog.ok();
                                 EXPECT_EQ(dialog.message("To"), "From 9 to 5 is empty");
                             }),
                             nullptr);
    EXPECT_TRUE(p.call("run"));
    g_signal_handler_disconnect(action.get(), handler);
    EXPECT_EQ(p.output(), Strings{"goes on"});
}

TEST_F(LuaDialogTest, aFieldIsCheckedWhenItIsLeft) {
    ask(FROM_TO);
    const DialogDriver dialog;
    gtk_widget_grab_focus(dialog.row("To"));
    pump();
    EXPECT_EQ(dialog.message("Name"), "") << "it was not touched";
    adw_spin_row_set_value(ADW_SPIN_ROW(dialog.row("To")), 0);
    EXPECT_EQ(dialog.message("To"), "") << "the user is still there";
    gtk_widget_grab_focus(dialog.row("From"));
    EXPECT_TRUE(xoj::test::waitFor([&]() { return !dialog.message("To").empty(); }));
    EXPECT_TRUE(dialog.hasFocus("From"));
}

TEST_F(LuaDialogTest, screenReadersGetNamesAndWhatIsWrong) {
    ask(ALL_KINDS);
    const DialogDriver dialog;
    const auto expect = [](GtkWidget* w, GtkAccessibleProperty property, const char* text) {
        g_autofree char* problem = gtk_test_accessible_check_property(GTK_ACCESSIBLE(w), property, text, nullptr);
        EXPECT_STREQ(problem, nullptr);
    };
    GtkWidget* color = dialog.inRow("Color", [](GtkWidget* w) { return GTK_IS_COLOR_DIALOG_BUTTON(w); });
    GtkWidget* font = dialog.inRow("Font", [](GtkWidget* w) { return GTK_IS_FONT_DIALOG_BUTTON(w); });
    GtkWidget* file = dialog.button("File", "document-open-symbolic");
    expect(color, GTK_ACCESSIBLE_PROPERTY_LABEL, "Color");
    expect(color, GTK_ACCESSIBLE_PROPERTY_DESCRIPTION, "#102030");
    expect(font, GTK_ACCESSIBLE_PROPERTY_LABEL, "Font");
    expect(file, GTK_ACCESSIBLE_PROPERTY_LABEL, "File");
    expect(file, GTK_ACCESSIBLE_PROPERTY_DESCRIPTION, "stamp.png");
    dialog.close();

    ask(FROM_TO);
    const DialogDriver refusing;
    GtkWidget* text = refusing.inRow("Name", [](GtkWidget* w) { return GTK_IS_TEXT(w); });
    refusing.ok();
    EXPECT_TRUE(gtk_test_accessible_has_state(GTK_ACCESSIBLE(text), GTK_ACCESSIBLE_STATE_INVALID));
    EXPECT_TRUE(gtk_test_accessible_has_relation(GTK_ACCESSIBLE(text), GTK_ACCESSIBLE_RELATION_DESCRIBED_BY));
    refusing.type("Name", "x");
    EXPECT_FALSE(gtk_test_accessible_has_state(GTK_ACCESSIBLE(text), GTK_ACCESSIBLE_STATE_INVALID));
    EXPECT_FALSE(gtk_test_accessible_has_relation(GTK_ACCESSIBLE(text), GTK_ACCESSIBLE_RELATION_DESCRIBED_BY));
}

TEST_F(LuaDialogTest, aBrokenCheckAcceptsTheValue) {
    for (const char* check: {"error('broken')", "while true do end", "return 3", "return false"}) {
        SCOPED_TRACE(check);
        destroyMessageDialogs();
        TestPlugin& p = ask(std::string(R"LUA(
            xoj.dialog{ title = "T", fields = { { kind = "text", id = "a", label = "A",
                        check = function() )LUA") +
                            check + R"LUA( end } },
                        run = function(v) report("run") end })LUA");
        DialogDriver().ok();
        EXPECT_EQ(p.output(), Strings{"run"});
        EXPECT_EQ(messageDialogs().size(), 1U) << "the author is told once";
    }
}

TEST_F(LuaDialogTest, checkOnlyReads) {
    TestPlugin& p = ask(R"LUA(
        xoj.dialog{ title = "T", fields = { { kind = "text", id = "a", label = "A", check = function()
            report(pcall(xoj.document.edit, "Edit", function() end))
            report(pcall(xoj.dialog, { title = "T", run = print }))
            report(xoj.document.currentPage().number)
        end } }, run = function() end })LUA");
    DialogDriver().ok();
    const auto lines = p.output();
    ASSERT_EQ(lines.size(), 3U);
    EXPECT_NE(lines[0].find("they only read"), std::string::npos) << lines[0];
    EXPECT_NE(lines[1].find("they only read"), std::string::npos) << lines[1];
    EXPECT_TRUE(messageDialogs().empty());
}

constexpr const char* TELLS = R"LUA(
    xoj.dialog{ title = "T", fields = { { kind = "file", id = "a", label = "A" } },
                run = function() report("run") end, cancel = function() report("cancel") end })LUA";

TEST_F(LuaDialogTest, anotherDocumentClosesIt) {
    TestPlugin& p = ask(TELLS);
    ASSERT_TRUE(openFormDialog());
    replaceDocument();
    EXPECT_FALSE(openFormDialog());
    EXPECT_EQ(p.output(), Strings{"cancel"});
}

TEST_F(LuaDialogTest, aNewDocumentClosesIt) {
    TestPlugin& p = ask(TELLS);
    ASSERT_TRUE(openFormDialog());
    control->getDocumentOpener().newFile();
    EXPECT_TRUE(xoj::test::waitFor([&]() { return !openFormDialog() && p.output() == Strings{"cancel"}; }));
}

/// The event comes a moment after the change
TEST_F(LuaDialogTest, okRightAfterAnotherDocumentCameIsNoAnswer) {
    TestPlugin& p = ask(TELLS);
    const DialogDriver dialog;
    control->getDocumentOpener().newFile();
    if (openFormDialog()) {
        g_signal_emit_by_name(dialog.okButton(), "clicked");
    }
    EXPECT_TRUE(xoj::test::waitFor([&]() { return !openFormDialog() && !p.output().empty(); }));
    EXPECT_EQ(p.output(), Strings{"cancel"});
}

TEST_F(LuaDialogTest, anEditLeavesItOpen) {
    TestPlugin& p = ask(TELLS);
    addStroke(100);
    pump();
    DialogDriver().ok();
    EXPECT_EQ(p.output(), Strings{"run"});
}

TEST_F(LuaDialogTest, itGoesWithItsPluginAndNothingIsCalled) {
    TestPlugin& p = ask(TELLS);
    ASSERT_TRUE(openFormDialog());
    EXPECT_TRUE(p.unload());
    pump();
    EXPECT_FALSE(openFormDialog());
    EXPECT_EQ(p.output(), Strings{});
}

TEST_F(LuaDialogTest, aPluginUnloadedBeforeItHearsOfTheCancelHearsNothing) {
    TestPlugin& p = ask(TELLS);
    gtk_window_close(DialogDriver().window());  // Without waiting, unlike close()
    EXPECT_TRUE(p.unload());
    pump();  // Lets go of a function of a script which is gone
    EXPECT_FALSE(openFormDialog());
    EXPECT_EQ(p.output(), Strings{});
}

TEST_F(LuaDialogTest, aPluginUnloadedBeforeItHearsOfTheAnswerHearsNothing) {
    TestPlugin& p = ask(TELLS);
    g_signal_emit_by_name(DialogDriver().okButton(), "clicked");
    EXPECT_TRUE(p.unload());
    pump();
    EXPECT_FALSE(openFormDialog());
    EXPECT_EQ(p.output(), Strings{});
}

GtkWindow* chooser() {
    GtkWindow* found = nullptr;
    GListModel* windows = gtk_window_get_toplevels();
    for (guint i = 0; i < g_list_model_get_n_items(windows); i++) {
        auto* w = static_cast<GtkWindow*>(g_list_model_get_item(windows, i));
        G_GNUC_BEGIN_IGNORE_DEPRECATIONS
        if (GTK_IS_FILE_CHOOSER(w) && gtk_widget_get_visible(GTK_WIDGET(w))) {
            found = w;
        }
        G_GNUC_END_IGNORE_DEPRECATIONS
        g_object_unref(w);
    }
    return found;
}

TEST_F(LuaDialogTest, anOpenFileChooserGoesWithItsPlugin) {
    TestPlugin& p = ask(TELLS);
    g_signal_emit_by_name(DialogDriver().button("A", "document-open-symbolic"), "clicked");
    ASSERT_TRUE(xoj::test::waitFor([]() { return chooser() != nullptr; }));
    EXPECT_TRUE(p.unload());
    EXPECT_FALSE(openFormDialog());
    EXPECT_TRUE(xoj::test::waitFor([]() { return !chooser(); })) << "it closes when the desktop must have confirmed it";
    EXPECT_EQ(p.output(), Strings{});
}

/// GTK reads its button when it answers, so it has to be there until then, also if the dialog and the plugin are not
TEST_F(LuaDialogTest, aFormDialogWhichGoesWhileItsColorOrFontWindowIsOpenDoesNoHarm) {
    const auto windows = []() { return g_list_model_get_n_items(gtk_window_get_toplevels()); };
    for (const char* kind: {"color", "font"}) {
        SCOPED_TRACE(kind);
        const std::string value = std::string(kind) == "color" ? "0x102030" : "{ name = 'Sans', size = 12 }";
        TestPlugin& p = ask("xoj.dialog{ title = 'T', fields = { { kind = '" + std::string(kind) +
                            "', id = 'a', label = 'A', default = " + value + " } }, run = function() end }");
        const bool color = std::string(kind) == "color";
        GtkWidget* button = DialogDriver().inRow("A", [color](GtkWidget* w) {
            return color ? GTK_IS_COLOR_DIALOG_BUTTON(w) : GTK_IS_FONT_DIALOG_BUTTON(w);
        });
        ASSERT_TRUE(button);
        gpointer alive = button;
        g_object_add_weak_pointer(G_OBJECT(button), &alive);
        const guint before = windows();
        g_signal_emit_by_name(gtk_widget_get_first_child(button), "clicked");
        ASSERT_TRUE(xoj::test::waitFor([&]() { return windows() == before + 1; }));
        EXPECT_TRUE(p.unload());
        EXPECT_TRUE(xoj::test::waitFor([&]() { return !openFormDialog() && !alive; }))
                << "the answer has come, and the button is freed";
    }
}

TEST_F(LuaDialogTest, aChosenFileIsTheValue) {
    ask(R"LUA(
        xoj.dialog{ title = "T", fields = {
            { kind = "file", id = "a", label = "A", filter = { "*.pdf" }, required = true, description = "Below" } },
          run = function(v) report(v.a) end })LUA");
    const DialogDriver dialog;
    const auto subtitle = [&]() { return std::string(adw_action_row_get_subtitle(ADW_ACTION_ROW(dialog.row("A")))); };
    EXPECT_EQ(subtitle(), "Below\nNo file chosen");
    EXPECT_FALSE(gtk_widget_get_visible(dialog.button("A", "edit-undo-symbolic")));
    dialog.ok();
    EXPECT_NE(dialog.message("A"), "");

    g_signal_emit_by_name(dialog.button("A", "document-open-symbolic"), "clicked");
    ASSERT_TRUE(xoj::test::waitFor([]() { return chooser() != nullptr; }));
    G_GNUC_BEGIN_IGNORE_DEPRECATIONS
    GFile* file = g_file_new_for_path(pdfPath.c_str());
    EXPECT_TRUE(gtk_file_chooser_set_file(GTK_FILE_CHOOSER(chooser()), file, nullptr));
    g_object_unref(file);
    xoj::test::waitFor([&]() {
        GFile* now = gtk_file_chooser_get_file(GTK_FILE_CHOOSER(chooser()));
        const bool there = now != nullptr;
        g_clear_object(&now);
        return there;
    });
    gtk_dialog_response(GTK_DIALOG(chooser()), GTK_RESPONSE_ACCEPT);
    G_GNUC_END_IGNORE_DEPRECATIONS
    const std::string name = pdfPath.filename().string();
    EXPECT_TRUE(xoj::test::waitFor([&]() { return subtitle() == "Below\n" + name; })) << subtitle();
    EXPECT_EQ(dialog.message("A"), "");
    EXPECT_EQ(gtk_widget_get_tooltip_text(dialog.row("A")), pdfPath.string());

    g_signal_emit_by_name(dialog.button("A", "edit-undo-symbolic"), "clicked");
    pump();
    EXPECT_EQ(subtitle(), "Below\nNo file chosen");
    EXPECT_NE(dialog.message("A"), "") << "it was refused before, and is again";
}

TEST_F(LuaDialogTest, itOpensWhenReleaseHasReturned) {
    TestPlugin& p = load(R"LUA(
        local function open(where)
            local ok, e = pcall(xoj.dialog, { title = "T", run = function() report("run") end })
            report(where, ok, not ok and tostring(e):match("they only read"))
        end
        xoj.tools.add{ id = "t", label = "T", press = function() open("press") end, move = function() open("move") end,
                       release = function() open("release") end, cancel = function() report("cancel") end })LUA");
    ASSERT_TRUE(p.valid()) << p.loadProblem();
    ASSERT_TRUE(control->getToolController().selectTool("test.t"));
    pump();
    view->onButtonPressEvent(pos(100, 100));
    view->onMotionNotifyEvent(pos(200, 160));
    ASSERT_TRUE(xoj::test::waitFor([&]() { return p.output().size() == 2; })) << "it moves with the next frame";
    view->onButtonReleaseEvent(pos(200, 160));
    EXPECT_FALSE(openFormDialog());
    pump();
    ASSERT_TRUE(openFormDialog()) << ::testing::PrintToString(p.output());
    EXPECT_TRUE(gtk_widget_get_visible(GTK_WIDGET(openFormDialog())));
    DialogDriver().ok();
    EXPECT_EQ(p.output(),
              (Strings{"press false they only read", "move false they only read", "release true false", "run"}));
}

TEST_F(LuaDialogTest, theAnswerMayEditWithoutThePermission) {
    ask(R"LUA(
        xoj.dialog{ title = "T", run = function()
            report(xoj.document.edit("Edit", function()
                xoj.document.currentPage():layer(1):insert{ kind = "shape", shape = "ellipse", x = 1, y = 1,
                                                            width = 5, height = 5 }
            end))
        end })LUA",
        "permissions=files\n");
    DialogDriver().ok();
    EXPECT_TRUE(messageDialogs().empty());
    EXPECT_EQ(elementCount(), 1U);
}

TEST_F(LuaDialogTest, theAnswerWaitsForTheEndOfAJob) {
    TestPlugin& p = ask(TELLS);
    control->block("job");
    DialogDriver().ok();
    EXPECT_FALSE(openFormDialog());
    EXPECT_EQ(p.output(), Strings{});
    control->unblock("job");
    pump();
    EXPECT_EQ(p.output(), Strings{"run"});
}

}  // namespace

#endif
