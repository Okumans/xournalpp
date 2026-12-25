/*
 * Xournal++
 *
 * Tests for what a copy of a page or of a layer keeps
 *
 * @license GNU GPLv2 or later
 */

#include <memory>

#include <gtest/gtest.h>

#include "model/Layer.h"
#include "model/XojPage.h"

namespace {

struct Page: XojPage {
    using XojPage::setLayerVisible;
    using XojPage::XojPage;
};

TEST(PageCopyTest, keepsNameAndVisibility) {
    Page page(100, 100);
    page.setBackgroundName("Exercise sheet");
    page.setLayerVisible(0, false);
    page.getLayers().front()->setVisible(false);

    const XojPage copy(page);

    EXPECT_TRUE(copy.backgroundHasName());
    EXPECT_EQ(copy.getBackgroundName(), "Exercise sheet");
    EXPECT_FALSE(copy.isLayerVisible(0));
    EXPECT_FALSE(copy.isLayerVisible(1));
}

TEST(PageCopyTest, aBackgroundWithoutNameStaysWithoutOne) {
    const XojPage page(100, 100);
    const XojPage copy(page);
    EXPECT_FALSE(copy.backgroundHasName());
    EXPECT_TRUE(copy.isLayerVisible(0));
    EXPECT_TRUE(copy.isLayerVisible(1));
}

TEST(PageCopyTest, aClonedLayerStaysHidden) {
    Layer layer;
    layer.setVisible(false);
    const std::unique_ptr<Layer> copy(layer.clone());
    EXPECT_FALSE(copy->isVisible());
}

}  // namespace
