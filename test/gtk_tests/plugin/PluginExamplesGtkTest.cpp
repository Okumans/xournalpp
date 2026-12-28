/*
 * Xournal++
 *
 * The example plugins of test/files/plugins, which use xoj.events, xoj.commands, xoj.process and xoj.toast together
 *
 * @license GNU GPLv2 or later
 */

#include <fstream>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "control/commands/CommandRegistry.h"
#include "control/files/DocumentSaver.h"
#include "model/Point.h"
#include "model/Stroke.h"
#include "plugin/Plugin.h"
#include "undo/ElementSteps.h"

#include "InstalledPluginFixture.h"
#include "LuaApiFixture.h"
#include "TempDir.h"
#include "ToastTexts.h"
#include "WaitFor.h"

#ifdef ENABLE_PLUGINS

namespace {

using xoj::test::toastTexts;
using xoj::test::waitFor;

class PluginExamplesTest: public ::testing::Test, public ToolFixture {
protected:
    void SetUp() override {
        ToolFixture::setUp();
        destroyMessageDialogs();
        pump();
    }
    void TearDown() override {
        plugin.reset();
        destroyMessageDialogs();
        ToolFixture::tearDown();
    }

    void load(const std::u8string& name) {
        const fs::path folder = GET_TESTFILE(u8"plugins/" + name);
        plugin = std::make_unique<Plugin>(control.get(), "example", folder);
        plugin->loadScript();
        ASSERT_TRUE(plugin->isValid()) << plugin->getLoadProblem();
    }

    std::unique_ptr<Plugin> plugin;
};

TEST_F(PluginExamplesTest, theWordCounterFollowsTheText) {
    load(u8"WordCounter");
    auto label = [&] { return control->getCommands().find("example.count")->spec.label; };
    EXPECT_EQ(label(), "0 words");

    const std::string script = "function add(t) app.addTexts{texts = {{text = t, x = 10, y = 10}}} end";
    TestPlugin other(control.get(), script + "\nfunction one() add('one') end\nfunction two() add('two three') end");
    other.call("one");
    EXPECT_TRUE(waitFor([&] { return label() == "1 word"; })) << label();
    other.call("two");
    EXPECT_TRUE(waitFor([&] { return label() == "3 words"; })) << label();
    EXPECT_TRUE(messageDialogs().empty());

    control->getCommands().run("example.count");
    pump();
    EXPECT_EQ(toastTexts(window->getToastOverlay()), std::vector<std::string>{"3 words"});
}

class GitAutosaveTest: public PluginExamplesTest {
protected:
    void SetUp() override {
#ifdef _WIN32
        GTEST_SKIP() << "needs git and sh";
#endif
        if (char* git = g_find_program_in_path("git"); !git) {
            GTEST_SKIP() << "needs git";
        } else {
            g_free(git);
        }
        // git reads nothing of the user's, and writes nothing there
        saved = {{"HOME", {}}, {"GIT_CONFIG_NOSYSTEM", {}}, {"XDG_CONFIG_HOME", {}}};
        for (auto& [name, value]: saved) {
            if (const char* v = g_getenv(name)) {
                value = v;
            }
        }
        fs::create_directories(home / "config");
        g_setenv("HOME", Util::toGFilename(home.path()).c_str(), true);
        g_setenv("XDG_CONFIG_HOME", Util::toGFilename(home.path() / "config").c_str(), true);
        g_setenv("GIT_CONFIG_NOSYSTEM", "1", true);
        std::ofstream(home / ".gitconfig") << "[user]\n\tname = Test\n\temail = test@example.invalid\n";
        git({"init", "--quiet"});

        PluginExamplesTest::SetUp();
        edit([&] { control->getDocument()->setFilepath(repository.path() / "notes.xopp"); });
        load(u8"GitAutosave");
    }
    void TearDown() override {
        if (control) {
            PluginExamplesTest::TearDown();
        }
        for (const auto& [name, value]: saved) {
            if (value) {
                g_setenv(name, value->c_str(), true);
            } else {
                g_unsetenv(name);
            }
        }
    }

    std::string git(std::vector<const char*> arguments) {
        std::vector<char*> argv{const_cast<char*>("git")};
        for (const char* a: arguments) {
            argv.push_back(const_cast<char*>(a));
        }
        argv.push_back(nullptr);
        char* out = nullptr;
        const bool ran = g_spawn_sync(Util::toGFilename(repository.path()).c_str(), argv.data(), nullptr,
                                      static_cast<GSpawnFlags>(G_SPAWN_SEARCH_PATH | G_SPAWN_STDERR_TO_DEV_NULL),
                                      nullptr, nullptr, &out, nullptr, nullptr, nullptr);
        EXPECT_TRUE(ran);
        std::string result = out ? out : "";
        g_free(out);
        return result;
    }

    void save() {
        const double y = 100.0 + static_cast<double>(++strokes) * 20.0;
        auto stroke = std::make_unique<Stroke>();
        stroke->addPoint(Point(60, y));
        stroke->addPoint(Point(200, y));
        xoj::undo::insertAsStep(*control->getDocument(), *control->getUndoRedoHandler(), page,
                                *page->getSelectedLayer(), std::move(stroke));
        std::optional<bool> saved;
        control->getDocumentSaver().save([&](bool ok) { saved = ok; });
        ASSERT_TRUE(waitFor([&] { return saved.has_value(); }, 10));
        ASSERT_TRUE(*saved);
    }

    xoj::test::TempDir home;
    xoj::test::TempDir repository;
    std::vector<std::pair<const char*, std::optional<std::string>>> saved;
    int strokes = 0;
};

TEST_F(GitAutosaveTest, eachSaveIsACommit) {
    save();
    EXPECT_TRUE(waitFor([&] { return git({"log", "--format=%s"}) == "Save notes.xopp\n"; }, 10));
    save();
    EXPECT_TRUE(waitFor([&] { return git({"log", "--format=%s"}) == "Save notes.xopp\nSave notes.xopp\n"; }, 10));
    EXPECT_TRUE(toastTexts(window->getToastOverlay()).empty());
    EXPECT_TRUE(messageDialogs().empty());
}

TEST_F(GitAutosaveTest, aFailingCommitIsToldWithAToast) {
    const fs::path hook = repository.path() / ".git" / "hooks" / "pre-commit";
    fs::create_directories(hook.parent_path());
    std::ofstream(hook) << "#!/bin/sh\necho not today >&2\nexit 1\n";
    fs::permissions(hook, fs::perms::owner_all);
    save();
    EXPECT_TRUE(waitFor(
            [&] {
                return toastTexts(window->getToastOverlay()) ==
                       std::vector<std::string>{"git commit failed: not today"};
            },
            10));
    EXPECT_TRUE(messageDialogs().empty());
}

}  // namespace

#endif
