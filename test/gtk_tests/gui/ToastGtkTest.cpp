/*
 * Xournal++
 *
 * The short messages above the canvas: what each of them says
 *
 * @license GNU GPLv2 or later
 */

#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "../control/ToolFixture.h"
#include "control/LinkFollower.h"
#include "control/PageBackgroundChangeController.h"
#include "control/toolstyle/StyleDialogs.h"    // for StyleDialogs
#include "control/toolstyle/ToolController.h"  // for ToolController
#include "gui/Toast.h"
#include "gui/XournalView.h"
#include "model/LinkTarget.h"
#include "model/XojPage.h"

#include "ToastTexts.h"
#include "WaitFor.h"

namespace {

using Texts = std::vector<std::string>;
using xoj::test::toastTexts;

class ToastTest: public ::testing::Test, public ToolFixture {
protected:
    void SetUp() override { ToolFixture::setUp(); }
    void TearDown() override { ToolFixture::tearDown(); }

    Texts shown() {
        pump();
        return toastTexts(window->getToastOverlay());
    }
};

TEST_F(ToastTest, pickingAColorSaysWhatToDo) {
    control->getStyleDialogs().beginColorPick();
    EXPECT_EQ(shown(), Texts{"Click the page to pick a color (Esc cancels)"});
    xournal->cancelColorPick();
}

TEST_F(ToastTest, aPickedColorIsNamed) {
    xournal->beginColorPick();
    const auto origin = view->getPixelPosition();
    xournal->finishColorPick({origin.x + 5.0, origin.y + 5.0});
    EXPECT_EQ(shown(), Texts{"Color picked #FFFFFF"});
}

TEST_F(ToastTest, linkingWithoutWordsSaysToSelectThem) {
    control->getToolController().selectTool(TOOL_TEXT);
    view->startText(300, 300);
    pump();
    ASSERT_TRUE(control->getTextEditor());
    control->editLink();
    EXPECT_EQ(shown(), Texts{"Select the words to link first"});
}

TEST_F(ToastTest, aFollowedLinkOffersTheWayBack) {
    control->getPageBackgroundChangeController()->insertNewPage(1, false);
    xoj::test::runMainLoop();  // the scroll to the new page
    control->firePageSelected(size_t{0});
    pump();
    ASSERT_EQ(control->getCurrentPageNo(), 0U);
    const PageId second = control->getDocument()->getPage(1)->getId();
    LinkFollower follower(control.get());
    follower.showPage(second);
    EXPECT_EQ(shown(), (Texts{"Page 2", "Back"}));
}

/// A short toast is one line, and takes another text in the same way
TEST_F(ToastTest, aShortToastTakesAnotherText) {
    const xoj::gui::Toast toast = xoj::gui::showToast(window->getToastOverlay(), "Saved <once>", 0);
    ASSERT_TRUE(toast);
    EXPECT_EQ(shown(), Texts{"Saved <once>"});
    toast.setText("Saved <twice>");
    EXPECT_EQ(shown(), Texts{"Saved <twice>"});
    EXPECT_EQ(adw_toast_get_custom_title(toast.get()), nullptr);
}

/// The toast is not wider than its lines need, and they are centered: no empty space before the button which closes it
TEST_F(ToastTest, aLongMessageFillsItsToast) {
    AdwToastOverlay* overlay = window->getToastOverlay();
    const xoj::gui::Toast toast =
            xoj::gui::showLongToast(overlay, "The pages were copied to the folder of this week, all of them.", 0);
    GtkWidget* label = adw_toast_get_custom_title(toast.get());
    const auto boundsIn = [](GtkWidget* of, GtkWidget* parent) {
        graphene_rect_t bounds{};
        EXPECT_TRUE(gtk_widget_compute_bounds(of, parent, &bounds));
        return bounds;
    };
    GtkWidget* bubble = label;
    while (bubble && std::string(gtk_widget_get_css_name(bubble)) != "toast") {
        bubble = gtk_widget_get_parent(bubble);
    }
    ASSERT_NE(bubble, nullptr);
    ASSERT_TRUE(xoj::test::waitFor([&] { return gtk_widget_get_width(label) > 0; }));

    for (const char* text: {"The pages were copied to the folder of this week, all of them.",
                            "Export finished: 12 pages were written to the folder for this week, 2 pages without any "
                            "ink were left out, and the old copy was kept beside the new one until you remove it.",
                            "Saved."}) {
        toast.setText(text);
        xoj::test::runMainLoop(100);
        const graphene_rect_t inside = boundsIn(label, bubble);
        const double after = gtk_widget_get_width(bubble) - inside.origin.x - inside.size.width;
        EXPECT_LT(after, 80) << text << ": only the button and its margins";
        PangoRectangle lines{};
        pango_layout_get_pixel_extents(gtk_label_get_layout(GTK_LABEL(label)), nullptr, &lines);
        EXPECT_LT(inside.size.width - lines.width, 30) << text;
        EXPECT_EQ(pango_layout_get_alignment(gtk_label_get_layout(GTK_LABEL(label))), PANGO_ALIGN_CENTER);
    }
}

}  // namespace
