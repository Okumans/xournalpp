/*
 * Xournal++
 *
 * A tool has one name, the one of its ToolSpec, wherever the user interface names it
 *
 * @license GNU GPLv2 or later
 */

#include <algorithm>
#include <functional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include <adwaita.h>
#include <gtest/gtest.h>

#include "../control/ToolFixture.h"
#include "control/ToolEnums.h"
#include "control/ToolHandler.h"
#include "control/canvastool/CanvasTool.h"
#include "control/canvastool/CanvasToolRegistry.h"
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

/// The preferences of one button, as its settings have it
class ButtonRows {
public:
    ButtonRows(GladeSearchpath& paths, Control& control):
            group(adw_preferences_group_new(), xoj::util::refsink),
            gui(&paths, group.get(), control.getSettings(), control.getToolHandler()->getToolRegistry(),
                BUTTON_STYLUS_ONE, false, "Stylus") {
        expander = find(group.get(), [](GtkWidget* w) { return ADW_IS_EXPANDER_ROW(w) != 0; });
    }
    std::string chosen() { return adw_expander_row_get_subtitle(ADW_EXPANDER_ROW(expander)); }

    /// Every entry of the list of tools, chosen one after the other: its text and its icon
    std::vector<std::pair<std::string, std::string>> entries() {
        GtkWidget* tools = find(group.get(), [](GtkWidget* w) {
            return ADW_IS_COMBO_ROW(w) && g_strcmp0(adw_preferences_row_get_title(ADW_PREFERENCES_ROW(w)), "Tool") == 0;
        });
        std::vector<std::pair<std::string, std::string>> out;
        if (!tools) {
            return out;
        }
        const guint count = g_list_model_get_n_items(adw_combo_row_get_model(ADW_COMBO_ROW(tools)));
        for (guint i = 0; i < count; ++i) {
            adw_combo_row_set_selected(ADW_COMBO_ROW(tools), i);
            // The icon of the chosen tool, in front of the button's row
            GtkWidget* image = find(expander, [](GtkWidget* w) {
                return GTK_IS_IMAGE(w) && g_strcmp0(gtk_buildable_get_buildable_id(GTK_BUILDABLE(w)), "imgTool") == 0;
            });
            const char* icon = image ? gtk_image_get_icon_name(GTK_IMAGE(image)) : nullptr;
            out.emplace_back(chosen(), icon ? icon : "");
        }
        return out;
    }

private:
    static GtkWidget* find(GtkWidget* root, const std::function<bool(GtkWidget*)>& matches) {
        if (matches(root)) {
            return root;
        }
        for (GtkWidget* c = gtk_widget_get_first_child(root); c; c = gtk_widget_get_next_sibling(c)) {
            if (GtkWidget* found = find(c, matches)) {
                return found;
            }
        }
        return nullptr;
    }

    xoj::util::GObjectSPtr<GtkWidget> group;
    ButtonConfigGui gui;
    GtkWidget* expander = nullptr;
};

TEST_F(ToolNamesGtkTest, thePreferencesOfAButton) {
    for (int i = TOOL_PEN; i < TOOL_END_ENTRY; ++i) {
        const auto type = static_cast<ToolType>(i);
        control->getSettings()->getButtonConfig(BUTTON_STYLUS_ONE)->setTool(xoj::tool::builtinToolId(type), "");
        ButtonRows rows(paths, *control);
        EXPECT_EQ(rows.chosen(), nameOf(type)) << xoj::tool::builtinToolId(type);
    }
}

TEST_F(ToolNamesGtkTest, thePreferencesOfAButtonListTheToolsWhichCanBeOnOne) {
    ButtonRows rows(paths, *control);
    const std::vector<ToolType> expected{TOOL_PEN,
                                         TOOL_ERASER,
                                         TOOL_HIGHLIGHTER,
                                         TOOL_TEXT,
                                         TOOL_LATEX,
                                         TOOL_LINK,
                                         TOOL_SHAPE,
                                         TOOL_IMAGE,
                                         TOOL_LASER_POINTER_PEN,
                                         TOOL_LASER_POINTER_HIGHLIGHTER,
                                         TOOL_VERTICAL_SPACE,
                                         TOOL_SELECT_REGION,
                                         TOOL_SELECT_RECT,
                                         TOOL_SELECT_MULTILAYER_REGION,
                                         TOOL_SELECT_MULTILAYER_RECT,
                                         TOOL_SELECT_OBJECT,
                                         TOOL_PLAY_OBJECT,
                                         TOOL_HAND,
                                         TOOL_SELECT_PDF_TEXT_LINEAR,
                                         TOOL_SELECT_PDF_TEXT_RECT,
                                         TOOL_SMART_SELECT};
    const auto entries = rows.entries();
    ASSERT_EQ(entries.size(), expected.size() + 1);
    EXPECT_EQ(entries[0].first, "Tool - don't change");
    for (size_t i = 0; i < expected.size(); ++i) {
        EXPECT_EQ(entries[i + 1].first, nameOf(expected[i]));
        EXPECT_NE(entries[i + 1].second, "") << nameOf(expected[i]);
    }
}

class NotOnAButton: public xoj::canvastool::CanvasTool {
public:
    NotOnAButton(const char* id, bool offered): CanvasTool(id, spec_(offered)), offered(offered) {}
    xoj::canvastool::ToolPresentation presentation() const override {
        xoj::canvastool::ToolPresentation shown;
        if (!offered) {
            shown.buttonPlace = std::nullopt;
        }
        return shown;
    }

private:
    static xoj::tool::ToolSpec spec_(bool offered) {
        xoj::tool::ToolSpec spec;
        spec.displayName = offered ? "Offered" : "Kept away";
        return spec;
    }
    bool offered;
};

TEST_F(ToolNamesGtkTest, anAddedToolSaysWhetherItCanBeOnAButton) {
    auto& registry = control->getToolHandler()->getToolRegistry();
    auto yes = registry.add(std::make_unique<NotOnAButton>("test.yes", true));
    auto no = registry.add(std::make_unique<NotOnAButton>("test.no", false));
    ASSERT_TRUE(yes && no);
    auto names = [](const auto& entries) {
        std::set<std::string> out;
        for (const auto& [name, icon]: entries) {
            out.insert(name);
        }
        return out;
    };
    {
        ButtonRows rows(paths, *control);
        const auto entries = rows.entries();
        EXPECT_EQ(entries.back().first, "Offered") << "after the application's own";
        EXPECT_FALSE(names(entries).count("Kept away"));
    }
    // A button which is set to it all the same still says which tool that is
    control->getSettings()->getButtonConfig(BUTTON_STYLUS_ONE)->setTool("test.no", "Kept away");
    ButtonRows rows(paths, *control);
    EXPECT_EQ(rows.chosen(), "Kept away");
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
