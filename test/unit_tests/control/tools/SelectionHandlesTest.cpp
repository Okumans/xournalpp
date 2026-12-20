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

constexpr CursorSelectionType ALL[] = {CURSOR_SELECTION_TOP_LEFT,    CURSOR_SELECTION_TOP_RIGHT,
                                       CURSOR_SELECTION_BOTTOM_LEFT, CURSOR_SELECTION_BOTTOM_RIGHT,
                                       CURSOR_SELECTION_LEFT,        CURSOR_SELECTION_RIGHT,
                                       CURSOR_SELECTION_TOP,         CURSOR_SELECTION_BOTTOM,
                                       CURSOR_SELECTION_ROTATE,      CURSOR_SELECTION_DELETE};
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
    // rotate: above the top edge, centered; delete: outside the top right corner
    EXPECT_LT(cx(CURSOR_SELECTION_ROTATE).y, 200 - Metrics::ROTATE_STEM);
    EXPECT_NEAR(cx(CURSOR_SELECTION_ROTATE).x, 250, 1);
    EXPECT_GT(cx(CURSOR_SELECTION_DELETE).x, 400);
    EXPECT_LT(cx(CURSOR_SELECTION_DELETE).y, 200);
}

TEST(SelectionHandlesTest, DeleteStaysAtTheCornerWhateverTheButtonSize) {
    for (double hit: {10., 20., 40.}) {
        const Layout l = computeLayout(100, 200, 400, 500, hit);
        const auto c = centerOf(l.find(CURSOR_SELECTION_DELETE)->visual);
        EXPECT_NEAR(c.x, 400 + Metrics::DELETE_OFFSET, 1) << hit;
        EXPECT_NEAR(c.y, 200 - Metrics::DELETE_OFFSET, 1) << hit;
    }
}

TEST(SelectionHandlesTest, DeleteMovesToTheLeftWhenTheViewIsTooNarrow) {
    const Layout roomy = computeLayout(100, 200, 400, 500, 12, 1000);
    const Layout tight = computeLayout(100, 200, 400, 500, 12, 405);
    EXPECT_GT(centerOf(roomy.find(CURSOR_SELECTION_DELETE)->visual).x, 400);
    EXPECT_LT(centerOf(tight.find(CURSOR_SELECTION_DELETE)->visual).x, 100);
    EXPECT_EQ(tight.hitTest(centerOf(tight.find(CURSOR_SELECTION_DELETE)->visual).x, 200 - 20),
              CURSOR_SELECTION_DELETE);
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

TEST(SelectionHandlesTest, ActionHandlesNeverTouchResizeHitAreasEvenOnSmallBoxes) {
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
        // Delete stays next to its corner and never covers a drawn handle: every corner is grabbable at its center
        const Handle* del = l.find(CURSOR_SELECTION_DELETE);
        EXPECT_GE(del->hit.w, Metrics::DELETE_DIAMETER);
        for (auto& r: l.handles) {
            if (r.role == Role::Resize && r.visible) {
                EXPECT_FALSE(overlap(del->hit, r.visual)) << "hit " << hit << " vs " << r.type;
                EXPECT_EQ(l.hitTest(centerOf(r.visual).x, centerOf(r.visual).y), r.type) << "hit " << hit;
            }
        }
        EXPECT_FALSE(overlap(l.find(CURSOR_SELECTION_ROTATE)->hit, l.find(CURSOR_SELECTION_DELETE)->hit));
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
    for (double viewWidth: {100., 1000.}) {
        const Layout l = computeLayout(100, 200, 400, 500, 16, viewWidth);
        EXPECT_TRUE(inside(l.extent, l.box));
        for (auto& h: l.handles) {
            EXPECT_TRUE(inside(l.extent, h.visual));
            EXPECT_TRUE(inside(l.extent, h.hit));
        }
        EXPECT_LE(l.extent.y, l.stemToY);
    }
}

TEST(SelectionHandlesTest, HandlesLookLaysOutOnlyTheDeleteButton) {
    // The Handles look: no resize or rotate handles; the delete button sits where the Frame look puts it
    const Layout frame = computeLayout(100, 200, 400, 500, 16);
    const Layout l = computeHandlesLayout(100, 200, 400, 500, 16);
    ASSERT_EQ(l.handles.size(), 1U);
    EXPECT_EQ(l.handles[0].type, CURSOR_SELECTION_DELETE);
    const Handle* del = frame.find(CURSOR_SELECTION_DELETE);
    ASSERT_NE(del, nullptr);
    EXPECT_DOUBLE_EQ(l.handles[0].visual.x, del->visual.x);
    EXPECT_DOUBLE_EQ(l.handles[0].visual.y, del->visual.y);
    EXPECT_EQ(l.hitTest(100, 200), CURSOR_SELECTION_NONE) << "no corner handle";
    EXPECT_EQ(l.find(CURSOR_SELECTION_ROTATE), nullptr);

    // The extent covers the delete button and an element handle dot on the box's edge
    EXPECT_TRUE(inside(l.extent, l.handles[0].hit));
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
