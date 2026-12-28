/*
 * Xournal++
 *
 * The shipped plugin DrawingTools: a stamp, a ruler and an arrow with a sticky note
 *
 * @license GNU GPLv2 or later
 */

#include <memory>

#include <config-test.h>

#include "control/toolstyle/ToolController.h"

#include "LuaApiFixture.h"
#include "WaitFor.h"

#ifdef ENABLE_PLUGINS

namespace {

class LuaDrawingToolsGtk: public LuaApiTest {
protected:
    void SetUp() override {
        if (!gtk_init_check() || gdk_display_get_default() == nullptr) {
            GTEST_SKIP() << "Requires a GTK display";
        }
        LuaApiTest::SetUp();
    }
    void TearDown() override {
        if (control) {
            LuaApiTest::TearDown();
        }
    }
};

TEST_F(LuaDrawingToolsGtk, eachToolMakesOneUndoStepOrNone) {
    Plugin plugin(control.get(), "DrawingTools", fs::path(PROJECT_SOURCE_DIR) / "plugins" / "DrawingTools");
    plugin.setEnabled(true);
    plugin.loadScript();
    ASSERT_TRUE(plugin.isValid()) << plugin.getLoadProblem();

    struct Row {
        const char* tool;
        size_t elements;
    };
    for (const Row& row: {Row{"DrawingTools.stamp", 1}, Row{"DrawingTools.ruler", 0}, Row{"DrawingTools.note", 3}}) {
        SCOPED_TRACE(row.tool);
        ASSERT_TRUE(control->getToolController().selectTool(row.tool));
        pump();
        view->onButtonPressEvent(pos(100, 100));
        view->onMotionNotifyEvent(pos(200, 160));
        view->onButtonReleaseEvent(pos(200, 160));
        pump();
        EXPECT_EQ(elementCount(), row.elements);
        EXPECT_EQ(canUndo(), row.elements > 0);
        if (row.elements > 0) {
            undo();
        }
        EXPECT_EQ(elementCount(), 0U);
        EXPECT_FALSE(canUndo());
    }
}

}  // namespace

#endif
