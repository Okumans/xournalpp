/*
 * Xournal++
 *
 * A tool has one name, the one of its ToolSpec, wherever the user interface names it
 *
 * @license GNU GPLv2 or later
 */

#include <algorithm>
#include <set>
#include <string>
#include <utility>

#include <adwaita.h>
#include <gtest/gtest.h>

#include "../control/ToolFixture.h"
#include "control/ToolEnums.h"
#include "control/ToolHandler.h"
#include "control/settings/ButtonConfig.h"
#include "gui/dialog/ButtonConfigGui.h"
#include "gui/inputdevices/BareKeyShortcuts.h"
#include "gui/menus/MenuIndex.h"
#include "gui/toolbarMenubar/AbstractToolItem.h"
#include "gui/toolbarMenubar/ToolMenuHandler.h"
#include "util/i18n.h"

namespace {

std::string nameOf(ToolType type) { return _(xoj::tool::getToolSpec(type).displayName); }

class ToolNamesGtkTest: public ::testing::Test, public ToolFixture {
protected:
    void SetUp() override {
        if (!gtk_init_check() || gdk_display_get_default() == nullptr) {
            GTEST_SKIP() << "Requires a GTK display";
        }
        setUp();
    }
    void TearDown() override {
        if (control) {
            tearDown();
        }
    }

    const AbstractToolItem* toolbarItem(const std::string& id) {
        for (const auto& item: window->getToolMenuHandler()->getToolItems()) {
            if (item->getId() == id) {
                return item.get();
            }
        }
        return nullptr;
    }
};

/// The texts of every label in the widget, popovers included
void collectLabels(GtkWidget* widget, std::set<std::string>& out) {
    if (GTK_IS_LABEL(widget)) {
        out.emplace(gtk_label_get_text(GTK_LABEL(widget)));
    }
    for (GtkWidget* c = gtk_widget_get_first_child(widget); c; c = gtk_widget_get_next_sibling(c)) {
        collectLabels(c, out);
    }
}

TEST_F(ToolNamesGtkTest, theMenuBar) {
    size_t seen = 0;
    for (const auto& command: xoj::menu::collectMenuCommands(window->getMenuModel())) {
        if (command.action == "win.select-tool" && command.target) {
            const auto type = static_cast<ToolType>(g_variant_get_uint64(command.target.get()));
            EXPECT_EQ(command.label, nameOf(type));
            ++seen;
        }
    }
    EXPECT_GE(seen, 19U);
}

TEST_F(ToolNamesGtkTest, theToolbarItems) {
    const std::pair<const char*, ToolType> items[] = {
            {"PEN", TOOL_PEN},
            {"ERASER", TOOL_ERASER},
            {"HIGHLIGHTER", TOOL_HIGHLIGHTER},
            {"TEXT", TOOL_TEXT},
            {"LINK", TOOL_LINK},
            {"MATH_TEX", TOOL_LATEX},
            {"IMAGE", TOOL_IMAGE},
            {"SELECT_PDF_TEXT_LINEAR", TOOL_SELECT_PDF_TEXT_LINEAR},
            {"SELECT_PDF_TEXT_RECT", TOOL_SELECT_PDF_TEXT_RECT},
            {"SMART_SELECT", TOOL_SMART_SELECT},
            {"SELECT_REGION", TOOL_SELECT_REGION},
            {"SELECT_RECTANGLE", TOOL_SELECT_RECT},
            {"SELECT_MULTILAYER_REGION", TOOL_SELECT_MULTILAYER_REGION},
            {"SELECT_MULTILAYER_RECTANGLE", TOOL_SELECT_MULTILAYER_RECT},
            {"SELECT_OBJECT", TOOL_SELECT_OBJECT},
            {"VERTICAL_SPACE", TOOL_VERTICAL_SPACE},
            {"PLAY_OBJECT", TOOL_PLAY_OBJECT},
            {"HAND", TOOL_HAND},
    };
    for (const auto& [id, type]: items) {
        const auto* item = toolbarItem(id);
        ASSERT_NE(item, nullptr) << id;
        EXPECT_EQ(item->getToolDisplayName(), nameOf(type)) << id;
    }
    const auto* laser = toolbarItem("LASER_POINTER");
    ASSERT_NE(laser, nullptr);
    EXPECT_EQ(laser->getToolDisplayName(), nameOf(TOOL_LASER_POINTER_PEN));
}

TEST_F(ToolNamesGtkTest, theToolbarDropDowns) {
    const std::pair<const char*, std::vector<ToolType>> combos[] = {
            {"SELECT",
             {TOOL_SMART_SELECT, TOOL_SELECT_RECT, TOOL_SELECT_REGION, TOOL_SELECT_MULTILAYER_RECT,
              TOOL_SELECT_MULTILAYER_REGION, TOOL_SELECT_OBJECT}},
            {"PDF_TOOL", {TOOL_SELECT_PDF_TEXT_LINEAR, TOOL_SELECT_PDF_TEXT_RECT}},
            {"LASER_POINTER", {TOOL_LASER_POINTER_PEN, TOOL_LASER_POINTER_HIGHLIGHTER}},
    };
    for (const auto& [id, types]: combos) {
        // getToolItems() is const; creating a widget is not
        auto* item = const_cast<AbstractToolItem*>(toolbarItem(id));
        ASSERT_NE(item, nullptr) << id;
        auto widget = item->createItem(true);
        std::set<std::string> labels;
        collectLabels(widget.get(), labels);
        for (ToolType type: types) {
            EXPECT_TRUE(labels.count(nameOf(type))) << id << ": " << nameOf(type);
        }
    }
}

TEST_F(ToolNamesGtkTest, thePreferencesOfAButton) {
    size_t offered = 0;
    for (int i = TOOL_PEN; i < TOOL_END_ENTRY; ++i) {
        const auto type = static_cast<ToolType>(i);
        auto* config = control->getSettings()->getButtonConfig(BUTTON_STYLUS_ONE);
        config->setTool(xoj::tool::builtinToolId(type), "");
        xoj::util::GObjectSPtr<GtkWidget> group(adw_preferences_group_new(), xoj::util::refsink);
        ButtonConfigGui gui(&paths, group.get(), control->getSettings(), control->getToolHandler()->getToolRegistry(),
                            BUTTON_STYLUS_ONE, false, "Stylus");
        auto find = [](GtkWidget* root, auto&& self) -> GtkWidget* {
            if (ADW_IS_EXPANDER_ROW(root)) {
                return root;
            }
            for (GtkWidget* c = gtk_widget_get_first_child(root); c; c = gtk_widget_get_next_sibling(c)) {
                if (GtkWidget* found = self(c, self)) {
                    return found;
                }
            }
            return nullptr;
        };
        GtkWidget* row = find(group.get(), find);
        ASSERT_NE(row, nullptr);
        const std::string shown = adw_expander_row_get_subtitle(ADW_EXPANDER_ROW(row));
        // The dialog does not offer every tool; it shows the id of one it has no row for
        if (shown.rfind("xournalpp.", 0) != 0) {
            EXPECT_EQ(shown.substr(0, nameOf(type).size()), nameOf(type)) << xoj::tool::builtinToolId(type);
            ++offered;
        }
    }
    EXPECT_GE(offered, 17U);
}

TEST_F(ToolNamesGtkTest, theShortcutSheet) {
    size_t seen = 0;
    for (const auto& binding: xoj::keys::bareKeyBindings()) {
        if (std::string(binding.action) == "win.select-tool" && binding.target >= 0) {
            const std::string name = nameOf(static_cast<ToolType>(binding.target));
            // A row may say more about its key, after the name
            EXPECT_EQ(std::string(binding.description).substr(0, name.size()), name) << binding.keyLabel;
            ++seen;
        }
    }
    EXPECT_GE(seen, 10U);
}

}  // namespace
