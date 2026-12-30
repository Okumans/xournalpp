/*
 * Xournal++
 *
 * A picture which the user picked may be read by xoj.image: only that file, only as a picture, only while it is chosen
 *
 * @license GNU GPLv2 or later
 */

#include <fstream>
#include <string>
#include <vector>

#include <gdk-pixbuf/gdk-pixbuf.h>
#include <gtest/gtest.h>

#include "control/Control.h"
#include "control/settings/Settings.h"
#include "control/toolstyle/ToolController.h"
#include "plugin/Plugin.h"
#include "plugin/PluginController.h"
#include "plugin/PluginSettings.h"

#include "ChooserDriver.h"
#include "FormDriver.h"
#include "InstalledPluginFixture.h"
#include "WaitFor.h"

#ifdef ENABLE_PLUGINS

namespace {

GtkWindow* preferences() {
    return findWindow([](GtkWindow* w) -> bool { return ADW_IS_PREFERENCES_WINDOW(w); });
}

/// As the user does it, in the window for it
void pick(const FormDriver& form, const std::string& label, const fs::path& path) {
    g_signal_emit_by_name(form.button(label, "document-open-symbolic"), "clicked");
    answerChooser(path);
    EXPECT_TRUE(xoj::test::waitFor([&]() {
        const char* tip = gtk_widget_get_tooltip_text(form.row(label));
        return tip && path == tip;
    })) << path;
}

class LuaPickedFile: public InstalledPluginTest {
protected:
    void SetUp() override {
        char* tmp = g_dir_make_tmp("xoj-picked-XXXXXX", nullptr);
        folder = tmp;
        g_free(tmp);
        for (const char* name: {"picked.png", "neighbour.png", "secret.png"}) {
            GdkPixbuf* picture = gdk_pixbuf_new(GDK_COLORSPACE_RGB, false, 8, 7, 5);
            gdk_pixbuf_fill(picture, 0xff0000ff);
            EXPECT_TRUE(gdk_pixbuf_save(picture, (folder / name).c_str(), "png", nullptr, nullptr));
            g_object_unref(picture);
        }
        std::ofstream(folder / "words.png") << "secret words";
        fs::create_symlink("picked.png", folder / "link.png");
    }
    void TearDown() override {
        for (GtkWindow* w: {fileChooser(), preferences(), openFormDialog()}) {
            if (w) {
                gtk_window_destroy(w);
            }
        }
        pump();
        for (const char* data: {"pluginSettings", "pluginPickedFiles"}) {
            control->getSettings()->getCustomElement(data).clear();
        }
        InstalledPluginTest::TearDown();
        std::error_code ec;
        fs::remove_all(folder, ec);
    }

    void startWith(const std::string& script) {
        // Without the permission "files" there is no io: what the script has to say is a setting
        addPlugin("calltest",
                  "local said = {}\n"
                  "function say(...)\n"
                  "  local t = table.pack(...)\n"
                  "  for i = 1, t.n do t[i] = tostring(t[i]) end\n"
                  "  said[#said + 1] = table.concat(t, ' ')\n"
                  "  xoj.settings.set('said', said)\n"
                  "end\n"
                  "function read(path)\n"
                  "  local ok, r = pcall(xoj.image, path)\n"
                  "  say(ok, ok and r.width .. 'x' .. r.height or r)\n"
                  "end\n" +
                          script,
                  "api=2\npermissions=\n");
        start();
        for (const char* data: {"pluginSettings", "pluginPickedFiles"}) {
            control->getSettings()->getCustomElement(data).clear();
        }
    }
    PluginController& plugins() const { return *control->getPluginController(); }
    xoj::plugin::PluginSettings stored() const { return {*control->getSettings(), "calltest"}; }
    void call(const std::string& function) {
        auto* plugin = const_cast<Plugin*>(plugins().find("calltest"));
        ASSERT_TRUE(plugin && plugin->isValid()) << (plugin ? plugin->getLoadProblem() : "");
        EXPECT_TRUE(plugin->call(function));
        pump();
    }
    std::string said() const { return stored().get("said").value_or("nothing"); }

    /// What the script gets for the path: "true 7x5" or an error
    std::string read(const std::string& path) {
        stored().set("which", "\"" + path + "\"");
        call("readWhich");
        const std::string all = said();
        const size_t last = all.rfind("\",\"");
        return all.substr(last == std::string::npos ? 2 : last + 3);
    }
    std::string read(const fs::path& path) { return read(path.string()); }
    static bool isRefused(const std::string& answer) {
        return answer.find("is outside of the plugin's folder") != std::string::npos;
    }

    void pickInPreferences(const fs::path& path) {
        control->showPluginSettings("calltest", gtkWindow(), nullptr);
        pump();
        const FormDriver form(GTK_WIDGET(preferences()));
        pick(form, "Picture", path);
        gtk_window_close(preferences());
        pump();
    }

    fs::path folder;
};

constexpr const char* FIELD = R"LUA(
    mode = mode or "open"
    group = xoj.settings.add{ fields = { { kind = "file", id = "picture", label = "Picture", mode = mode } } }
    function readWhich() read(xoj.settings.get("which")) end
    function setIt() xoj.settings.set("picture", xoj.settings.get("which")) end
    function open()
        xoj.dialog{ title = "T", fields = { { kind = "file", id = "a", label = "Picture" } },
                    values = { a = xoj.settings.get("which") }, run = function(v) say("got", v.a) end }
    end
    function other() say(io.open, require("io").open, (pcall(dofile, xoj.settings.get("which")))) end
)LUA";

TEST_F(LuaPickedFile, theOneOfASetting) {
    startWith(FIELD);
    const fs::path picked = folder / "picked.png";
    EXPECT_TRUE(isRefused(read(picked)));
    pickInPreferences(picked);
    EXPECT_EQ(stored().get("picture"), "\"" + picked.string() + "\"");
    EXPECT_EQ(read(picked), "true 7x5\"]");
    EXPECT_TRUE(isRefused(read(folder / "neighbour.png")));
    EXPECT_TRUE(isRefused(read(folder / "." / "picked.png"))) << "only as it was given";
    EXPECT_TRUE(isRefused(read(folder)));

    // It stays after a restart of the script, and with the settings
    plugins().setOn("calltest", false);
    plugins().setOn("calltest", true);
    EXPECT_EQ(read(picked), "true 7x5\"]");
    call("other");
    EXPECT_NE(said().find("\"nil nil false\""), std::string::npos) << said();
}

/// The same in the style bar
TEST_F(LuaPickedFile, theOneOfAnOptionOfATool) {
    startWith(std::string(FIELD) + R"LUA(
        xoj.tools.add{ id = "t", label = "T", press = function() end, options = {
            "picture", { kind = "file", id = "own", label = "Own" } } }
        function setIt() xoj.settings.set("own", xoj.settings.get("which")) end
    )LUA");
    ASSERT_TRUE(control->getToolController().selectTool("calltest.t"));
    pump();
    const auto button = [this](const std::string& id, const std::string& label) {
        GtkWidget* group = findWidget(GTK_WIDGET(gtkWindow()), [&](GtkWidget* w) {
            return "styleBarGroup-option-" + id == gtk_widget_get_name(w);
        });
        return findWidget(group, [&](GtkWidget* w) {
            return GTK_IS_BUTTON(w) && label == (gtk_button_get_label(GTK_BUTTON(w)) ?: "");
        });
    };
    const auto pickInBar = [&](const std::string& id, const fs::path& path) {
        g_signal_emit_by_name(button(id, "Choose…"), "clicked");
        answerChooser(path);
        EXPECT_TRUE(xoj::test::waitFor([&]() { return stored().get(id) == "\"" + path.string() + "\""; }));
    };
    const fs::path picked = folder / "picked.png";
    const fs::path neighbour = folder / "neighbour.png";
    for (const std::string id: {"picture", "own"}) {
        EXPECT_TRUE(isRefused(read(picked))) << id;
        pickInBar(id, picked);
        EXPECT_EQ(read(picked), "true 7x5\"]") << id;
        EXPECT_TRUE(isRefused(read(neighbour))) << id;
        pickInBar(id, neighbour);
        EXPECT_TRUE(isRefused(read(picked))) << id << ": another one is chosen";
        EXPECT_EQ(read(neighbour), "true 7x5\"]") << id;
        g_signal_emit_by_name(button(id, "Restore the default"), "clicked");
        pump();
        EXPECT_FALSE(stored().get(id));
        EXPECT_TRUE(isRefused(read(neighbour))) << id << ": none is chosen";
    }

    // A path which the script wrote is none of the user, also when the bar shows it
    stored().set("which", "\"" + picked.string() + "\"");
    call("setIt");
    EXPECT_TRUE(isRefused(read(picked)));
    pickInBar("own", picked);
    EXPECT_EQ(read(picked), "true 7x5\"]") << "the same path, but from the user";
    stored().set("which", "\"" + neighbour.string() + "\"");
    call("setIt");
    EXPECT_TRUE(isRefused(read(picked))) << "the script wrote another one";
}

TEST_F(LuaPickedFile, notAPathOfTheScript) {
    startWith(FIELD);
    const std::string neighbour = (folder / "neighbour.png").string();
    EXPECT_TRUE(isRefused(read(neighbour)));
    call("setIt");
    EXPECT_EQ(stored().get("picture"), "\"" + neighbour + "\"");
    EXPECT_TRUE(isRefused(read(neighbour)));

    // The user sees it and closes the preferences: that is no choice
    control->showPluginSettings("calltest", gtkWindow(), nullptr);
    pump();
    gtk_window_close(preferences());
    pump();
    EXPECT_TRUE(isRefused(read(neighbour)));

    // Now it is one
    pickInPreferences(neighbour);
    EXPECT_EQ(read(neighbour), "true 7x5\"]");
}

TEST_F(LuaPickedFile, notAfterTheSettingChanged) {
    startWith(FIELD);
    const fs::path picked = folder / "picked.png";
    pickInPreferences(picked);
    EXPECT_EQ(read(picked), "true 7x5\"]");
    stored().set("which", "\"" + (folder / "neighbour.png").string() + "\"");
    call("setIt");
    EXPECT_TRUE(isRefused(read(picked)));
    stored().set("which", "\"" + picked.string() + "\"");
    call("setIt");
    EXPECT_TRUE(isRefused(read(picked))) << "the same path again, but from the script";

    pickInPreferences(picked);
    EXPECT_EQ(read(picked), "true 7x5\"]");
    pickInPreferences(folder / "neighbour.png");
    EXPECT_TRUE(isRefused(read(picked)));
    EXPECT_EQ(read(folder / "neighbour.png"), "true 7x5\"]");
}

TEST_F(LuaPickedFile, notWithoutItsField) {
    startWith(FIELD);
    const fs::path picked = folder / "picked.png";
    pickInPreferences(picked);
    ASSERT_TRUE(const_cast<Plugin*>(plugins().find("calltest"))->getFieldGroups().size() == 1);
    const_cast<Plugin*>(plugins().find("calltest"))->removeFields(1);
    EXPECT_TRUE(isRefused(read(picked)));
}

TEST_F(LuaPickedFile, notAnotherFileInItsPlace) {
    startWith(FIELD);
    const fs::path link = folder / "link.png";
    pickInPreferences(link);
    EXPECT_EQ(read(link), "true 7x5\"]");
    EXPECT_TRUE(isRefused(read(folder / "picked.png"))) << "the user pointed at the link";
    fs::remove(link);
    fs::create_symlink("secret.png", link);
    EXPECT_TRUE(isRefused(read(link)));

    // A file which became a link
    const fs::path picked = folder / "picked.png";
    pickInPreferences(picked);
    fs::remove(picked);
    fs::create_symlink("secret.png", picked);
    EXPECT_TRUE(isRefused(read(picked)));

    // The file itself may change: the user goes on painting it
    fs::remove(picked);
    fs::copy_file(folder / "secret.png", picked);
    EXPECT_EQ(read(picked), "true 7x5\"]");
    fs::remove(picked);
    EXPECT_NE(read(picked).rfind("true", 0), 0U);
}

#ifndef _WIN32
TEST_F(LuaPickedFile, aLinkToAFileWhoseNameIsNoText) {
    startWith(FIELD);
    // Neither can stand in the settings file as it is: the first is no UTF-8, the second is not allowed in XML
    for (const std::string odd: {"odd\xff.png", "odd\xef\xbf\xbf.png"}) {
        SCOPED_TRACE(odd);
        fs::copy_file(folder / "picked.png", folder / odd);
        const fs::path link = folder / ("to" + std::to_string(odd.size()) + ".png");
        fs::create_symlink(odd, link);
        pickInPreferences(link);
        EXPECT_EQ(read(link), "true 7x5\"]");
    }
}
#endif

TEST_F(LuaPickedFile, notAFileWhichIsNoPicture) {
    startWith(FIELD);
    pickInPreferences(folder / "words.png");
    const std::string answer = read(folder / "words.png");
    EXPECT_EQ(answer.rfind("false", 0), 0U);
    EXPECT_EQ(answer.find("secret words"), std::string::npos);
}

TEST_F(LuaPickedFile, notAPlaceForSavingAndNoFolder) {
    startWith(std::string("mode = 'save'") + FIELD);
    pickInPreferences(folder / "new.png");
    EXPECT_EQ(stored().get("picture"), "\"" + (folder / "new.png").string() + "\"");
    fs::copy_file(folder / "secret.png", folder / "new.png");
    EXPECT_TRUE(isRefused(read(folder / "new.png")));
}

TEST_F(LuaPickedFile, notOutOfAFolder) {
    startWith(std::string("mode = 'folder'") + FIELD);
    stored().set("picture", "\"" + folder.string() + "\"");
    stored().notePicked("picture", folder);  // The program never does this for a folder
    EXPECT_TRUE(isRefused(read(folder / "picked.png")));
    EXPECT_TRUE(isRefused(read(folder)));
}

TEST_F(LuaPickedFile, theOneOfADialogUntilThePluginIsUnloaded) {
    startWith(FIELD);
    const fs::path picked = folder / "picked.png";
    stored().set("which", "\"" + (folder / "neighbour.png").string() + "\"");
    call("open");
    DialogDriver().ok();
    pump();
    EXPECT_TRUE(isRefused(read(folder / "neighbour.png"))) << "it was there already, nobody picked it";

    call("open");
    {
        const DialogDriver dialog;
        pick(dialog, "Picture", picked);
        dialog.close();
    }
    EXPECT_TRUE(isRefused(read(picked))) << "cancelled";

    call("open");
    {
        const DialogDriver dialog;
        pick(dialog, "Picture", picked);
        dialog.ok();
    }
    EXPECT_TRUE(xoj::test::waitFor([&]() { return said().find("got " + picked.string()) != std::string::npos; }));
    EXPECT_EQ(read(picked), "true 7x5\"]");
    EXPECT_TRUE(isRefused(read(folder / "neighbour.png")));
    plugins().setOn("calltest", false);
    plugins().setOn("calltest", true);
    EXPECT_TRUE(isRefused(read(picked)));
}

}  // namespace

#endif
