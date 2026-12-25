/*
 * Xournal++
 *
 * The theme presets of the preferences: cards with a preview, live preview of the colors edited by hand
 *
 * @license GNU GPLv2 or later
 */

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include <adwaita.h>
#include <config-test.h>
#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "control/Control.h"
#include "control/jobs/XournalScheduler.h"
#include "control/settings/Settings.h"
#include "control/settings/ThemePreset.h"
#include "gui/GladeSearchpath.h"
#include "gui/MainWindow.h"
#include "gui/ThemeAccent.h"
#include "gui/ThemePreview.h"
#include "gui/dialog/SettingsDialog.h"
#include "util/Color.h"
#include "util/PathUtil.h"
#include "util/raii/CairoWrappers.h"

#include "filesystem.h"

namespace {
constexpr int CUSTOM = 0;
constexpr int DARK = 1;
constexpr int LIGHT = 2;
constexpr Color DARK_BETWEEN(0xff1b1b1eU);
constexpr Color PURPLE(0xff9141acU);

void drainMainContext() {
    for (int i = 0; i < 300 && g_main_context_iteration(nullptr, false); ++i) {}
}

/// Runs the main loop until the condition holds; false after some seconds
bool waitFor(const std::function<bool()>& condition) {
    const gint64 end = g_get_monotonic_time() + 5 * G_USEC_PER_SEC;
    const guint wakeUps = g_timeout_add(10, +[](gpointer) -> gboolean { return true; }, nullptr);
    while (!condition() && g_get_monotonic_time() < end) {
        g_main_context_iteration(nullptr, true);
    }
    g_source_remove(wakeUps);
    return condition();
}

GtkWidget* findWidget(GtkWidget* root, const std::function<bool(GtkWidget*)>& matches) {
    if (matches(root)) {
        return root;
    }
    for (GtkWidget* child = gtk_widget_get_first_child(root); child; child = gtk_widget_get_next_sibling(child)) {
        if (GtkWidget* found = findWidget(child, matches)) {
            return found;
        }
    }
    return nullptr;
}

/// What the drawing area shows at this place; transparent if it does not have a size yet
Color pixel(GtkWidget* area, int x, int y) {
    if (x < 0 || y < 0 || x >= gtk_widget_get_width(area) || y >= gtk_widget_get_height(area)) {
        return Color(0U);
    }
    GtkSnapshot* snapshot = gtk_snapshot_new();
    GTK_WIDGET_GET_CLASS(area)->snapshot(area, snapshot);
    GskRenderNode* node = gtk_snapshot_free_to_node(snapshot);
    xoj::util::CairoSurfaceSPtr surface(
            cairo_image_surface_create(CAIRO_FORMAT_ARGB32, gtk_widget_get_width(area), gtk_widget_get_height(area)),
            xoj::util::adopt);
    if (node) {
        xoj::util::CairoSPtr cr(cairo_create(surface.get()), xoj::util::adopt);
        gsk_render_node_draw(node, cr.get());
        gsk_render_node_unref(node);
    }
    cairo_surface_flush(surface.get());
    const auto* row = cairo_image_surface_get_data(surface.get()) + y * cairo_image_surface_get_stride(surface.get());
    return Color(reinterpret_cast<const uint32_t*>(row)[x]);
}

class ThemePresetGalleryGtkTest: public ::testing::Test {
protected:
    void SetUp() override {
        if (!gtk_init_check() || gdk_display_get_default() == nullptr) {
            GTEST_SKIP() << "Requires a GTK display";
        }
        adw_init();
        paths.addSearchDirectory(fs::path(PROJECT_BINARY_DIR) / "ui");
        paths.addSearchDirectory(fs::path(PROJECT_SOURCE_DIR) / "ui");

        // There may be no installed palettes: the presets then find them among the user's
        const auto userPalettes = Util::getCustomPaletteDirectoryPath();
        fs::create_directories(userPalettes);
        for (const auto& file: fs::directory_iterator(fs::path(PROJECT_SOURCE_DIR) / "palettes")) {
            if (file.path().extension() == ".gpl") {
                fs::copy_file(file.path(), userPalettes / file.path().filename(), fs::copy_options::overwrite_existing);
            }
        }

        static int appCounter = 0;
        const std::string appId = "com.github.xournalpp.ThemePresetGalleryGtkTest.t" + std::to_string(++appCounter);
        app = gtk_application_new(appId.c_str(), G_APPLICATION_NON_UNIQUE);
        ASSERT_TRUE(g_application_register(G_APPLICATION(app), nullptr, nullptr));

        control = std::make_unique<Control>(G_APPLICATION(app), &paths);
        control->getSettings()->setAutosaveEnabled(false);
        window = std::make_unique<MainWindow>(&paths, control.get(), app);
        control->initWindow(window.get(), true);
        window->populate(&paths);
        control->openFileWithoutSavingTheCurrentDocument({}, false, -1, [](bool) {});
        window->show(nullptr);
        drainMainContext();
        control->getScheduler()->start();

        settings = control->getSettings();
        ThemePresets::apply(*settings, ThemePresets::builtinPresets()[LIGHT - 1], xoj::theme::systemAccentColor());
    }

    void TearDown() override {
        dialog.reset();
        if (control) {
            drainMainContext();
            control->getScheduler()->stop();
            drainMainContext();
        }
        window.reset();
        drainMainContext();
        control.reset();
        g_clear_object(&app);
        drainMainContext();
    }

    /// Opens the preferences at the page with the presets
    void open() {
        std::vector<fs::path> palettes;
        for (const auto& dir: {Util::getBuiltInPaletteDirectoryPath(), Util::getCustomPaletteDirectoryPath()}) {
            if (fs::exists(dir)) {
                palettes.push_back(dir);
            }
        }
        dialog = std::make_unique<SettingsDialog>(&paths, settings, control.get(), palettes, []() {});
        adw_preferences_window_set_visible_page(ADW_PREFERENCES_WINDOW(dialog->getWindow()),
                                                ADW_PREFERENCES_PAGE(get("pageView")));
        gtk_window_present(dialog->getWindow());
        ASSERT_TRUE(waitFor([&] { return gtk_widget_get_width(picture(CUSTOM)) > 0; }));
        drainMainContext();
    }

    /// As with Escape: applies the changes
    void close() {
        gtk_window_close(dialog->getWindow());
        drainMainContext();
        dialog.reset();
    }

    GtkWidget* get(std::string_view id) {
        return findWidget(GTK_WIDGET(dialog->getWindow()), [id](GtkWidget* w) {
            const char* name = gtk_buildable_get_buildable_id(GTK_BUILDABLE(w));
            return name && id == name;
        });
    }
    GtkFlowBox* gallery() { return GTK_FLOW_BOX(get("themePresetGallery")); }
    GtkWidget* card(int index) { return GTK_WIDGET(gtk_flow_box_get_child_at_index(gallery(), index)); }
    GtkWidget* picture(int index) {
        return findWidget(card(index), [](GtkWidget* w) { return GTK_IS_DRAWING_AREA(w); });
    }
    int chosen() {
        int index = -1;
        gtk_flow_box_selected_foreach(
                gallery(),
                +[](GtkFlowBox*, GtkFlowBoxChild* child, gpointer d) {
                    *static_cast<int*>(d) = gtk_flow_box_child_get_index(child);
                },
                &index);
        return index;
    }
    int cardCount() {
        int n = 0;
        while (gtk_flow_box_get_child_at_index(gallery(), n)) {
            ++n;
        }
        return n;
    }
    /// As with a click or Enter
    void choose(int index) { gtk_flow_box_select_child(gallery(), GTK_FLOW_BOX_CHILD(card(index))); }

    Color button(std::string_view id) {
        return Util::GdkRGBA_to_argb(*gtk_color_dialog_button_get_rgba(GTK_COLOR_DIALOG_BUTTON(get(id))));
    }
    void edit(std::string_view id, Color color) {
        const GdkRGBA rgba = Util::rgb_to_GdkRGBA(color);
        gtk_color_dialog_button_set_rgba(GTK_COLOR_DIALOG_BUTTON(get(id)), &rgba);
    }
    /// The area between the pages and the frame of the current page, as a picture shows them
    static Color between(GtkWidget* area) { return pixel(area, 1, gtk_widget_get_height(area) - 1); }
    static Color frame(GtkWidget* area) {
        const auto g = xoj::theme::ThemePreview::geometry(gtk_widget_get_width(area), gtk_widget_get_height(area));
        return pixel(area, g.page.x - 1, g.page.y + g.page.height / 2);
    }

    void saveAs(const char* name) {
        g_signal_emit_by_name(get("btThemePresetSave"), "clicked");
        GtkWidget* prompt = nullptr;
        GListModel* toplevels = gtk_window_get_toplevels();
        for (guint i = 0; i < g_list_model_get_n_items(toplevels); ++i) {
            auto* toplevel = static_cast<GtkWidget*>(g_list_model_get_item(toplevels, i));
            if (ADW_IS_MESSAGE_DIALOG(toplevel)) {
                prompt = toplevel;
            }
            g_object_unref(toplevel);
        }
        ASSERT_NE(prompt, nullptr);
        GtkWidget* entry = findWidget(
                prompt, [](GtkWidget* w) { return std::string_view(gtk_widget_get_name(w)) == "themePresetName"; });
        ASSERT_NE(entry, nullptr);
        gtk_editable_set_text(GTK_EDITABLE(entry), name);
        g_object_ref(prompt);  // The answer may close it already
        adw_message_dialog_response(ADW_MESSAGE_DIALOG(prompt), "save");
        gtk_window_destroy(GTK_WINDOW(prompt));
        g_object_unref(prompt);
        drainMainContext();
    }

    GladeSearchpath paths;
    GtkApplication* app = nullptr;
    std::unique_ptr<Control> control;
    std::unique_ptr<MainWindow> window;
    std::unique_ptr<SettingsDialog> dialog;
    Settings* settings = nullptr;
};
}  // namespace

TEST_F(ThemePresetGalleryGtkTest, showsEveryPresetAndMarksTheOneInUse) {
    open();
    EXPECT_EQ(cardCount(), 3);
    EXPECT_EQ(chosen(), LIGHT);
    EXPECT_EQ(between(picture(DARK)), DARK_BETWEEN);
    EXPECT_EQ(between(picture(LIGHT)), CanvasColors::BACKGROUND);
    EXPECT_EQ(between(picture(CUSTOM)), CanvasColors::BACKGROUND);

    const char* names[] = {"Custom", "Dark", "Light"};
    for (int i = 0; i < 3; ++i) {
        auto* accessible = GTK_ACCESSIBLE(card(i));
        EXPECT_TRUE(gtk_test_accessible_has_property(accessible, GTK_ACCESSIBLE_PROPERTY_LABEL));
        g_autofree char* label =
                gtk_test_accessible_check_property(accessible, GTK_ACCESSIBLE_PROPERTY_LABEL, names[i], nullptr);
        EXPECT_STREQ(label, nullptr);
        g_autofree char* state =
                gtk_test_accessible_check_state(accessible, GTK_ACCESSIBLE_STATE_SELECTED, i == LIGHT, nullptr);
        EXPECT_STREQ(state, nullptr);
    }
}

TEST_F(ThemePresetGalleryGtkTest, namesAreInTheMiddleOfTheirCards) {
    open();
    for (int i = 0; i < cardCount(); ++i) {
        GtkWidget* label = findWidget(card(i), [](GtkWidget* w) { return GTK_IS_LABEL(w); });
        ASSERT_NE(label, nullptr);
        ASSERT_TRUE(waitFor([&] { return gtk_widget_get_width(label) > 0; }));
        graphene_rect_t bounds;
        ASSERT_TRUE(gtk_widget_compute_bounds(label, card(i), &bounds));
        // The padding of the card is the same on both sides
        EXPECT_NEAR(bounds.origin.x + bounds.size.width / 2, gtk_widget_get_width(card(i)) / 2.0, 1) << i;
    }
}

TEST_F(ThemePresetGalleryGtkTest, choosingFillsInTheWidgetsAndIsAppliedOnClose) {
    open();
    choose(DARK);
    EXPECT_EQ(chosen(), DARK);
    EXPECT_EQ(button("colorBackground"), DARK_BETWEEN);
    EXPECT_EQ(between(picture(CUSTOM)), DARK_BETWEEN);
    EXPECT_EQ(settings->getBackgroundColor(), CanvasColors::BACKGROUND);  // not yet

    close();
    EXPECT_EQ(settings->getBackgroundColor(), DARK_BETWEEN);
    EXPECT_EQ(settings->getThemePresetName(), "dark");
    EXPECT_EQ(settings->getColorPaletteSetting().filename(), "xournalpp-dark.gpl");
    EXPECT_EQ(settings->getThemeVariant(), THEME_VARIANT_FORCE_DARK);

    open();
    EXPECT_EQ(chosen(), DARK);
}

TEST_F(ThemePresetGalleryGtkTest, droppingTheDialogLeavesEverythingAsItWas) {
    const auto before = ThemePresets::fromSettings(*settings, "");
    open();
    choose(DARK);
    edit("colorBorder", PURPLE);
    dialog.reset();
    drainMainContext();
    EXPECT_EQ(ThemePresets::fromSettings(*settings, ""), before);
    EXPECT_EQ(settings->getThemePresetName(), "light");
}

TEST_F(ThemePresetGalleryGtkTest, lookingAroundIsNoChange) {
    // Closing the dialog would forget this name, if there was anything to save
    settings->setThemePresetName("not there any more");
    open();
    int selections = 0;
    g_signal_connect_swapped(gallery(), "selected-children-changed", G_CALLBACK(+[](int* n) { ++*n; }), &selections);
    auto* prefs = ADW_PREFERENCES_WINDOW(dialog->getWindow());
    for (const char* page: {"pageTouch", "pageView"}) {
        adw_preferences_window_set_visible_page(prefs, ADW_PREFERENCES_PAGE(get(page)));
        drainMainContext();
    }
    gtk_widget_grab_focus(get("cbThemeVariant"));
    gtk_widget_child_focus(GTK_WIDGET(gallery()), GTK_DIR_TAB_FORWARD);
    drainMainContext();
    EXPECT_EQ(selections, 0);
    close();
    EXPECT_EQ(settings->getThemePresetName(), "not there any more");
}

TEST_F(ThemePresetGalleryGtkTest, editingAColorShowsInThePreviewsAtOnce) {
    open();
    edit("colorBorder", PURPLE);
    EXPECT_EQ(chosen(), CUSTOM);
    EXPECT_EQ(frame(picture(CUSTOM)), PURPLE);
    EXPECT_EQ(frame(get("themeColorsPreview")), PURPLE);
    EXPECT_NE(frame(picture(LIGHT)), PURPLE);

    edit("colorBackground", PURPLE);
    EXPECT_EQ(between(picture(CUSTOM)), PURPLE);
    EXPECT_EQ(between(get("themeColorsPreview")), PURPLE);
    EXPECT_EQ(between(picture(LIGHT)), CanvasColors::BACKGROUND);
    EXPECT_NE(settings->getBackgroundColor(), PURPLE);

    // Back to a preset
    choose(LIGHT);
    EXPECT_EQ(between(get("themeColorsPreview")), CanvasColors::BACKGROUND);
}

TEST_F(ThemePresetGalleryGtkTest, savedPresetGetsACardAndDeletingRemovesIt) {
    open();
    choose(DARK);
    edit("colorBackground", PURPLE);
    ASSERT_NO_FATAL_FAILURE(saveAs("Night shift"));
    ASSERT_EQ(cardCount(), 4);
    EXPECT_EQ(chosen(), 3);
    ASSERT_TRUE(waitFor([&] { return gtk_widget_get_width(picture(3)) > 0; }));
    EXPECT_EQ(between(picture(3)), PURPLE);

    // The colors stay, so what is in use now has no preset any more
    g_signal_emit_by_name(get("btThemePresetDelete"), "clicked");
    EXPECT_EQ(cardCount(), 3);
    EXPECT_EQ(button("colorBackground"), PURPLE);
    EXPECT_EQ(chosen(), CUSTOM);
}

TEST_F(ThemePresetGalleryGtkTest, arrowsMoveTheFocusAndEnterChooses) {
    open();
    edit("colorBorder", PURPLE);
    gtk_widget_grab_focus(get("cbThemeVariant"));
    ASSERT_TRUE(gtk_widget_child_focus(GTK_WIDGET(gallery()), GTK_DIR_TAB_FORWARD));
    EXPECT_EQ(gtk_window_get_focus(dialog->getWindow()), card(CUSTOM));  // enters at the chosen one

    gboolean handled = false;
    g_signal_emit_by_name(gallery(), "move-cursor", GTK_MOVEMENT_VISUAL_POSITIONS, 1, false, false, &handled);
    EXPECT_TRUE(handled);
    EXPECT_EQ(gtk_window_get_focus(dialog->getWindow()), card(DARK));
    EXPECT_EQ(chosen(), CUSTOM);
    EXPECT_EQ(button("colorBorder"), PURPLE);  // walking over a card overwrites nothing

    g_signal_emit_by_name(gallery(), "activate-cursor-child");
    EXPECT_EQ(chosen(), DARK);
    EXPECT_EQ(button("colorBackground"), DARK_BETWEEN);
}

TEST_F(ThemePresetGalleryGtkTest, followingTheSystemShowsAndSavesThePresetsForBothStyles) {
    open();
    adw_switch_row_set_active(ADW_SWITCH_ROW(get("cbThemePresetFollowSystem")), true);
    for (const char* id: {"cbThemePresetForLight", "cbThemePresetForDark"}) {
        GtkWidget* row = get(id);
        ASSERT_TRUE(waitFor([&] {
            GtkWidget* area = findWidget(row, [](GtkWidget* w) { return GTK_IS_DRAWING_AREA(w); });
            return area && gtk_widget_get_width(area) > 0;
        }));
    }
    auto shown = [&](const char* id) {
        return between(findWidget(get(id), [](GtkWidget* w) { return GTK_IS_DRAWING_AREA(w); }));
    };
    EXPECT_EQ(shown("cbThemePresetForLight"), CanvasColors::BACKGROUND);
    EXPECT_EQ(shown("cbThemePresetForDark"), DARK_BETWEEN);
    adw_combo_row_set_selected(ADW_COMBO_ROW(get("cbThemePresetForDark")), LIGHT - 1);
    EXPECT_TRUE(waitFor([&] { return shown("cbThemePresetForDark") == CanvasColors::BACKGROUND; }));

    close();
    EXPECT_TRUE(settings->isThemePresetFollowSystem());
    EXPECT_EQ(settings->getThemePresetForLightStyle(), "light");
    EXPECT_EQ(settings->getThemePresetForDarkStyle(), "light");
    EXPECT_EQ(settings->getThemeVariant(), THEME_VARIANT_USE_SYSTEM);

    // The variant is the system's now, which does not make the preset another one
    open();
    EXPECT_EQ(chosen(), LIGHT);
}
