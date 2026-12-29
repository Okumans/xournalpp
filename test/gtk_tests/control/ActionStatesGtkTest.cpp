/*
 * Xournal++
 *
 * GTK tests: a command is enabled exactly when it works, and its state says what is on screen
 *
 * @license GNU GPLv2 or later
 */

#include <functional>
#include <map>
#include <string>

#include "control/PageBackgroundChangeController.h"
#include "control/ToolHandler.h"  // for ToolHandler
#include "control/actions/ActionDatabase.h"
#include "control/layer/LayerController.h"
#include "util/safe_casts.h"

#include "ToolFixture.h"
#include "WaitFor.h"

namespace {
using xoj::test::waitFor;

class ActionStatesGtkTest: public ::testing::Test, public ToolFixture {
protected:
    void SetUp() override {
        if (!gtk_init_check() || gdk_display_get_default() == nullptr) {
            GTEST_SKIP() << "Requires a GTK display";
        }
        setUp();
    }
    void TearDown() override {
        if (!IsSkipped()) {
            tearDown();
        }
    }

    ActionDatabase* db() const { return control->getActionDatabase(); }
    bool enabled(Action a) const { return db()->isActionEnabled(a); }

    std::map<std::string, bool> allEnabled() const {
        std::map<std::string, bool> result;
        for (size_t i = 0; i < xoj::to_underlying(Action::ENUMERATOR_COUNT); ++i) {
            const auto a = static_cast<Action>(i);
            result[Action_toString(a)] = enabled(a);
        }
        return result;
    }

    static void runFor(int milliseconds) {
        const gint64 end = g_get_monotonic_time() + milliseconds * 1000;
        while (g_get_monotonic_time() < end) {
            g_main_context_iteration(nullptr, false);
        }
    }

    static GtkWidget* findWidget(GtkWidget* root, const std::function<bool(GtkWidget*)>& match) {
        if (match(root)) {
            return root;
        }
        for (GtkWidget* c = gtk_widget_get_first_child(root); c; c = gtk_widget_get_next_sibling(c)) {
            if (GtkWidget* found = findWidget(c, match)) {
                return found;
            }
        }
        return nullptr;
    }

    static GtkWidget* findById(GtkWidget* root, const std::string& id) {
        return findWidget(root, [&id](GtkWidget* w) {
            const char* own = GTK_IS_BUILDABLE(w) ? gtk_buildable_get_buildable_id(GTK_BUILDABLE(w)) : nullptr;
            return own && id == own;
        });
    }

    /// The other toplevel window which contains a widget with this id
    static std::pair<GtkWidget*, GtkWidget*> findInDialogs(const std::string& id) {
        GListModel* windows = gtk_window_get_toplevels();
        for (guint i = 0; i < g_list_model_get_n_items(windows); ++i) {
            auto* window = GTK_WIDGET(g_list_model_get_item(windows, i));
            g_object_unref(window);
            if (GtkWidget* found = findById(window, id); found && gtk_widget_get_visible(window)) {
                return {window, found};
            }
        }
        return {nullptr, nullptr};
    }
};

TEST_F(ActionStatesGtkTest, BlockingGivesBackWhatWasEnabledBefore) {
    choose(TOOL_HAND);
    control->setViewPresentationMode(true);
    db()->enableAction(Action::NAVIGATE_BACK, true);
    db()->enableAction(Action::AUDIO_STOP_PLAYBACK, true);
    pump();
    const auto before = allEnabled();
    ASSERT_FALSE(enabled(Action::ZOOM_IN));

    control->block("Save");
    for (const auto& [name, on]: allEnabled()) {
        EXPECT_FALSE(on) << name << " while blocked";
    }
    control->unblock("Save");

    for (const auto& [name, on]: allEnabled()) {
        EXPECT_EQ(on, before.at(name)) << name;
    }
    control->setViewPresentationMode(false);
}

TEST_F(ActionStatesGtkTest, ChangesWhileBlockedApplyOnUnblock) {
    ASSERT_TRUE(enabled(Action::SELECT_FONT));
    db()->enableAction(Action::NAVIGATE_BACK, false);
    control->block("Save");

    db()->enableAction(Action::NAVIGATE_BACK, true);
    db()->enableAction(Action::SELECT_FONT, false);
    EXPECT_FALSE(enabled(Action::NAVIGATE_BACK));

    control->unblock("Save");
    EXPECT_TRUE(enabled(Action::NAVIGATE_BACK));
    EXPECT_FALSE(enabled(Action::SELECT_FONT));
}

TEST_F(ActionStatesGtkTest, FirstPageOffsetFromThePreferencesMovesThePages) {
    control->getPageBackgroundChangeController()->insertNewPage(1);
    control->getPageBackgroundChangeController()->insertNewPage(2);
    db()->fireChangeActionState(Action::PAIRED_PAGES_MODE, true);
    db()->fireChangeActionState(Action::PAIRED_PAGES_OFFSET, 1);
    runFor(200);
    const int xBefore = xournal->getViewFor(0)->getPixelPosition().x;

    control->showSettings();
    waitFor([&] { return findInDialogs("spPairsOffset").second != nullptr; });
    auto [dialog, spin] = findInDialogs("spPairsOffset");
    ASSERT_NE(spin, nullptr);
    adw_spin_row_set_value(ADW_SPIN_ROW(spin), 0);
    gtk_window_close(GTK_WINDOW(dialog));
    waitFor([&] {
        return control->getSettings()->getPairsOffset() == 0 && xournal->getViewFor(0)->getPixelPosition().x != xBefore;
    });

    ASSERT_EQ(control->getSettings()->getPairsOffset(), 0);
    EXPECT_NE(xournal->getViewFor(0)->getPixelPosition().x, xBefore);
    GVariant* state = g_action_get_state(G_ACTION(db()->getAction(Action::PAIRED_PAGES_OFFSET).get()));
    EXPECT_EQ(g_variant_get_int32(state), 0);
    g_variant_unref(state);
}

TEST_F(ActionStatesGtkTest, LayerCommandsOnTheBackground) {
    auto* layers = control->getLayerController();
    layers->switchToLay(layers->getCurrentPage(), 0);
    ASSERT_EQ(page->getSelectedLayerId(), 0U);
    EXPECT_FALSE(enabled(Action::LAYER_NEW_BELOW_CURRENT));
    EXPECT_FALSE(enabled(Action::LAYER_COPY));
    EXPECT_TRUE(enabled(Action::LAYER_NEW_ABOVE_CURRENT));

    const auto count = page->getLayerCount();
    layers->addNewLayer(true);
    EXPECT_EQ(page->getLayerCount(), count) << "there is no layer below the background";

    layers->switchToLay(layers->getCurrentPage(), 0);
    layers->addNewLayer(false);
    EXPECT_EQ(page->getLayerCount(), count + 1);
    EXPECT_EQ(page->getSelectedLayerId(), 1U) << "above the background is the bottom layer";

    EXPECT_TRUE(enabled(Action::LAYER_NEW_BELOW_CURRENT));
    EXPECT_TRUE(enabled(Action::LAYER_COPY));
}

TEST_F(ActionStatesGtkTest, FillOpacityWorksForTheShapeTool) {
    for (ToolType type: {TOOL_PEN, TOOL_HIGHLIGHTER, TOOL_SHAPE}) {
        choose(type);
        ASSERT_TRUE(enabled(Action::TOOL_FILL_OPACITY)) << type;
        db()->fireActivateAction(Action::TOOL_FILL_OPACITY);
        waitFor([&] { return findInDialogs("scaleAlpha").second != nullptr; });
        auto [dialog, scale] = findInDialogs("scaleAlpha");
        ASSERT_NE(scale, nullptr) << "no dialog for tool " << type;
        gtk_range_set_value(GTK_RANGE(scale), 20);
        g_signal_emit_by_name(findById(dialog, "btOk"), "clicked");
        // Also until the dialog is gone: the next tool looks for its own
        waitFor([&] {
            return control->getToolHandler()->getTool(type).getFillAlpha() == 51 &&
                   findInDialogs("scaleAlpha").second == nullptr;
        });
        EXPECT_EQ(control->getToolHandler()->getTool(type).getFillAlpha(), 51) << type;
    }
    choose(TOOL_ERASER);
    EXPECT_FALSE(enabled(Action::TOOL_FILL_OPACITY));
}

TEST_F(ActionStatesGtkTest, SidebarStateFollowsTheSidebar) {
    control->setShowSidebar(true);
    runFor(100);
    // As Escape or a swipe hides an overlaid sidebar
    window->setSidebarVisible(false);
    runFor(100);
    GVariant* state = g_action_get_state(G_ACTION(db()->getAction(Action::SHOW_SIDEBAR).get()));
    EXPECT_FALSE(g_variant_get_boolean(state));
    g_variant_unref(state);
}

TEST_F(ActionStatesGtkTest, ThePaletteDoesNotFindTheUndoOfACommandByItsName) {
    auto* layers = control->getLayerController();
    layers->addNewLayer(false);
    layers->addNewLayer(false);
    layers->deleteCurrentLayer();
    pump();

    gtk_widget_activate_action(GTK_WIDGET(window->getWindow()), "win.command-palette", nullptr);
    waitFor([&] {
        return findWidget(GTK_WIDGET(window->getWindow()),
                          [](GtkWidget* w) { return GTK_IS_SEARCH_ENTRY(w) && gtk_widget_get_mapped(w); }) != nullptr;
    });
    GtkWidget* popover = findWidget(GTK_WIDGET(window->getWindow()),
                                    [](GtkWidget* w) { return gtk_widget_has_css_class(w, "command-palette"); });
    ASSERT_NE(popover, nullptr);
    GtkWidget* entry = findWidget(popover, [](GtkWidget* w) { return GTK_IS_SEARCH_ENTRY(w); });
    GtkWidget* list = findWidget(popover, [](GtkWidget* w) { return GTK_IS_LIST_BOX(w); });
    ASSERT_NE(entry, nullptr);
    ASSERT_NE(list, nullptr);

    auto selectedLabel = [&](const char* query) -> std::string {
        gtk_editable_set_text(GTK_EDITABLE(entry), query);
        pump();
        GtkListBoxRow* row = gtk_list_box_get_selected_row(GTK_LIST_BOX(list));
        if (!row) {
            return "";
        }
        GtkWidget* label = findWidget(GTK_WIDGET(row), [](GtkWidget* w) { return GTK_IS_LABEL(w); });
        return gtk_label_get_text(GTK_LABEL(label));
    };
    EXPECT_EQ(selectedLabel("delete layer"), "Delete Layer");
    EXPECT_EQ(selectedLabel("undo"), "Undo: Delete layer") << "the label still says what would be undone";
}

}  // namespace
