/*
 * Xournal++
 *
 * The time budget of a script does not count the time in which C++ applies an edit
 *
 * @license GNU GPLv2 or later
 */

#include <chrono>
#include <thread>

#include <gtest/gtest.h>

#include "undo/UndoRedoHandler.h"
#include "util/Registration.h"

#include "LuaApiFixture.h"

#ifdef ENABLE_PLUGINS

namespace {

/// Every edit with an undo step takes this long to apply, after the function of the script has returned
class LuaScriptClockTest: public LuaApiTest {
protected:
    void SetUp() override {
        LuaApiTest::SetUp();
        slow = control->getUndoRedoHandler()->addPostActionListener(
                [](const std::vector<PageRef>&) { std::this_thread::sleep_for(std::chrono::milliseconds(150)); });
    }
    void TearDown() override {
        slow.reset();
        LuaApiTest::TearDown();
    }
    xoj::util::Registration slow;
};

TEST_F(LuaScriptClockTest, anEditWhichTakesLongToApplyIsNoTimeOfTheScript) {
    const size_t before = elementCount();
    TestPlugin& plugin = load(R"LUA(
function run()
  -- the hook has seen the script before the edit
  local n = 0
  for i = 1, 100000 do n = n + 1 end
  report(xoj.document.edit('Add', function()
    xoj.document.currentPage():layer(1):insert{ kind = 'text', text = 'x', x = 1, y = 1 }
  end))
  for i = 1, 100000 do n = n + 1 end
  report('done')
end
)LUA",
                              "timeLimit=0.05\n");
    EXPECT_TRUE(plugin.call("run"));
    EXPECT_EQ(plugin.output(), (std::vector<std::string>{"true", "done"}));
    EXPECT_EQ(elementCount(), before + 1);
}

TEST_F(LuaScriptClockTest, aLoopOfEditsIsStoppedAllTheSame) {
    // 15 seconds of applying. An endless loop would freeze the program for good
    TestPlugin& plugin = load(R"LUA(
function run()
  for i = 1, 100 do
    xoj.document.edit('Add', function()
      xoj.document.currentPage():layer(1):insert{ kind = 'text', text = 'x', x = 1, y = 1 }
    end)
  end
  report('done')
end
)LUA",
                              "timeLimit=0.05\n");
    const auto start = std::chrono::steady_clock::now();
    EXPECT_FALSE(plugin.call("run"));
    EXPECT_LT(std::chrono::steady_clock::now() - start, std::chrono::seconds(8));
    EXPECT_EQ(plugin.output(), std::vector<std::string>{});
}

}  // namespace

#endif
