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

}  // namespace
