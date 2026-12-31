/*
 * Xournal++
 *
 * GTK integration tests for plugin permissions: API enforcement, document-edit context tracking, bypass attempts,
 * permission question dialog, persistence, escalation on start/reload and narrow layout.
 *
 * @license GNU GPLv2 or later
 */

#include <fstream>
#include <memory>
#include <string>
#include <vector>

#include <adwaita.h>
#include <config-features.h>
#include <gtest/gtest.h>

#include "control/Control.h"
#include "control/PageBackgroundChangeController.h"
#include "control/ToolHandler.h"
#include "control/commands/CommandRegistry.h"
#include "control/events/AppEvents.h"
#include "control/settings/Settings.h"
#include "control/tools/EditSelection.h"
#include "model/Document.h"
#include "plugin/Plugin.h"
#include "plugin/PluginController.h"
#include "plugin/PluginPermissions.h"
#include "undo/ElementSteps.h"
#include "undo/UndoRedoHandler.h"

#include "InstalledPluginFixture.h"
#include "PluginManagerDriver.h"
#include "Talker.h"
#include "TempDir.h"
#include "ToastTexts.h"
#include "WaitFor.h"

#ifdef ENABLE_PLUGINS

extern "C" {
#include <lua.h>
}

namespace {

using xoj::test::talkerInLua;

using xoj::test::runMainLoop;
using xoj::test::toastTexts;
using xoj::test::waitFor;

/// Minimal valid 1x1 PNG bytes for testing app.addImages with data and path
std::string tinyPngBytes() {
    static const unsigned char kPng[] = {
            0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A, 0x00, 0x00, 0x00, 0x0D, 0x49, 0x48, 0x44, 0x52, 0x00, 0x00,
            0x00, 0x01, 0x00, 0x00, 0x00, 0x01, 0x08, 0x02, 0x00, 0x00, 0x00, 0x90, 0x77, 0x53, 0xDE, 0x00, 0x00, 0x00,
            0x0C, 0x49, 0x44, 0x41, 0x54, 0x08, 0xD7, 0x63, 0xF8, 0xCF, 0xC0, 0x00, 0x00, 0x03, 0x01, 0x01, 0x00, 0x18,
            0xDD, 0x8D, 0xB0, 0x00, 0x00, 0x00, 0x00, 0x49, 0x45, 0x4E, 0x44, 0xAE, 0x42, 0x60, 0x82};
    return std::string(reinterpret_cast<const char*>(kPng), sizeof(kPng));
}

/// Reads a Lua global string from a Plugin without needing io.open (works even with permissions=)
std::string luaGlobalString(const Plugin& plugin, const char* name) {
    lua_State* L = plugin.getLuaState();
    if (!L) {
        return "";
    }
    lua_getglobal(L, name);
    size_t len = 0;
    const char* s = lua_tolstring(L, -1, &len);
    std::string out = s ? std::string(s, len) : "";
    lua_pop(L, 1);
    return out;
}

class PluginPermissionsGtkTest: public ::testing::Test, public ToolFixture {
protected:
    void SetUp() override {
        ToolFixture::setUp();
        destroyMessageDialogs();
        pump();
    }

    void TearDown() override {
        plugins.clear();
        destroyMessageDialogs();
        ToolFixture::tearDown();
    }

    struct Loaded {
        xoj::test::TempDir dir;
        std::unique_ptr<Plugin> plugin;
    };

    Loaded& loadPlugin(const std::string& name, const std::string& permsIni, const std::string& script) {
        auto item = std::make_unique<Loaded>();
        {
            std::ofstream ini(item->dir / "plugin.ini");
            ini << "[default]\nenabled=true\n\n[plugin]\nmainfile=main.lua\n";
            if (!permsIni.empty()) {
                ini << permsIni << "\n";
            }
        }
        std::ofstream(item->dir / "main.lua") << script;
        item->plugin = std::make_unique<Plugin>(control.get(), name, item->dir.path());
        item->plugin->loadScript();
        EXPECT_TRUE(item->plugin->isValid()) << name << ": " << item->plugin->getLoadProblem();
        item->plugin->registerToolbar();
        pump();
        plugins.push_back(std::move(item));
        return *plugins.back();
    }

    void userEdit() {
        auto stroke = std::make_unique<Stroke>();
        stroke->addPoint(Point(100, 100));
        stroke->addPoint(Point(200, 100));
        xoj::undo::insertAsStep(*control->getDocument(), *control->getUndoRedoHandler(), page,
                                *page->getSelectedLayer(), std::move(stroke));
    }

    std::vector<std::unique_ptr<Loaded>> plugins;
};

// ---------------------------------------------------------------- API file & process gates

TEST_F(PluginPermissionsGtkTest, fileApiFunctionsBlockedWithoutFilesAndAllowedWithFiles) {
    xoj::test::TempDir outside;
    const fs::path extPng = outside / "ext.png";
    {
        const std::string png = tinyPngBytes();
        std::ofstream(extPng, std::ios::binary).write(png.data(), static_cast<std::streamsize>(png.size()));
    }
    const fs::path src = outside / "a.txt";
    const fs::path dst = outside / "b.txt";
    const fs::path outPdf = outside / "out.pdf";
    std::ofstream(src) << "hi";

    const std::string script = std::string(R"LUA(
        local extPng = [==[)LUA") +
                               extPng.string() + R"LUA(]==]
        local src = [==[)LUA" + src.string() +
                               R"LUA(]==]
        local dst = [==[)LUA" + dst.string() +
                               R"LUA(]==]
        local ownPng = [==[)LUA" +
                               (outside / "placeholder").string() + R"LUA(]==]
        local outPdf = [==[)LUA" +
                               outPdf.string() + R"LUA(]==]
        result = ""
        local function check(label, fn)
            local ok, err = pcall(fn)
            if ok then
                result = result .. label .. ":OK;"
            else
                local mentions = (tostring(err):find("files", 1, true) ~= nil) and
                                 (tostring(err):find("plugin.ini", 1, true) ~= nil)
                result = result .. label .. (mentions and ":DENIED;" or (":OTHER(" .. tostring(err) .. ");"))
            end
        end
        function run()
            check("export", function() app.export({ outputFile = outPdf }) end)
            check("rename", function() app.glib_rename(src, dst) end)
            check("folder", function() app.getFolder("data") end)
            check("open", function() app.openFile(src, 1, true) end)
            check("extImg", function() app.addImages({ images = { { path = extPng, x = 10, y = 10 } } }) end)
            local ownData = xoj.plugin.readFile("own.png")
            check("ownImgPath", function() app.addImages({ images = { { path = ownImgFile, x = 10, y = 10 } } }) end)
            check("ownImgData", function() app.addImages({ images = { { data = ownData, x = 20, y = 20 } } }) end)
        end
    )LUA";

    // Without files permission: all external file APIs denied, own-folder image path & data allowed!
    auto& noFiles = loadPlugin("nofiles", "permissions=", script);
    {
        const std::string png = tinyPngBytes();
        std::ofstream(noFiles.dir / "own.png", std::ios::binary)
                .write(png.data(), static_cast<std::streamsize>(png.size()));
    }
    lua_pushstring(noFiles.plugin->getLuaState(), (noFiles.dir / "own.png").string().c_str());
    lua_setglobal(noFiles.plugin->getLuaState(), "ownImgFile");
    ASSERT_TRUE(noFiles.plugin->call("run"));
    pump();
    EXPECT_EQ(luaGlobalString(*noFiles.plugin, "result"),
              "export:DENIED;rename:DENIED;folder:DENIED;open:DENIED;extImg:DENIED;ownImgPath:OK;ownImgData:OK;");
    EXPECT_FALSE(fs::exists(outPdf));
    EXPECT_FALSE(fs::exists(dst));

    // With files permission: external file APIs work
    auto& withFiles = loadPlugin("withfiles", "permissions=files", script);
    {
        const std::string png = tinyPngBytes();
        std::ofstream(withFiles.dir / "own.png", std::ios::binary)
                .write(png.data(), static_cast<std::streamsize>(png.size()));
    }
    lua_pushstring(withFiles.plugin->getLuaState(), (withFiles.dir / "own.png").string().c_str());
    lua_setglobal(withFiles.plugin->getLuaState(), "ownImgFile");
    ASSERT_TRUE(withFiles.plugin->call("run"));
    pump();
    EXPECT_EQ(luaGlobalString(*withFiles.plugin, "result"),
              "export:OK;rename:OK;folder:OK;open:OK;extImg:OK;ownImgPath:OK;ownImgData:OK;");
    EXPECT_TRUE(fs::exists(outPdf));
    EXPECT_TRUE(fs::exists(dst));
}

TEST_F(PluginPermissionsGtkTest, processRunRequiresProcessesPermission) {
    auto& noProc = loadPlugin("noproc", "permissions=", R"LUA(
        local ok, err = pcall(xoj.process.run, { argv = { "true" } })
        res = (not ok and tostring(err):find("processes", 1, true) and tostring(err):find("plugin.ini", 1, true))
              and "DENIED" or tostring(err)
    )LUA");
    EXPECT_EQ(luaGlobalString(*noProc.plugin, "res"), "DENIED");

    auto& withProc = loadPlugin("withproc", "permissions=processes", talkerInLua() + R"LUA(
        done = ""
        xoj.process.run{ argv = { talker, "print", "ok" }, onDone = function(r) done = r.stdout end }
    )LUA");
    ASSERT_TRUE(waitFor([&] { return luaGlobalString(*withProc.plugin, "done") == "ok"; }));
}

// ---------------------------------------------------------------- Document edit permission & bypasses

TEST_F(PluginPermissionsGtkTest, editBlockedInCallbacksAndAllowedOnUserClickAndItsDialogAnswer) {
    auto& p = loadPlugin("noedit", "permissions=", R"LUA(
        log = ""
        local function tryEdit(tag, fn)
            local ok, err = pcall(fn)
            if ok then
                log = log .. tag .. ":OK;"
            elseif tostring(err):find("edit", 1, true) then
                log = log .. tag .. ":DENIED;"
            else
                log = log .. tag .. ":OTHER(" .. tostring(err) .. ");"
            end
        end

        function initUi()
            -- Direct call during initUi (nobody clicked)
            tryEdit("initUi", function()
                app.addStrokes{ strokes = { { x = { 10, 20 }, y = { 10, 20 } } }, allowUndoRedoAction = "none" }
            end)
            xoj.commands.add{
                id = "draw",
                label = "Draw",
                run = function()
                    tryEdit("userCmd", function()
                        app.addStrokes{ strokes = { { x = { 10, 30 }, y = { 10, 30 } } }, allowUndoRedoAction = "none" }
                    end)
                    -- Create a coroutine during the user click, to be resumed later by a timer
                    savedCo = coroutine.create(function()
                        tryEdit("coInTimer", function()
                            app.addStrokes{ strokes = { { x = { 5, 15 }, y = { 5, 15 } } }, allowUndoRedoAction = "none" }
                        end)
                    end)
                    -- Open a dialog from the user click
                    app.openDialog("Proceed?", { [1] = "Yes" }, "userDialogAnswer")
                end
            }
        end

        function userDialogAnswer()
            tryEdit("userDialog", function()
                app.addStrokes{ strokes = { { x = { 20, 40 }, y = { 20, 40 } } }, allowUndoRedoAction = "none" }
            end)
        end

        function timerDialogAnswer()
            tryEdit("timerDialog", function()
                app.addStrokes{ strokes = { { x = { 30, 50 }, y = { 30, 50 } } }, allowUndoRedoAction = "none" }
            end)
        end

        function startTimerTests()
            xoj.timer(50, function(t)
                t:remove()
                tryEdit("timerStroke", function()
                    app.addStrokes{ strokes = { { x = { 1, 2 }, y = { 1, 2 } } }, allowUndoRedoAction = "none" }
                end)
                tryEdit("timerAction", function()
                    app.activateAction("new-page-after")
                end)
                tryEdit("timerCmdAction", function()
                    xoj.commands.run("new-page-after")
                end)
                -- Built-in non-editing action and read-only getActionState still work from timer
                tryEdit("timerZoom", function()
                    assert(xoj.commands.run("zoom-in"))
                    assert(app.getActionState("tool-color") ~= nil)
                end)
                -- Non-selection tool color works, selection=true does not
                tryEdit("timerToolColor", function()
                    app.changeToolColor({ color = 0x112233, selection = false })
                end)
                tryEdit("timerSelColor", function()
                    app.changeToolColor({ color = 0x112233, selection = true })
                end)
                -- Calling own command from timer counts as not asked for
                tryEdit("timerOwnCmd", function()
                    xoj.commands.run("noedit.draw")
                end)
                -- Resuming coroutine created during user click
                if savedCo then
                    coroutine.resume(savedCo)
                end
                -- Opening a dialog from a timer: its answer is NOT user-asked
                app.openDialog("From timer?", { [1] = "Go" }, "timerDialogAnswer")
                timerDone = "yes"
            end)
        end
    )LUA");

    EXPECT_EQ(elementCount(), 0U);
    EXPECT_EQ(luaGlobalString(*p.plugin, "log"), "initUi:DENIED;");

    // User runs the command: edit works + dialog opens
    ASSERT_TRUE(control->getCommands().run("noedit.draw"));
    pump();
    EXPECT_EQ(elementCount(), 1U);
    ASSERT_EQ(messageDialogs().size(), 1U);
    adw_message_dialog_response(ADW_MESSAGE_DIALOG(messageDialogs().front()), "1");
    pump();
    EXPECT_EQ(elementCount(), 2U);

    // Trigger timer tests
    ASSERT_TRUE(p.plugin->call("startTimerTests"));
    ASSERT_TRUE(waitFor([&] { return luaGlobalString(*p.plugin, "timerDone") == "yes"; }));
    pump();

    // Answer the dialog that the timer opened: must still be denied!
    auto dialogs = messageDialogs();
    ASSERT_FALSE(dialogs.empty());
    for (GtkWindow* d: dialogs) {
        adw_message_dialog_response(ADW_MESSAGE_DIALOG(d), "1");
    }
    pump();

    const std::string log = luaGlobalString(*p.plugin, "log");
    EXPECT_NE(log.find("userCmd:OK;"), std::string::npos) << log;
    EXPECT_NE(log.find("userDialog:OK;"), std::string::npos) << log;
    EXPECT_NE(log.find("timerStroke:DENIED;"), std::string::npos) << log;
    EXPECT_NE(log.find("timerAction:DENIED;"), std::string::npos) << log;
    EXPECT_NE(log.find("timerCmdAction:DENIED;"), std::string::npos) << log;
    EXPECT_NE(log.find("timerZoom:OK;"), std::string::npos) << log;
    EXPECT_NE(log.find("timerToolColor:OK;"), std::string::npos) << log;
    EXPECT_NE(log.find("timerSelColor:DENIED;"), std::string::npos) << log;
    EXPECT_NE(log.find("coInTimer:DENIED;"), std::string::npos) << log;
    EXPECT_NE(log.find("timerDialog:DENIED;"), std::string::npos) << log;
    // Element count stayed at 2 (neither timer nor timer-opened dialog nor timer->ownCmd added strokes)
    EXPECT_EQ(elementCount(), 2U);
    EXPECT_EQ(control->getDocument()->getPageCount(), 1U);
}

TEST_F(PluginPermissionsGtkTest, callbackCannotBypassEditViaAnotherPluginOrDirectEventFunctionOrGc) {
    // Plugin B HAS edit permission and exposes a command that adds a stroke
    auto& pluginB = loadPlugin("helperB", "permissions=edit", R"LUA(
        bLog = ""
        function initUi()
            xoj.commands.add{
                id = "add",
                label = "Add",
                run = function()
                    local ok, err = pcall(function()
                        app.addStrokes{ strokes = { { x = { 10, 50 }, y = { 10, 50 } } }, allowUndoRedoAction = "none" }
                    end)
                    bLog = bLog .. (ok and "OK;" or "DENIED;")
                end
            }
        end
    )LUA");

    // Plugin A has NO edit permission; tries:
    // (1) xoj.commands.run("helperB.add") from a timer (confused deputy)
    // (2) Passing app.addStrokes directly as event handler
    // (3) __gc finalizer editing on unload
    auto& pluginA = loadPlugin("callerA", "permissions=", R"LUA(
        aDone = ""
        evChecked = ""
        local savedAdd = app.addStrokes
        xoj.events.on("pagesEdited", savedAdd)
        xoj.events.on("pagesEdited", function(c)
            assert(getmetatable(c) == nil)
            local ok, err = pcall(savedAdd, { strokes = { { x = { 1, 5 }, y = { 1, 5 } } },
                                              allowUndoRedoAction = "none" })
            evChecked = (not ok and tostring(err):find("edit", 1, true)) and "DENIED" or "OK"
        end)
        gcTrap = setmetatable({}, {
            __gc = function()
                pcall(function()
                    app.addStrokes{ strokes = { { x = { 1, 5 }, y = { 1, 5 } } }, allowUndoRedoAction = "none" }
                end)
            end
        })
        xoj.timer(50, function(t)
            t:remove()
            xoj.commands.run("helperB.add")
            aDone = "yes"
        end)
    )LUA");

    ASSERT_TRUE(waitFor([&] { return luaGlobalString(*pluginA.plugin, "aDone") == "yes"; }));
    pump();
    EXPECT_EQ(luaGlobalString(*pluginB.plugin, "bLog"), "DENIED;");
    EXPECT_EQ(elementCount(), 0U);

    // User edit triggers pagesEdited -> savedAdd (app.addStrokes) fails without adding a stroke
    userEdit();
    pump();
    EXPECT_EQ(luaGlobalString(*pluginA.plugin, "evChecked"), "DENIED");
    EXPECT_EQ(elementCount(), 1U);

    // Unloading pluginA runs __gc finalizer -> blocked from editing document
    ASSERT_TRUE(pluginA.plugin->unload());
    pump();
    EXPECT_EQ(elementCount(), 1U);

    // Direct user run of helperB.add DOES succeed
    ASSERT_TRUE(control->getCommands().run("helperB.add"));
    pump();
    EXPECT_EQ(elementCount(), 2U);
    EXPECT_EQ(luaGlobalString(*pluginB.plugin, "bLog"), "DENIED;OK;");
}

TEST_F(PluginPermissionsGtkTest, editPermissionAllowsTimerEventAndProcessOnDoneToEdit) {
    auto& p = loadPlugin("canedit", "permissions=edit,processes", R"LUA(
        done = ""
        xoj.events.on("currentPageChanged", function()
            if not evRan then
                evRan = true
                app.addStrokes{ strokes = { { x = { 1, 10 }, y = { 1, 10 } } }, allowUndoRedoAction = "none" }
            end
        end)
        xoj.timer(50, function(t)
            t:remove()
            app.addStrokes{ strokes = { { x = { 2, 20 }, y = { 2, 20 } } }, allowUndoRedoAction = "none" }
            done = "timer"
        end)
    )LUA");

    ASSERT_TRUE(waitFor([&] { return luaGlobalString(*p.plugin, "done") == "timer"; }));
    pump();
    EXPECT_EQ(elementCount(), 1U);

    control->getPageBackgroundChangeController()->insertNewPage(1, false);
    control->firePageSelected(size_t{1});
    pump();
    EXPECT_EQ(control->getDocument()->getPage(1)->getSelectedLayer()->getElementsView().size(), 1U);

    // Process onDone blocked without edit, allowed with edit
    auto& procNoEdit = loadPlugin("procnoedit", "permissions=processes", talkerInLua() + R"LUA(
        res = ""
        xoj.process.run{
            argv = { talker, "print", "hi" },
            onDone = function()
                local ok, err = pcall(function()
                    app.addStrokes{ strokes = { { x = { 5, 15 }, y = { 5, 15 } } }, allowUndoRedoAction = "none" }
                end)
                res = (not ok and tostring(err):find("edit", 1, true)) and "DENIED" or "OK"
            end
        }
    )LUA");
    ASSERT_TRUE(waitFor([&] { return !luaGlobalString(*procNoEdit.plugin, "res").empty(); }));
    EXPECT_EQ(luaGlobalString(*procNoEdit.plugin, "res"), "DENIED");

    auto& procEdit = loadPlugin("procedit", "permissions=processes,edit", talkerInLua() + R"LUA(
        res = ""
        xoj.process.run{
            argv = { talker, "print", "hi" },
            onDone = function()
                app.addStrokes{ strokes = { { x = { 5, 15 }, y = { 5, 15 } } }, allowUndoRedoAction = "none" }
                res = "OK"
            end
        }
    )LUA");
    ASSERT_TRUE(waitFor([&] { return luaGlobalString(*procEdit.plugin, "res") == "OK"; }));
    EXPECT_EQ(control->getDocument()->getPage(1)->getSelectedLayer()->getElementsView().size(), 2U);
}

TEST_F(PluginPermissionsGtkTest, dialogOpenedFromTimerCannotGainEditByReplacingGlobalCallback) {
    // Even if a user click later overwrites _G.sharedAnswer before the timer-opened dialog is clicked,
    // the dialog's answer still runs without user-asked authority.
    auto& p = loadPlugin("dlgswap", "permissions=", R"LUA(
        log = ""
        function sharedAnswer()
            local ok, err = pcall(function()
                app.addStrokes{ strokes = { { x = { 10, 20 }, y = { 10, 20 } } }, allowUndoRedoAction = "none" }
            end)
            log = log .. (ok and "OK;" or (tostring(err):find("edit", 1, true) and "DENIED;" or "OTHER;"))
        end
        function initUi()
            xoj.commands.add{
                id = "swap",
                label = "Swap",
                run = function()
                    _G.sharedAnswer = function()
                        local ok, err = pcall(function()
                            app.addStrokes{ strokes = { { x = { 10, 20 }, y = { 10, 20 } } },
                                            allowUndoRedoAction = "none" }
                        end)
                        log = log .. (ok and "SWAPPED_OK;" or
                                (tostring(err):find("edit", 1, true) and "SWAPPED_DENIED;" or "OTHER;"))
                    end
                end
            }
        end
        xoj.timer(50, function(t)
            t:remove()
            app.openDialog("Timer dialog", { [1] = "Click" }, "sharedAnswer")
            opened = "yes"
        end)
    )LUA");

    ASSERT_TRUE(waitFor([&] { return luaGlobalString(*p.plugin, "opened") == "yes"; }));
    pump();
    ASSERT_EQ(messageDialogs().size(), 1U);
    // User runs swap command, replacing _G.sharedAnswer, then answers the timer-opened dialog
    ASSERT_TRUE(control->getCommands().run("dlgswap.swap"));
    pump();
    adw_message_dialog_response(ADW_MESSAGE_DIALOG(messageDialogs().front()), "1");
    pump();
    EXPECT_EQ(luaGlobalString(*p.plugin, "log"), "SWAPPED_DENIED;");
    EXPECT_EQ(elementCount(), 0U);
}

TEST_F(PluginPermissionsGtkTest, audioRecordBlockedFromTimerWithoutEverythingAndAllowedOnUserClick) {
    auto& noAll = loadPlugin("noall_audio", "permissions=files,processes,edit", R"LUA(
        log = ""
        local function check(tag, fn)
            local ok, err = pcall(fn)
            if ok then
                log = log .. tag .. ":OK;"
            elseif tostring(err):find("everything", 1, true) and tostring(err):find("plugin.ini", 1, true) then
                log = log .. tag .. ":DENIED;"
            else
                log = log .. tag .. ":OTHER(" .. tostring(err) .. ");"
            end
        end
        function initUi()
            xoj.commands.add{
                id = "rec",
                label = "Rec",
                run = function()
                    check("user", function() app.changeActionState("audio-record", false) end)
                end
            }
        end
        xoj.timer(50, function(t)
            t:remove()
            check("timerState", function() app.changeActionState("audio-record", true) end)
            check("timerActivate", function() app.activateAction("audio-record") end)
            check("timerCmd", function() xoj.commands.run("audio-record") end)
            done = "yes"
        end)
    )LUA");

    ASSERT_TRUE(waitFor([&] { return luaGlobalString(*noAll.plugin, "done") == "yes"; }));
    pump();
    ASSERT_TRUE(control->getCommands().run("noall_audio.rec"));
    pump();
    EXPECT_EQ(luaGlobalString(*noAll.plugin, "log"), "timerState:DENIED;timerActivate:DENIED;timerCmd:DENIED;user:OK;");

    // With `everything`, a timer may call audio-record without a permission error
    auto& withAll = loadPlugin("withall_audio", "permissions=everything", R"LUA(
        done = ""
        xoj.timer(50, function(t)
            t:remove()
            local ok, err = pcall(app.changeActionState, "audio-record", false)
            done = ok and "OK" or ("ERR:" .. tostring(err))
        end)
    )LUA");
    ASSERT_TRUE(waitFor([&] { return !luaGlobalString(*withAll.plugin, "done").empty(); }));
    EXPECT_EQ(luaGlobalString(*withAll.plugin, "done"), "OK");
}

TEST_F(PluginPermissionsGtkTest, toolAndTextActionsRequireEditOnlyWithSelectionOrOpenText) {
    auto& p = loadPlugin("tool_text_cond", "permissions=", R"LUA(
        log = ""
        done = ""
        local function check(tag, fn)
            local ok, err = pcall(fn)
            if ok then
                log = log .. tag .. ":OK;"
            elseif tostring(err):find("edit", 1, true) and tostring(err):find("plugin.ini", 1, true) then
                log = log .. tag .. ":DENIED;"
            else
                log = log .. tag .. ":OTHER(" .. tostring(err) .. ");"
            end
        end
        function runBatch(prefix)
            log = ""
            done = ""
            xoj.timer(50, function(t)
                t:remove()
                local fontName = app.getFont().name
                check(prefix .. "Color", function() app.changeActionState("tool-color", 0x112233) end)
                check(prefix .. "Size", function() app.changeActionState("tool-size", app.C.ToolSize_thick) end)
                check(prefix .. "Fill", function() app.changeActionState("tool-fill", true) end)
                check(prefix .. "Style", function() app.changeActionState("tool-pen-line-style", "dash") end)
                check(prefix .. "Font", function() app.changeActionState("font", fontName .. " 14") end)
                check(prefix .. "SetFont", function() app.setFont({ size = 14 }) end)
                check(prefix .. "Align", function() app.changeActionState("text-alignment", 0) end)
                check(prefix .. "Justify", function() app.changeActionState("text-justify", false) end)
                check(prefix .. "Bold", function() app.changeActionState("text-bold", true) end)
                check(prefix .. "Italic", function() app.changeActionState("text-italic", true) end)
                check(prefix .. "Underline", function() app.changeActionState("text-underline", true) end)
                check(prefix .. "Highlight", function() app.changeActionState("text-highlight", true) end)
                done = "yes"
            end)
        end
    )LUA");

    auto runBatch = [&](const char* prefix) -> std::string {
        EXPECT_TRUE(p.plugin->call("runBatch", std::string(prefix)));
        EXPECT_TRUE(waitFor([&] { return luaGlobalString(*p.plugin, "done") == "yes"; }));
        pump();
        return luaGlobalString(*p.plugin, "log");
    };

    // 1. Neither selection nor open text editor -> all succeed from a timer without `edit`
    EXPECT_EQ(runBatch("idle_"),
              "idle_Color:OK;idle_Size:OK;idle_Fill:OK;idle_Style:OK;idle_Font:OK;idle_SetFont:OK;"
              "idle_Align:OK;idle_Justify:OK;idle_Bold:OK;idle_Italic:OK;idle_Underline:OK;idle_Highlight:OK;");

    // 2. Active selection -> all require `edit`
    auto stroke = std::make_unique<Stroke>();
    stroke->addPoint(Point(100, 100));
    stroke->addPoint(Point(200, 100));
    Element* raw = stroke.get();
    xoj::undo::insertAsStep(*control->getDocument(), *control->getUndoRedoHandler(), page, *page->getSelectedLayer(),
                            std::move(stroke));
    xournal->setSelection(SelectionFactory::createFromElementOnActiveLayer(control.get(), page, view, raw).release());
    pump();

    EXPECT_EQ(runBatch("sel_"),
              "sel_Color:DENIED;sel_Size:DENIED;sel_Fill:DENIED;sel_Style:DENIED;sel_Font:DENIED;sel_SetFont:DENIED;"
              "sel_Align:DENIED;sel_Justify:DENIED;sel_Bold:DENIED;sel_Italic:DENIED;sel_Underline:DENIED;"
              "sel_Highlight:DENIED;");

    // 3. Clear selection and open a text editor -> all require `edit`
    control->clearSelection();
    pump();
    view->startText(105, 305);
    pump();
    ASSERT_NE(control->getTextEditor(), nullptr);

    EXPECT_EQ(runBatch("txt_"),
              "txt_Color:DENIED;txt_Size:DENIED;txt_Fill:DENIED;txt_Style:DENIED;txt_Font:DENIED;txt_SetFont:DENIED;"
              "txt_Align:DENIED;txt_Justify:DENIED;txt_Bold:DENIED;txt_Italic:DENIED;txt_Underline:DENIED;"
              "txt_Highlight:DENIED;");

    // 4. Close text editor -> allowed again
    xournal->endTextAllPages();
    pump();
    ASSERT_EQ(control->getTextEditor(), nullptr);
    EXPECT_EQ(runBatch("after_"),
              "after_Color:OK;after_Size:OK;after_Fill:OK;after_Style:OK;after_Font:OK;after_SetFont:OK;"
              "after_Align:OK;after_Justify:OK;after_Bold:OK;after_Italic:OK;after_Underline:OK;after_Highlight:OK;");
}

}  // namespace

#endif
