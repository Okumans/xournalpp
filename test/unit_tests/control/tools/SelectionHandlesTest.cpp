#include <algorithm>  // for any_of
#include <cmath>      // for abs

#include <gtest/gtest.h>

#include "control/interaction/ElementInteraction.h"  // for HandleRole
#include "control/tools/SelectionHandles.h"

using namespace SelectionHandles;

namespace {
bool overlap(const Box& a, const Box& b) {
    return a.x < b.x + b.w && b.x < a.x + a.w && a.y < b.y + b.h && b.y < a.y + a.h;
}
bool inside(const Box& outer, const Box& inner) {
    return inner.x >= outer.x && inner.y >= outer.y && inner.x + inner.w <= outer.x + outer.w &&
           inner.y + inner.h <= outer.y + outer.h;
}
Box centerOf(const Box& b) { return {b.x + b.w / 2, b.y + b.h / 2, 0, 0}; }

constexpr CursorSelectionType ALL[] = {
        CURSOR_SELECTION_TOP_LEFT,     CURSOR_SELECTION_TOP_RIGHT, CURSOR_SELECTION_BOTTOM_LEFT,
        CURSOR_SELECTION_BOTTOM_RIGHT, CURSOR_SELECTION_LEFT,      CURSOR_SELECTION_RIGHT,
        CURSOR_SELECTION_TOP,          CURSOR_SELECTION_BOTTOM,    CURSOR_SELECTION_ROTATE};
}  // namespace

TEST(SelectionHandlesTest, EveryKindExistsOnceAndRoundTripsThroughHitTest) {
    for (double hit: {10., 16., 24.}) {
        const Layout l = computeLayout(100, 200, 400, 500, hit);
        for (auto type: ALL) {
            EXPECT_EQ(std::count_if(l.handles.begin(), l.handles.end(), [&](auto& h) { return h.type == type; }), 1);
            const Handle* h = l.find(type);
            ASSERT_NE(h, nullptr);
            const Box c = centerOf(h->visual);
            EXPECT_EQ(l.hitTest(c.x, c.y), type) << "type " << type << " hit " << hit;
            EXPECT_TRUE(inside(h->hit, h->visual));
        }
    }
}

TEST(SelectionHandlesTest, CornersSitOnTheBoxCornersAndSidesOnTheEdgeMiddles) {
    const Layout l = computeLayout(100, 200, 400, 500, 12);
    auto cx = [&](CursorSelectionType t) { return centerOf(l.find(t)->visual); };
    EXPECT_NEAR(cx(CURSOR_SELECTION_TOP_LEFT).x, 100, 1);
    EXPECT_NEAR(cx(CURSOR_SELECTION_TOP_LEFT).y, 200, 1);
    EXPECT_NEAR(cx(CURSOR_SELECTION_BOTTOM_RIGHT).x, 400, 1);
    EXPECT_NEAR(cx(CURSOR_SELECTION_BOTTOM_RIGHT).y, 500, 1);
    EXPECT_NEAR(cx(CURSOR_SELECTION_TOP).x, 250, 1);
    EXPECT_NEAR(cx(CURSOR_SELECTION_TOP).y, 200, 1);
    EXPECT_NEAR(cx(CURSOR_SELECTION_RIGHT).x, 400, 1);
    EXPECT_NEAR(cx(CURSOR_SELECTION_RIGHT).y, 350, 1);
    // rotate: above the top edge, centered
    EXPECT_LT(cx(CURSOR_SELECTION_ROTATE).y, 200 - Metrics::ROTATE_STEM);
    EXPECT_NEAR(cx(CURSOR_SELECTION_ROTATE).x, 250, 1);
}

TEST(SelectionHandlesTest, ThereIsNoDeleteButton) {
    // Outside the top right corner, where the delete button used to be: nothing to press
    const Layout l = computeLayout(100, 200, 400, 500, 16);
    for (const Handle& h: l.handles) {
        EXPECT_TRUE(h.role == Role::Resize || h.role == Role::Rotate);
    }
    EXPECT_EQ(l.hitTest(400 + 16, 200 - 16), CURSOR_SELECTION_NONE);
    EXPECT_EQ(l.hitTest(100 - 16, 200 - 16), CURSOR_SELECTION_NONE);
}

TEST(SelectionHandlesTest, SideHandlesHideOnShortEdgesButStayGrabbable) {
    const Layout tiny = computeLayout(0, 0, 20, 20, 10);
    const Layout big = computeLayout(0, 0, 200, 200, 10);
    for (auto t: {CURSOR_SELECTION_TOP, CURSOR_SELECTION_BOTTOM, CURSOR_SELECTION_LEFT, CURSOR_SELECTION_RIGHT}) {
        EXPECT_FALSE(tiny.find(t)->visible);
        EXPECT_TRUE(big.find(t)->visible);
    }
    EXPECT_EQ(tiny.hitTest(10, 0), CURSOR_SELECTION_TOP);
    // visible handles never overlap each other visually
    for (const Layout* l: {&tiny, &big}) {
        for (auto& a: l->handles) {
            for (auto& b: l->handles) {
                if (&a != &b && a.visible && b.visible) {
                    EXPECT_FALSE(overlap(a.visual, b.visual));
                }
            }
        }
    }
}

TEST(SelectionHandlesTest, RotateHandleNeverTouchesResizeHitAreasEvenOnSmallBoxes) {
    for (double hit: {10., 12., 16., 20., 24.}) {
        // the smallest box EditSelection creates is 2 * hit wide and high
        const Layout l = computeLayout(50, 50, 50 + 2 * hit, 50 + 2 * hit, hit);
        const Handle* rotate = l.find(CURSOR_SELECTION_ROTATE);
        EXPECT_GE(rotate->hit.w, hit);  // generous target, at least the button size setting
        for (auto& r: l.handles) {
            if (r.role == Role::Resize) {
                EXPECT_FALSE(overlap(rotate->hit, r.hit)) << "hit " << hit << " vs " << r.type;
            }
        }
        // Every drawn resize handle is grabbable at its center
        for (auto& r: l.handles) {
            if (r.role == Role::Resize && r.visible) {
                EXPECT_EQ(l.hitTest(centerOf(r.visual).x, centerOf(r.visual).y), r.type) << "hit " << hit;
            }
        }
    }
}

TEST(SelectionHandlesTest, MirroredBoxKeepsCornerTypesOnTheirStoredCorner) {
    // x1 right of x2: TOP_LEFT stays on the (x1, y1) corner, as scaling expects
    const Layout l = computeLayout(400, 200, 100, 500, 12);
    EXPECT_NEAR(centerOf(l.find(CURSOR_SELECTION_TOP_LEFT)->visual).x, 400, 1);
    EXPECT_EQ(l.box.x, 100);
    EXPECT_EQ(l.box.w, 300);
    EXPECT_EQ(l.hitTest(100, 500), CURSOR_SELECTION_BOTTOM_RIGHT);
}

TEST(SelectionHandlesTest, ExtentCoversEverythingDrawnAndGrabbable) {
    const Layout l = computeLayout(100, 200, 400, 500, 16);
    EXPECT_TRUE(inside(l.extent, l.box));
    for (auto& h: l.handles) {
        EXPECT_TRUE(inside(l.extent, h.visual));
        EXPECT_TRUE(inside(l.extent, h.hit));
    }
    EXPECT_LE(l.extent.y, l.stemToY);
}

TEST(SelectionHandlesTest, HandlesLookHasNoHandleOfItsOwn) {
    // The Handles look: no resize or rotate handle (the element's dots are its own), so nothing to hit in the layout
    const Layout l = computeHandlesLayout(100, 200, 400, 500);
    EXPECT_TRUE(l.handles.empty());
    EXPECT_EQ(l.hitTest(100, 200), CURSOR_SELECTION_NONE) << "no corner handle";
    EXPECT_EQ(l.hitTest(400 + 16, 200 - 16), CURSOR_SELECTION_NONE) << "no delete button";
    EXPECT_EQ(l.find(CURSOR_SELECTION_ROTATE), nullptr);

    // The extent covers an element handle dot on the box's edge, with the halo of a dragged one
    EXPECT_TRUE(inside(l.extent, l.box));
    const double r = Metrics::DRAG_HALO_DIAMETER / 2 + Metrics::DOT_RING;
    EXPECT_TRUE(inside(l.extent, Box{100 - r, 500 - r, 2 * r, 2 * r}));
}

TEST(SelectionHandlesTest, DotSizesAndStates) {
    using xoj::interaction::HandleRole;
    EXPECT_DOUBLE_EQ(handleDotDiameter(HandleRole::Endpoint), 16);
    EXPECT_DOUBLE_EQ(handleDotDiameter(HandleRole::Endpoint, DotState::Hovered), 18);
    EXPECT_DOUBLE_EQ(handleDotDiameter(HandleRole::Endpoint, DotState::Dragged), 20);
    EXPECT_GE(handleDotDiameter(HandleRole::Midpoint), 10);
    EXPECT_LE(handleDotDiameter(HandleRole::Midpoint, DotState::Hovered), 12);
    EXPECT_GT(Metrics::DRAG_HALO_DIAMETER, handleDotDiameter(HandleRole::Endpoint, DotState::Dragged));
}
