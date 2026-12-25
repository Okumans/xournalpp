/*
 * Xournal++
 *
 * The ways into the Lua code of a plugin, and what has to hold for all of them
 *
 * @license GNU GPLv2 or later
 */

#include <fstream>
#include <memory>
#include <string>
#include <vector>

#include <adwaita.h>
#include <gtest/gtest.h>

#include "control/ToolHandler.h"
#include "gui/inputdevices/InputEvents.h"
#include "gui/toolbarMenubar/AbstractToolItem.h"
#include "gui/toolbarMenubar/ToolMenuHandler.h"

#include "LuaApiFixture.h"

#ifdef ENABLE_PLUGINS

namespace {

using Lines = std::vector<std::string>;

std::vector<GtkWindow*> messageDialogs() {
    std::vector<GtkWindow*> result;
    GListModel* windows = gtk_window_get_toplevels();
    for (guint i = 0; i < g_list_model_get_n_items(windows); i++) {
        auto* w = static_cast<GtkWindow*>(g_list_model_get_item(windows, i));
        if (ADW_IS_MESSAGE_DIALOG(w)) {
            result.push_back(w);
        }
        g_object_unref(w);
    }
    return result;
}

void destroyMessageDialogs() {
    for (GtkWindow* dialog: messageDialogs()) {
        gtk_window_destroy(dialog);
    }
    ToolFixture::pump();
}

/// The script of an installed plugin: a menu entry with accelerator, shortcut and toolbar button, all reporting
constexpr const char* INSTALLED = R"LUA(
function initUi()
    app.registerUi{ menu = 'Run', callback = 'run', accelerator = '<Control><Alt>F9', toolbarId = 'calltest',
                    shortcut = 'j' }
end
function run() report('ran') end
)LUA";

/**
 * As a plugin which the user installed: found by the PluginController of the window, so that the menu, the toolbar
 * and the keys of the canvas are those of the application.
 */
class InstalledPluginTest: public ::testing::Test, public ToolFixture {
protected:
    void install(const std::string& script, const std::string& ini = "") {
        folder = Util::getConfigSubfolder("plugins") / "calltest";
        ASSERT_NE(folder.string().find("xournalpp-test-xdg"), std::string::npos);
        fs::create_directories(folder);
        result = folder / "report.txt";
        destroyMessageDialogs();  // Those of earlier tests
        std::ofstream(folder / "plugin.ini") << "[default]\nenabled=true\n\n[plugin]\nmainfile=main.lua\n" << ini;
        std::ofstream(folder / "main.lua") << "local resultFile = [==[" << result.string() << "]==]\n"
                                           << "function report(text)\n"
                                           << "  local f = assert(io.open(resultFile, 'a'))\n"
                                           << "  f:write(text, '\\n')\n"
                                           << "  f:close()\n"
                                           << "end\n"
                                           << script;
        ToolFixture::setUp();
    }
    void TearDown() override {
        ToolFixture::tearDown();
        std::error_code ec;
        fs::remove_all(folder, ec);
    }

    Lines output() const {
        Lines lines;
        std::ifstream in(result);
        for (std::string line; std::getline(in, line);) {
            lines.push_back(line);
        }
        return lines;
    }

    GtkWindow* gtkWindow() const { return GTK_WINDOW(window->getWindow()); }

    std::string menuAction() const {
        char** actions = gtk_application_get_actions_for_accel(app, "<Control><Alt>F9");
        std::string name = actions && actions[0] ? actions[0] : "";
        g_strfreev(actions);
        return name;
    }

    /// What activating the menu entry or pressing its accelerator does
    void activateMenuEntry() {
        const std::string name = menuAction();
        ASSERT_EQ(name.rfind("win.", 0), 0u) << name;
        g_action_group_activate_action(G_ACTION_GROUP(gtkWindow()), name.c_str() + 4, nullptr);
        pump();
    }

    bool menuEntryEnabled() const {
        return g_action_group_get_action_enabled(G_ACTION_GROUP(gtkWindow()), menuAction().c_str() + 4);
    }

    xoj::util::WidgetSPtr makeToolButton() const {
        for (const auto& item: window->getToolMenuHandler()->getToolItems()) {
            if (item->getId() == "Plugin::calltest") {
                return item->createToolItem(true);
            }
        }
        return nullptr;
    }

    void pressShortcut() {
        KeyEvent event{};
        event.keyval = GDK_KEY_j;
        xournal->onKeyPressEvent(event);
        pump();
    }

    fs::path folder;
    fs::path result;
};

TEST_F(InstalledPluginTest, theMenuEntryReachesLua) {
    install(INSTALLED);
    activateMenuEntry();
    EXPECT_EQ(output(), Lines{"ran"});
}

TEST_F(InstalledPluginTest, theToolbarButtonReachesLua) {
    install(INSTALLED);
    auto button = makeToolButton();
    ASSERT_TRUE(button);
    g_object_ref_sink(button.get());
    g_signal_emit_by_name(button.get(), "clicked");
    pump();
    EXPECT_EQ(output(), Lines{"ran"});
}

TEST_F(InstalledPluginTest, theCanvasShortcutReachesLua) {
    install(INSTALLED);
    pressShortcut();
    EXPECT_EQ(output(), Lines{"ran"});
}

/// A script which edits the document while the eraser holds a stroke
constexpr const char* EDITS = R"LUA(
function initUi()
    app.registerUi{ menu = 'Run', callback = 'run', accelerator = '<Control><Alt>F9', toolbarId = 'calltest',
                    shortcut = 'j' }
end
function run()
    app.addStrokes{ strokes = { { x = {60, 200}, y = {400, 400} } }, allowUndoRedoAction = 'grouped' }
    report('ran')
end
)LUA";

class GesturePluginTest: public InstalledPluginTest {
protected:
    enum class Way { MENU, TOOLBAR, SHORTCUT };

    void editsWhileErasing(Way way) {
        install(EDITS);
        addStroke(150);
        addStroke(300);
        choose(TOOL_ERASER);
        control->getToolHandler()->setEraserType(ERASER_TYPE_DEFAULT);
        view->onButtonPressEvent(pos(100, 150));
        ASSERT_TRUE(view->gestureHoldsElements());

        switch (way) {
            case Way::MENU:
                activateMenuEntry();
                break;
            case Way::TOOLBAR: {
                auto button = makeToolButton();
                g_object_ref_sink(button.get());
                g_signal_emit_by_name(button.get(), "clicked");
                pump();
                break;
            }
            case Way::SHORTCUT:
                pressShortcut();
                break;
        }
        EXPECT_EQ(output(), Lines{"ran"});
        EXPECT_FALSE(view->gestureHoldsElements()) << "the gesture was not ended before the script ran";
    }
};

TEST_F(GesturePluginTest, theMenuEntryEndsTheErasureFirst) { editsWhileErasing(Way::MENU); }
TEST_F(GesturePluginTest, theToolbarButtonEndsTheErasureFirst) { editsWhileErasing(Way::TOOLBAR); }
TEST_F(GesturePluginTest, theCanvasShortcutEndsTheErasureFirst) { editsWhileErasing(Way::SHORTCUT); }

TEST_F(InstalledPluginTest, aPluginIsNotRunWhileAJobBlocksTheApplication) {
    install(INSTALLED);
    auto button = makeToolButton();
    g_object_ref_sink(button.get());
    control->block("job");

    EXPECT_FALSE(menuEntryEnabled());
    EXPECT_FALSE(gtk_widget_get_sensitive(button.get()));
    activateMenuEntry();
    pressShortcut();
    EXPECT_EQ(output(), Lines{});

    control->unblock("job");
    pump();
    EXPECT_EQ(output(), Lines{}) << "a refused command is not run later";
    EXPECT_TRUE(menuEntryEnabled());
    EXPECT_TRUE(gtk_widget_get_sensitive(button.get()));
    activateMenuEntry();
    EXPECT_EQ(output(), Lines{"ran"});
}

void answer(const char* response) {
    auto dialogs = messageDialogs();
    ASSERT_EQ(dialogs.size(), 1u);
    adw_message_dialog_response(ADW_MESSAGE_DIALOG(dialogs[0]), response);
    ToolFixture::pump();
}

class PluginCallTest: public LuaApiTest {
protected:
    void SetUp() override {
        LuaApiTest::SetUp();
        destroyMessageDialogs();  // Those of earlier tests
    }
    void TearDown() override {
        destroyMessageDialogs();
        LuaApiTest::TearDown();
    }
};

constexpr const char* ASKS = R"LUA(
function ask() app.openDialog('Proceed?', {'yes'}, 'answered') end
function answered(button)
    report('answered', button, app.getDocumentStructure().pages[1].pageWidth)
end
)LUA";

TEST_F(PluginCallTest, theAnswerOfADialogWaitsForARunningJob) {
    TestPlugin& p = load(ASKS);
    ASSERT_TRUE(p.call("ask"));
    pump();
    control->block("job");
    answer("1");
    EXPECT_EQ(p.output(), Lines{});

    control->unblock("job");
    pump();
    ASSERT_EQ(p.output().size(), 1u);
    EXPECT_EQ(p.output()[0].rfind("answered 1 ", 0), 0u) << p.output()[0];
}

/// A script waits for the answer, so it comes even when the document it asked about is gone: it acts on the one
/// which is open
TEST_F(PluginCallTest, theAnswerOfADialogComesAfterTheDocumentWasClosed) {
    TestPlugin& p = load(ASKS);
    ASSERT_TRUE(p.call("ask"));
    pump();
    control->newFile();
    pump();
    answer("1");
    ASSERT_EQ(p.output().size(), 1u);
}

TEST_F(PluginCallTest, theAnswerOfADialogEndsAGestureFirst) {
    TestPlugin& p = load(ASKS);
    ASSERT_TRUE(p.call("ask"));
    pump();
    addStroke(150);
    choose(TOOL_ERASER);
    control->getToolHandler()->setEraserType(ERASER_TYPE_DEFAULT);
    view->onButtonPressEvent(pos(100, 150));
    ASSERT_TRUE(view->gestureHoldsElements());
    answer("1");
    ASSERT_EQ(p.output().size(), 1u);
    EXPECT_FALSE(view->gestureHoldsElements());
}

/// Otherwise the second click on a broken command would do nothing at all
TEST_F(PluginCallTest, anErrorIsShownAgainWhenTheUserTriesAgain) {
    TestPlugin& p = load("function fail() error('broken') end");
    EXPECT_FALSE(p.call("fail"));
    pump();
    EXPECT_EQ(messageDialogs().size(), 1u);
    destroyMessageDialogs();
    EXPECT_FALSE(p.call("fail"));
    pump();
    EXPECT_EQ(messageDialogs().size(), 1u);
}

/// app.addImages() asks the file system for the path, which throws a C++ exception for a name which is too long
TEST_F(PluginCallTest, aCppExceptionIsALuaError) {
    TestPlugin& p = load(R"LUA(
function run()
    local ok, message = pcall(app.addImages, { images = { { path = '/' .. string.rep('a', 5000) } } })
    report('ok', ok, type(message))
end
)LUA");
    EXPECT_TRUE(p.call("run"));
    EXPECT_EQ(p.output(), Lines{"ok false string"});
}

/// app.changeActionState() tells the listeners of the action at once, which gives a call inside a call
class NestedPluginCallTest: public PluginCallTest {
protected:
    template <class Fn>
    void whenTheFillChanges(Fn fn) {
        inside = std::move(fn);
        auto action = control->getActionDatabase()->getAction(Action::TOOL_FILL);
        g_signal_connect(action.get(), "notify::state", G_CALLBACK(+[](GObject*, GParamSpec*, gpointer self) {
                             static_cast<NestedPluginCallTest*>(self)->inside();
                         }),
                         this);
    }
    void TearDown() override {
        inside = [] {};  // Closing the window changes the fill too, when the plugin is gone
        PluginCallTest::TearDown();
    }
    std::function<void()> inside;
};

constexpr const char* NESTED = R"LUA(
function outer()
    app.changeActionState('tool-fill', not app.getActionState('tool-fill'))
    report('outer')
end
function inner() report('inner') end
function forever() while true do end end
)LUA";

TEST_F(NestedPluginCallTest, aCallInsideACallRuns) {
    TestPlugin& p = load(NESTED);
    whenTheFillChanges([&p] { EXPECT_TRUE(p.call("inner")); });
    EXPECT_TRUE(p.call("outer"));
    EXPECT_EQ(p.output(), (Lines{"inner", "outer"}));
}

TEST_F(NestedPluginCallTest, aCallInsideACallSharesItsTime) {
    TestPlugin& p = load(NESTED, "timeLimit=0.3\n");
    whenTheFillChanges([&p] { EXPECT_FALSE(p.call("forever")); });
    EXPECT_FALSE(p.call("outer"));
    EXPECT_EQ(p.output(), Lines{});
    pump();
    EXPECT_EQ(messageDialogs().size(), 1u) << "both calls were stopped for the same reason, which is one message";
}

/// As a modal dialog or a program which the script waits for in C code
TEST_F(NestedPluginCallTest, waitingIsNotTheScriptsTime) {
    TestPlugin& p = load(NESTED, "timeLimit=0.3\n");
    whenTheFillChanges([] { g_usleep(600'000); });
    EXPECT_TRUE(p.call("outer"));
    EXPECT_EQ(p.output(), Lines{"outer"});
}

constexpr const char* SHORT_BUDGET = "[plugin]\ntimeLimit=0.3\n";

TEST_F(InstalledPluginTest, anEndlessScriptIsStopped) {
    install(R"LUA(
function initUi()
    app.registerUi{ menu = 'Run', callback = 'run', accelerator = '<Control><Alt>F9' }
    app.registerUi{ menu = 'Other', callback = 'other', shortcut = 'j' }
end
function run()
    -- Catching the error does not help
    while true do
        pcall(function() while true do end end)
        local co = coroutine.wrap(function() while true do end end)
        pcall(co)
    end
end
function other() report('other') end
)LUA",
            SHORT_BUDGET);
    activateMenuEntry();
    EXPECT_EQ(messageDialogs().size(), 1u);
    destroyMessageDialogs();
    // The next call has its whole time again
    pressShortcut();
    EXPECT_EQ(output(), Lines{"other"});
}

TEST_F(InstalledPluginTest, anEndlessLoadIsStopped) {
    install("while true do end\n", SHORT_BUDGET);
    EXPECT_EQ(messageDialogs().size(), 1u);
    destroyMessageDialogs();
}

}  // namespace

#endif
