/*
 * Xournal++
 *
 * GTK tests of the header stroke width button (SizeOrFontItem): one button, the five sizes in a popover
 *
 * @license GNU GPLv2 or later
 */

#include <memory>  // for unique_ptr
#include <string>  // for string, to_string

#include <adwaita.h>
#include <config-test.h>
#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "control/Control.h"
#include "control/ToolEnums.h"
#include "control/ToolHandler.h"
#include "control/actions/ActionDatabase.h"
#include "control/files/DocumentOpener.h"
#include "control/settings/Settings.h"
#include "control/toolstyle/ToolController.h"  // for ToolController
#include "gui/GladeSearchpath.h"
#include "gui/MainWindow.h"
#include "gui/toolbarMenubar/SizeDot.h"
#include "gui/toolbarMenubar/model/ToolbarData.h"
#include "util/GVariantTemplate.h"
#include "util/raii/GVariantSPtr.h"

#include "WaitFor.h"

namespace {
using xoj::test::waitFor;

GtkWidget* findByName(GtkWidget* root, const std::string& name) {
    if (name == gtk_widget_get_name(root)) {
        return root;
    }
    for (GtkWidget* c = gtk_widget_get_first_child(root); c; c = gtk_widget_get_next_sibling(c)) {
        if (GtkWidget* found = findByName(c, name)) {
            return found;
        }
    }
    return nullptr;
}

/// Toggle buttons that are not part of a menu button (the popover and the button's own toggle): the sizes would be
/// inline in the header
int inlineToggles(GtkWidget* root) {
    if (GTK_IS_MENU_BUTTON(root)) {
        return 0;
    }
    int n = GTK_IS_TOGGLE_BUTTON(root) ? 1 : 0;
    for (GtkWidget* c = gtk_widget_get_first_child(root); c; c = gtk_widget_get_next_sibling(c)) {
        n += inlineToggles(c);
    }
    return n;
}

void pump(int ms) {
    const gint64 end = g_get_monotonic_time() + ms * 1000;
    do {
        while (g_main_context_iteration(nullptr, false)) {}
        if (ms) {
            g_usleep(5000);
        }
    } while (g_get_monotonic_time() < end);
}

class SizeOrFontItemTest: public ::testing::Test {
protected:
    void SetUp() override {
        if (!gtk_init_check() || gdk_display_get_default() == nullptr) {
            GTEST_SKIP() << "Requires a GTK display";
        }
        adw_init();
        paths.addSearchDirectory(fs::path(PROJECT_BINARY_DIR) / "ui");
        paths.addSearchDirectory(fs::path(PROJECT_SOURCE_DIR) / "ui");
        static int appCounter = 0;
        const std::string appId = "com.github.xournalpp.SizeOrFontItemTest.t" + std::to_string(++appCounter);
        app = gtk_application_new(appId.c_str(), G_APPLICATION_NON_UNIQUE);
        GError* regErr = nullptr;
        ASSERT_TRUE(g_application_register(G_APPLICATION(app), nullptr, &regErr))
                << (regErr ? regErr->message : "unknown error");
        control = std::make_unique<Control>(G_APPLICATION(app), &paths);
        control->getSettings()->setAutosaveEnabled(false);
        window = std::make_unique<MainWindow>(&paths, control.get(), app);
        control->initWindow(window.get(), true);
        window->populate(&paths);
        // SIZE_OR_FONT is no longer in the default toolbar layouts; load a custom user layout to verify backwards
        // compatibility with existing toolbar.ini configurations.
        GKeyFile* kf = g_key_file_new();
        g_key_file_set_list_separator(kf, ',');
        static constexpr const char* kCustomIni = "[CustomSizeOrFont]\n"
                                                  "name=CustomSizeOrFont\n"
                                                  "toolbarTop1=PEN,HIGHLIGHTER,ERASER,SEPARATOR,SIZE_OR_FONT\n"
                                                  "toolbarLeft1=COLOR_SELECT\n";
        g_key_file_load_from_data(kf, kCustomIni, -1, G_KEY_FILE_NONE, nullptr);
        customToolbar = std::make_unique<ToolbarData>(false);
        customToolbar->setId("CustomSizeOrFont");
        customToolbar->load(kf, "CustomSizeOrFont", control->getPalette());
        g_key_file_unref(kf);
        window->toolbarSelected(customToolbar.get());
        control->getDocumentOpener().openFileWithoutSavingTheCurrentDocument({}, false, -1, [](bool) {});
        control->getToolController().selectTool(TOOL_PEN);
        window->show(nullptr);
        GtkWidget* win = GTK_WIDGET(window->getWindow());
        bool ticked = false;
        const guint tickId = gtk_widget_add_tick_callback(
                win,
                [](GtkWidget*, GdkFrameClock*, gpointer userData) -> gboolean {
                    *static_cast<bool*>(userData) = true;
                    return G_SOURCE_REMOVE;
                },
                &ticked, nullptr);
        button = findByName(win, "toolSizeButton");
        const gint64 mapDeadline = g_get_monotonic_time() + 2 * G_USEC_PER_SEC;
        while ((!gtk_widget_get_mapped(win) || gtk_native_get_surface(GTK_NATIVE(win)) == nullptr || !ticked ||
                (button && !gtk_widget_get_mapped(button))) &&
               g_get_monotonic_time() < mapDeadline) {
            while (g_main_context_iteration(nullptr, false)) {}
            g_usleep(5000);
        }
        if (!ticked) {
            gtk_widget_remove_tick_callback(win, tickId);
        }
        pump(100);
        button = findByName(win, "toolSizeButton");
    }

    void TearDown() override {
        window.reset();
        while (g_main_context_iteration(nullptr, false)) {}
        control.reset();
        if (app) {
            g_object_unref(app);
            app = nullptr;
        }
        while (g_main_context_iteration(nullptr, false)) {}
    }

    ToolSize actionState() {
        xoj::util::GVariantSPtr state(
                g_action_get_state(G_ACTION(control->getActionDatabase()->getAction(Action::TOOL_SIZE).get())),
                xoj::util::adopt);
        return getGVariantValue<ToolSize>(state.get());
    }

    ToolSize dotSize() { return xoj::toolbar::getSizeDot(gtk_menu_button_get_child(GTK_MENU_BUTTON(button))); }

    GladeSearchpath paths;
    GtkApplication* app = nullptr;
    std::unique_ptr<Control> control;
    std::unique_ptr<MainWindow> window;
    std::unique_ptr<ToolbarData> customToolbar;
    GtkWidget* button = nullptr;
};

}  // namespace

TEST_F(SizeOrFontItemTest, SizesOpenOnDemand) {
    ASSERT_NE(button, nullptr);
    ASSERT_TRUE(GTK_IS_MENU_BUTTON(button));
    EXPECT_TRUE(gtk_widget_get_visible(button));
    EXPECT_NE(gtk_widget_get_tooltip_text(button), nullptr);
    // Nothing but the popover holds the size toggles: the header has a single size button
    GtkWidget* item = gtk_widget_get_parent(button);
    ASSERT_NE(item, nullptr);
    EXPECT_EQ(inlineToggles(item), 0);

    auto* popover = gtk_menu_button_get_popover(GTK_MENU_BUTTON(button));
    ASSERT_NE(popover, nullptr);
    EXPECT_FALSE(gtk_widget_get_visible(GTK_WIDGET(popover)));
    gtk_menu_button_popup(GTK_MENU_BUTTON(button));
    pump(100);
    EXPECT_TRUE(gtk_widget_get_visible(GTK_WIDGET(popover)));

    // The five sizes, each with a tooltip and an accessible name
    for (const char* name: {"veryThin", "thin", "medium", "thick", "veryThick"}) {
        GtkWidget* toggle = findByName(GTK_WIDGET(popover), std::string("toolSize-") + name);
        ASSERT_NE(toggle, nullptr) << name;
        EXPECT_NE(gtk_widget_get_tooltip_text(toggle), nullptr) << name;
    }

    GtkWidget* thick = findByName(GTK_WIDGET(popover), "toolSize-thick");
    ASSERT_NE(thick, nullptr);
    ASSERT_NE(actionState(), TOOL_SIZE_THICK);
    g_signal_emit_by_name(thick, "clicked");
    pump(100);
    EXPECT_EQ(actionState(), TOOL_SIZE_THICK);
    EXPECT_EQ(control->getToolHandler()->getSize(), TOOL_SIZE_THICK);
    EXPECT_TRUE(gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(thick)));
    EXPECT_FALSE(gtk_widget_get_visible(GTK_WIDGET(popover)));
    EXPECT_EQ(dotSize(), TOOL_SIZE_THICK);
}

TEST_F(SizeOrFontItemTest, PopoverFocusesTheCurrentSize) {
    // The popover used to focus its last toggle, which looked like a grey "very thick" next to the checked size
    ASSERT_NE(button, nullptr);
    control->getActionDatabase()->fireChangeActionState(Action::TOOL_SIZE, TOOL_SIZE_FINE);
    pump(50);
    auto* popover = GTK_WIDGET(gtk_menu_button_get_popover(GTK_MENU_BUTTON(button)));
    gtk_menu_button_popup(GTK_MENU_BUTTON(button));
    waitFor([popover] { return gtk_widget_get_mapped(popover); });
    pump(50);
    GtkWidget* fine = findByName(popover, "toolSize-thin");
    ASSERT_NE(fine, nullptr);
    EXPECT_TRUE(gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(fine)));
    // Wait until the popover's map handler has focused the active size; use gtk_widget_is_focus rather than
    // gtk_widget_has_focus because the latter also requires compositor activation of the toplevel window.
    ASSERT_TRUE(gtk_widget_get_mapped(popover));
    EXPECT_TRUE(gtk_widget_is_focus(fine));
    for (const char* other: {"veryThin", "medium", "thick", "veryThick"}) {
        GtkWidget* toggle = findByName(popover, std::string("toolSize-") + other);
        ASSERT_NE(toggle, nullptr) << other;
        EXPECT_FALSE(gtk_widget_is_focus(toggle)) << other;
    }
    gtk_menu_button_popdown(GTK_MENU_BUTTON(button));
    pump(50);
}

TEST_F(SizeOrFontItemTest, DotFollowsTheToolSize) {
    ASSERT_NE(button, nullptr);
    // A keyboard shortcut ("[" and "]") changes the action state: the button follows
    control->getActionDatabase()->fireChangeActionState(Action::TOOL_SIZE, TOOL_SIZE_FINE);
    pump(50);
    EXPECT_EQ(dotSize(), TOOL_SIZE_FINE);
    control->getActionDatabase()->fireChangeActionState(Action::TOOL_SIZE, TOOL_SIZE_VERY_THICK);
    pump(50);
    EXPECT_EQ(dotSize(), TOOL_SIZE_VERY_THICK);

    // Another tool has its own size
    control->getToolController().selectTool(TOOL_HIGHLIGHTER);
    pump(50);
    EXPECT_EQ(dotSize(), control->getToolHandler()->getSize());
    control->getActionDatabase()->fireChangeActionState(Action::TOOL_SIZE, TOOL_SIZE_VERY_FINE);
    control->getToolController().selectTool(TOOL_PEN);
    pump(50);
    EXPECT_EQ(dotSize(), control->getToolHandler()->getSize());
    EXPECT_EQ(dotSize(), TOOL_SIZE_VERY_THICK);
}

TEST_F(SizeOrFontItemTest, DisabledWithoutSizeCapability) {
    ASSERT_NE(button, nullptr);
    control->getToolController().selectTool(TOOL_HAND);
    pump(50);
    EXPECT_FALSE(gtk_widget_get_sensitive(button));
    control->getToolController().selectTool(TOOL_PEN);
    pump(50);
    EXPECT_TRUE(gtk_widget_get_sensitive(button));
}
