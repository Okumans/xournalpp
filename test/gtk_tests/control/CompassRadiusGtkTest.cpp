/*
 * Xournal++
 *
 * A line drawn along the marked radius of the compass starts where the pen went down
 *
 * @license GNU GPLv2 or later
 */

#include <memory>

#include <gtest/gtest.h>

#include "control/CompassController.h"
#include "model/Compass.h"

#include "ToolFixture.h"

namespace {

class CompassRadiusTest: public ::testing::Test, public ToolFixture {
protected:
    void SetUp() override { ToolFixture::setUp(); }
    void TearDown() override { ToolFixture::tearDown(); }
};

// A press and release without a motion in between keeps the first two points
TEST_F(CompassRadiusTest, AClickOnTheRadiusLeavesItsDotUnderThePen) {
    Compass compass;
    CompassController controller(view, &compass);
    controller.translate({300, 400});
    controller.rotate(0.5, {300, 400});

    controller.createRadialStroke(40);
    controller.finalizeRadialStroke();

    const auto elements = page->getSelectedLayer()->getElementsView();
    ASSERT_EQ(elements.size(), 1U);
    const auto* stroke = static_cast<const Stroke*>(*elements.begin());
    const auto expected = controller.getPointForRadius(40);
    ASSERT_GE(stroke->getPointCount(), 1U);
    for (size_t i = 0; i < stroke->getPointCount(); i++) {
        EXPECT_NEAR(stroke->getPoint(i).x, expected.x, 1e-9) << i;
        EXPECT_NEAR(stroke->getPoint(i).y, expected.y, 1e-9) << i;
    }
}

}  // namespace
