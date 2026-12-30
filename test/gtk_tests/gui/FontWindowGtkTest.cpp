/*
 * Xournal++
 *
 * A font window opens with the font which is used, also for a name which is no installed font, such as "Sans"
 *
 * @license GNU GPLv2 or later
 */

#include <memory>
#include <string>

#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "../control/ToolFixture.h"
#include "control/actions/ActionDatabase.h"
#include "control/settings/Settings.h"
#include "gui/FontWindows.h"
#include "model/Font.h"
#include "util/ShippedFonts.h"

#include "WaitFor.h"

namespace {

using xoj::test::waitFor;

struct DescriptionDeleter {
    void operator()(PangoFontDescription* d) const { pango_font_description_free(d); }
};
using Description = std::unique_ptr<PangoFontDescription, DescriptionDeleter>;

Description describe(const char* text) { return Description(pango_font_description_from_string(text)); }
std::string familyOf(const PangoFontDescription* d) { return pango_font_description_get_family(d); }
std::string textOf(const PangoFontDescription* d) {
    char* text = pango_font_description_to_string(d);
    std::string result = text;
    g_free(text);
    return result;
}

/// The family which Pango draws for "Sans"
std::string realSans() {
    PangoContext* context = pango_font_map_create_context(xoj::fonts::fontMap());
    PangoFont* font = pango_font_map_load_font(xoj::fonts::fontMap(), context, describe("Sans 12").get());
    const Description real(pango_font_describe(font));
    g_object_unref(font);
    g_object_unref(context);
    return familyOf(real.get());
}

/// The open window for fonts, or nullptr
GtkWindow* fontWindow() {
    GListModel* windows = gtk_window_get_toplevels();
    for (guint i = 0; i < g_list_model_get_n_items(windows); ++i) {
        const xoj::util::GObjectSPtr<GtkWindow> w(GTK_WINDOW(g_list_model_get_item(windows, i)), xoj::util::adopt);
        if (g_strcmp0(G_OBJECT_TYPE_NAME(w.get()), "GtkFontChooserDialog") == 0 &&
            gtk_widget_get_visible(GTK_WIDGET(w.get()))) {
            return w.get();
        }
    }
    return nullptr;
}

class FontWindowGtkTest: public ::testing::Test, public ToolFixture {
protected:
    void SetUp() override {
        ToolFixture::setUp();
        if (!IsSkipped()) {
            ASSERT_NE(realSans(), "Sans");
        }
    }
    void TearDown() override { ToolFixture::tearDown(); }
};

TEST_F(FontWindowGtkTest, aNameWhichIsNoFontIsShownAsTheFontWhichIsDrawn) {
    if (!xoj::fonts::windowSelectsTheFont()) {
        GTEST_SKIP() << "this GTK selects the first family of its list, whatever it is given";
    }
    const auto stored = describe("Sans Bold 12");
    const auto shown = xoj::fonts::shownFont(stored.get());
    EXPECT_EQ(familyOf(shown.get()), realSans());
    EXPECT_EQ(pango_font_description_get_weight(shown.get()), PANGO_WEIGHT_BOLD);
    EXPECT_EQ(pango_font_description_get_size(shown.get()), 12 * PANGO_SCALE);

    // Accepted as it was shown, or with another size only: the name stays
    EXPECT_EQ(textOf(xoj::fonts::chosenFont(stored.get(), shown.get()).get()), "Sans Bold 12");
    Description bigger(pango_font_description_copy(shown.get()));
    pango_font_description_set_size(bigger.get(), 20 * PANGO_SCALE);
    EXPECT_EQ(textOf(xoj::fonts::chosenFont(stored.get(), bigger.get()).get()), "Sans Bold 20");
    // Another family is kept as chosen
    EXPECT_EQ(textOf(xoj::fonts::chosenFont(stored.get(), describe("Another 12").get()).get()), "Another 12");
}

TEST_F(FontWindowGtkTest, theWindowOfTheTextToolOpensWithTheRealFont) {
    if (!xoj::fonts::windowSelectsTheFont()) {
        GTEST_SKIP() << "this GTK selects the first family of its list, whatever it is given";
    }
    control->getSettings()->setFont(XojFont("Sans", 12));
    control->getActionDatabase()->fireActivateAction(Action::SELECT_FONT);
    ASSERT_TRUE(waitFor([] { return fontWindow() != nullptr; }));
    GtkWindow* window = fontWindow();
    G_GNUC_BEGIN_IGNORE_DEPRECATIONS
    // The window fills its list bit by bit, and selects when it gets to the font
    Description opened;
    waitFor(
            [&] {
                opened.reset(gtk_font_chooser_get_font_desc(GTK_FONT_CHOOSER(window)));
                return opened != nullptr;
            },
            20);
    ASSERT_TRUE(opened) << "nothing is chosen";
    EXPECT_EQ(familyOf(opened.get()), realSans());
    gtk_dialog_response(GTK_DIALOG(window), GTK_RESPONSE_OK);
    G_GNUC_END_IGNORE_DEPRECATIONS
    pump();
    EXPECT_EQ(control->getSettings()->getFont().getName(), "Sans") << "no other was chosen";
}

TEST_F(FontWindowGtkTest, aButtonForFontsOpensWithTheRealFontAndKeepsTheName) {
    if (!xoj::fonts::windowSelectsTheFont()) {
        GTEST_SKIP() << "this GTK selects the first family of its list, whatever it is given";
    }
    GtkFontDialogButton* button =
            GTK_FONT_DIALOG_BUTTON(g_object_ref_sink(gtk_font_dialog_button_new(gtk_font_dialog_new())));
    xoj::fonts::setFont(button, describe("Sans 12").get());
    EXPECT_EQ(familyOf(gtk_font_dialog_button_get_font_desc(button)), realSans()) << "its window opens with this";
    EXPECT_EQ(textOf(xoj::fonts::getFont(button).get()), "Sans 12");
    // Chosen by the user
    gtk_font_dialog_button_set_font_desc(button, describe("Another 14").get());
    EXPECT_EQ(textOf(xoj::fonts::getFont(button).get()), "Another 14");
    g_object_unref(button);
}

TEST_F(FontWindowGtkTest, anOlderGtkIsGivenTheName) {
    if (xoj::fonts::windowSelectsTheFont()) {
        GTEST_SKIP() << "for GTK before 4.18";
    }
    EXPECT_EQ(textOf(xoj::fonts::shownFont(describe("Sans 12").get()).get()), "Sans 12");
}

}  // namespace
