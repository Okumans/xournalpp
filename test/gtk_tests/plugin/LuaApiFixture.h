/*
 * Xournal++
 *
 * Runs a plugin script, given as a string, against a real Control and window
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstdlib>
#include <fstream>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

#include "../control/ToolFixture.h"
#include "control/Control.h"
#include "plugin/Plugin.h"
#include "undo/UndoRedoHandler.h"

#ifdef ENABLE_PLUGINS

/**
 * A plugin in a temporary folder. The script can call report(a, b, ...), which adds a line to what output() returns.
 */
class TestPlugin {
public:
    TestPlugin(Control* control, const std::string& script, const std::string& ini = "") {
        char* tmp = g_dir_make_tmp("xoj-lua-api-XXXXXX", nullptr);
        dir = tmp;
        g_free(tmp);
        result = dir / "report.txt";

        std::ofstream(dir / "plugin.ini") << "[default]\nenabled=true\n\n[plugin]\nmainfile=main.lua\n" << ini;
        std::ofstream(dir / "main.lua") << "local resultFile = [==[" << result.string() << "]==]\n"
                                        << "function report(...)\n"
                                        << "  local parts = {}\n"
                                        << "  for i = 1, select('#', ...) do\n"
                                        << "    parts[i] = tostring((select(i, ...)))\n"
                                        << "  end\n"
                                        << "  local f = assert(io.open(resultFile, 'a'))\n"
                                        << "  f:write(table.concat(parts, ' '), '\\n')\n"
                                        << "  f:close()\n"
                                        << "end\n"
                                        << script << "\n";

        plugin = std::make_unique<Plugin>(control, "test", dir);
        plugin->loadScript();
    }
    ~TestPlugin() {
        plugin.reset();
        std::error_code ec;
        fs::remove_all(dir, ec);
    }

    bool call(const char* function) { return plugin->call(function); }
    bool valid() const { return plugin->isValid(); }
    std::string loadProblem() const { return plugin->getLoadProblem(); }
    bool unload() { return plugin->unload(); }
    void initUi() { plugin->registerToolbar(); }
    Plugin& get() const { return *plugin; }

    /// The reported lines, in order
    std::vector<std::string> output() const {
        std::vector<std::string> lines;
        std::ifstream in(result);
        for (std::string line; std::getline(in, line);) {
            lines.push_back(line);
        }
        return lines;
    }

    fs::path dir;

private:
    fs::path result;
    std::unique_ptr<Plugin> plugin;
};

/// ToolFixture's window with a one page PDF document
class LuaApiTest: public ::testing::Test, public ToolFixture {
protected:
    void SetUp() override { ToolFixture::setUp(); }
    void TearDown() override {
        plugins.clear();
        ToolFixture::tearDown();
    }

    TestPlugin& load(const std::string& script, const std::string& ini = "") {
        plugins.push_back(std::make_unique<TestPlugin>(control.get(), script, ini));
        return *plugins.back();
    }

    /// Runs the statements and returns what they reported
    std::vector<std::string> run(const std::string& body) {
        TestPlugin& p = load("function run()\n" + body + "\nend");
        EXPECT_TRUE(p.call("run"));
        pump();
        return p.output();
    }

    bool changed() const { return control->getUndoRedoHandler()->isChanged(); }
    bool canUndo() const { return control->getUndoRedoHandler()->canUndo(); }
    void undo() {
        control->getUndoRedoHandler()->undo();
        pump();
    }

    std::vector<std::unique_ptr<TestPlugin>> plugins;
};

#endif
