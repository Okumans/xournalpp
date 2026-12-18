#include <gtest/gtest.h>

#include "gui/ResizeCursorAxis.h"

using xoj::cursor::nearestResizeAxis;
using xoj::cursor::ResizeAxis;

TEST(ResizeCursorAxisTest, UnrotatedHandlesUseTheirOwnAxis) {
    EXPECT_EQ(nearestResizeAxis(180), ResizeAxis::EW);    // left/right
    EXPECT_EQ(nearestResizeAxis(90), ResizeAxis::NS);     // top/bottom
    EXPECT_EQ(nearestResizeAxis(45), ResizeAxis::NWSE);   // top-left/bottom-right
    EXPECT_EQ(nearestResizeAxis(135), ResizeAxis::NESW);  // top-right/bottom-left
}

TEST(ResizeCursorAxisTest, RotationSnapsToTheClosestAxis) {
    EXPECT_EQ(nearestResizeAxis(180 + 20), ResizeAxis::EW);
    EXPECT_EQ(nearestResizeAxis(180 + 30), ResizeAxis::NWSE);
    EXPECT_EQ(nearestResizeAxis(90 - 30), ResizeAxis::NWSE);
    EXPECT_EQ(nearestResizeAxis(170), ResizeAxis::EW);  // wraps around 180
}

TEST(ResizeCursorAxisTest, AnyAngleIsAccepted) {
    EXPECT_EQ(nearestResizeAxis(-45), ResizeAxis::NESW);  // mirrored: negative angles
    EXPECT_EQ(nearestResizeAxis(-90), ResizeAxis::NS);
    EXPECT_EQ(nearestResizeAxis(720 + 45), ResizeAxis::NWSE);
    EXPECT_EQ(nearestResizeAxis(-0.0), ResizeAxis::EW);
}
