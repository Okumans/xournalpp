/*
 * Xournal++
 *
 * GTK integration tests for the window chrome: underscores in the user's texts, buttons without a name, and
 * preferences which count as edited only when the user edits them.
 *
 * @license GNU GPLv2 or later
 */

#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include <adwaita.h>
#include <config-test.h>
#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "control/ClipboardController.h"
#include "control/Control.h"
#include "control/files/DocumentOpener.h"
#include "control/jobs/XournalScheduler.h"
#include "control/settings/Settings.h"
#include "control/tools/EditSelection.h"
#include "gui/GladeSearchpath.h"
#include "gui/MainWindow.h"
#include "gui/XournalView.h"
#include "gui/dialog/SettingsDialog.h"
#include "gui/menus/MenuIndex.h"
#include "gui/menus/popoverMenus/PageTypeSelectionPopover.h"
#include "gui/toolbarMenubar/model/ToolbarModel.h"
#include "model/Image.h"
#include "model/Layer.h"
#include "model/XojPage.h"
#include "util/PathUtil.h"

#include "filesystem.h"

namespace {

/// Every widget below `widget`, including itself
void forEachWidget(GtkWidget* widget, const std::function<void(GtkWidget*)>& fn) {
    fn(widget);
    for (GtkWidget* c = gtk_widget_get_first_child(widget); c; c = gtk_widget_get_next_sibling(c)) {
        forEachWidget(c, fn);
    }
}

class ChromeLeftoversGtkTest: public ::testing::Test {
protected:
    void SetUp() override {
        if (!gtk_init_check() || gdk_display_get_default() == nullptr) {
            GTEST_SKIP() << "Requires a GTK display";
        }
        adw_init();
        paths.addSearchDirectory(fs::path(PROJECT_BINARY_DIR) / "ui");
        paths.addSearchDirectory(fs::path(PROJECT_SOURCE_DIR) / "ui");
        static int appCounter = 0;
        const std::string appId = "com.github.xournalpp.ChromeTest.t" + std::to_string(++appCounter);
        app = gtk_application_new(appId.c_str(), G_APPLICATION_NON_UNIQUE);
        ASSERT_TRUE(g_application_register(G_APPLICATION(app), nullptr, nullptr));
        control = std::make_unique<Control>(G_APPLICATION(app), &paths);
        control->getSettings()->setAutosaveEnabled(false);
        window = std::make_unique<MainWindow>(&paths, control.get(), app);
        control->initWindow(window.get(), true);
        window->populate(&paths);
        control->getDocumentOpener().openFileWithoutSavingTheCurrentDocument({}, false, -1, [](bool) {});
        window->show(nullptr);
        pump();
    }

    void TearDown() override {
        if (!control) {
            return;
        }
        pump();
        gtk_window_destroy(GTK_WINDOW(window->getWindow()));
        pump();
        control->getScheduler()->stop();
        window.reset();
        control.reset();
        g_object_unref(app);
    }

    static void pump(int rounds = 30) {
        for (int i = 0; i < rounds; ++i) {
            while (g_main_context_iteration(nullptr, FALSE)) {}
            g_usleep(2000);
        }
    }

    /// The label under which the command palette lists a command
    std::string paletteLabel(const std::string& detailedAction) {
        for (const auto& c: xoj::menu::collectMenuCommands(window->getMenuModel())) {
            if (c.detailedAction == detailedAction) {
                return c.label;
            }
        }
        return "(not listed)";
    }

    GladeSearchpath paths;
    GtkApplication* app = nullptr;
    std::unique_ptr<Control> control;
    std::unique_ptr<MainWindow> window;
};

TEST_F(ChromeLeftoversGtkTest, underscoresOfUndoDescriptionsStay) {
    window->setUndoDescription("Undo: a_b");
    window->setRedoDescription("Redo: c__d");
    EXPECT_EQ(paletteLabel("win.undo"), "Undo: a_b");
    EXPECT_EQ(paletteLabel("win.redo"), "Redo: c__d");
}

TEST_F(ChromeLeftoversGtkTest, underscoresOfToolbarLayoutNamesStay) {
    const fs::path file = fs::path(g_get_tmp_dir()) / "chrome-leftovers-toolbar.ini";
    ASSERT_TRUE(g_file_set_contents(Util::toGFilename(file).c_str(), "[layout]\nname=My_own_layout\ntop1=SAVE\n", -1,
                                    nullptr));
    ASSERT_TRUE(window->getToolbarModel()->parse(file, false, control->getPalette()));
    window->updateToolbarMenu();
    EXPECT_EQ(paletteLabel("win.select-toolbar::layout"), "My_own_layout");
    fs::remove(file);
}

TEST_F(ChromeLeftoversGtkTest, iconOnlyButtonsHaveAName) {
    EXPECT_NE(gtk_widget_get_tooltip_text(window->get("buttonCloseSearch")), nullptr);

    PageTypeSelectionPopover selection(control.get(), control->getSettings(),
                                       GTK_APPLICATION_WINDOW(window->getWindow()));
    GtkWidget* popover = GTK_WIDGET(g_object_ref_sink(selection.createPopover()));

    int orientationButtons = 0;
    int previewButtons = 0;
    forEachWidget(popover, [&](GtkWidget* w) {
        if (!GTK_IS_TOGGLE_BUTTON(w)) {
            return;
        }
        const char* action = gtk_actionable_get_action_name(GTK_ACTIONABLE(w));
        if (!action) {
            return;
        }
        if (std::string_view(action) == "win.select-page-orientation-of-new-page") {
            ++orientationButtons;
            EXPECT_NE(gtk_widget_get_tooltip_text(w), nullptr);
        } else if (std::string_view(action) == "win.select-page-type-of-new-page" &&
                   !GTK_IS_LABEL(gtk_button_get_child(GTK_BUTTON(w)))) {
            ++previewButtons;
            EXPECT_TRUE(gtk_test_accessible_has_property(GTK_ACCESSIBLE(w), GTK_ACCESSIBLE_PROPERTY_LABEL));
        }
    });
    EXPECT_GE(orientationButtons, 2);
    EXPECT_GT(previewButtons, 0);
    g_object_unref(popover);
}

TEST_F(ChromeLeftoversGtkTest, pastedPixbufBecomesAnImageOfItsSize) {
    xoj::util::GObjectSPtr<GdkPixbuf> pixbuf(gdk_pixbuf_new(GDK_COLORSPACE_RGB, true, 8, 40, 20), xoj::util::adopt);
    gdk_pixbuf_fill(pixbuf.get(), 0xff0000ff);
    control->getClipboardController().clipboardPasteImage(pixbuf.get());
    pump();

    const auto& elements = control->getCurrentPage()->getSelectedLayer()->getElements();
    auto* selection = control->getWindow()->getXournal()->getSelection();
    ASSERT_TRUE(selection || !elements.empty());
    const Element* element = selection ? selection->getElementsView()[0] : elements.front().get();
    ASSERT_EQ(element->getType(), ELEMENT_IMAGE);
    EXPECT_EQ(static_cast<const Image*>(element)->getNaturalSize(), (xoj::util::Size<double>(40, 20)));
    control->clearSelection();  // The window must not be torn down under a selection
}

// Only meaningful where the display is not 72 DPI, e.g. under "Xwayland -dpi 96": the headless compositor reports no
// physical size, so the resolution falls back to 72
TEST_F(ChromeLeftoversGtkTest, visitingEveryPreferencesPageIsNoEdit) {
    control->getSettings()->setDisplayDpi(-1);      // automatic
    const auto applied = std::make_shared<int>(0);  // the dialog outlives a failed test
    auto* dialog = new SettingsDialog(&paths, control->getSettings(), control.get(), {}, [applied]() { ++*applied; });
    GtkWindow* win = dialog->getWindow();
    gtk_window_present(win);
    pump();

    std::vector<AdwPreferencesPage*> pages;
    forEachWidget(GTK_WIDGET(win), [&](GtkWidget* w) {
        if (ADW_IS_PREFERENCES_PAGE(w)) {
            pages.push_back(ADW_PREFERENCES_PAGE(w));
        }
    });
    ASSERT_GT(pages.size(), 5U);
    for (AdwPreferencesPage* page: pages) {
        adw_preferences_window_set_visible_page(ADW_PREFERENCES_WINDOW(win), page);
        pump(10);
    }
    gtk_window_close(win);
    pump();
    delete dialog;
    EXPECT_EQ(*applied, 0);
}

}  // namespace
