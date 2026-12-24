/*
 * Xournal++
 *
 * The menu of the toolbar layouts, with an id which would break an action written as one string
 *
 * @license GNU GPLv2 or later
 */

#include <fstream>

#include <gtest/gtest.h>

#include "../control/ToolFixture.h"
#include "gui/menus/MenuIndex.h"
#include "gui/toolbarMenubar/model/ToolbarData.h"
#include "gui/toolbarMenubar/model/ToolbarModel.h"

namespace {

class ToolbarMenuGtkTest: public ::testing::Test, public ToolFixture {
protected:
    void SetUp() override {
        if (!gtk_init_check() || gdk_display_get_default() == nullptr) {
            GTEST_SKIP() << "Requires a GTK display";
        }
        setUp();
    }
    void TearDown() override { tearDown(); }
};

TEST_F(ToolbarMenuGtkTest, aLayoutIdWithAQuoteCanBeChosen) {
    const std::string id = "it's a layout";
    const fs::path file = Util::getConfigFile("toolbar-quote-test.ini");
    std::ofstream(file) << "[" << id << "]\nname=Quoted\ntoolbarTop1=PEN\n";
    ASSERT_TRUE(window->getToolbarModel()->parse(file, false, control->getPalette()));
    fs::remove(file);
    window->updateToolbarMenu();
    pump();

    bool listed = false;
    for (const auto& command: xoj::menu::collectMenuCommands(window->getMenuModel())) {
        if (command.action == "win.select-toolbar" && command.target &&
            id == g_variant_get_string(command.target.get(), nullptr)) {
            listed = true;
            g_action_group_activate_action(G_ACTION_GROUP(window->getWindow()), "select-toolbar", command.target.get());
        }
    }
    ASSERT_TRUE(listed);
    pump();
    ASSERT_NE(window->getSelectedToolbar(), nullptr);
    EXPECT_EQ(window->getSelectedToolbar()->getId(), id);
}

}  // namespace
