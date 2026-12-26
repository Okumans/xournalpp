/*
 * Xournal++
 *
 * A copy of a stroke shares its points until one of the two changes them
 *
 * @license GNU GPLv2 or later
 */

#include <functional>
#include <vector>

#include <gtest/gtest.h>

#include "model/Point.h"
#include "model/Stroke.h"

namespace {

std::unique_ptr<Stroke> makeStroke() {
    auto stroke = std::make_unique<Stroke>();
    stroke->setWidth(2);
    stroke->addPoint(Point(10, 10, 1));
    stroke->addPoint(Point(20, 30, 2));
    stroke->addPoint(Point(40, 50, Point::NO_PRESSURE));
    return stroke;
}

std::vector<double> numbers(const Stroke& stroke) {
    std::vector<double> result;
    for (const Point& p: stroke.getPointVector()) {
        result.insert(result.end(), {p.x, p.y, p.z});
    }
    return result;
}

TEST(StrokeSharedPoints, aCopyDoesNotDuplicateThePoints) {
    const auto stroke = makeStroke();
    EXPECT_EQ(stroke->cloneStroke()->getPoints(), stroke->getPoints());
}

TEST(StrokeSharedPoints, everyChangeLeavesTheOtherAsItWas) {
    const std::vector<std::pair<const char*, std::function<void(Stroke&)>>> changes = {
            {"addPoint", [](Stroke& s) { s.addPoint(Point(1, 2)); }},
            {"deletePointsFrom", [](Stroke& s) { s.deletePointsFrom(1); }},
            {"setPointVector", [](Stroke& s) { s.setPointVector(std::vector<Point>{Point(1, 2)}, nullptr); }},
            {"move", [](Stroke& s) { s.move(1, 1); }},
            {"rotate", [](Stroke& s) { s.rotate(0, 0, 1); }},
            {"scale", [](Stroke& s) { s.scale(0, 0, 2, 2, 0, false); }},
            {"scalePressure", [](Stroke& s) { s.scalePressure(2); }},
            {"setLastPressure", [](Stroke& s) { s.setLastPressure(7); }},
            {"setSecondToLastPressure", [](Stroke& s) { s.setSecondToLastPressure(7); }},
            {"setPressure", [](Stroke& s) { s.setPressure({7, 8}); }},
    };
    for (const auto& [name, change]: changes) {
        const auto original = makeStroke();
        const auto before = numbers(*original);
        const auto copy = original->cloneStroke();

        change(*copy);
        EXPECT_EQ(numbers(*original), before) << name << " of the copy";
        EXPECT_NE(numbers(*copy), before) << name << " did nothing";

        const auto second = original->cloneStroke();
        change(*original);
        EXPECT_EQ(numbers(*second), before) << name << " of the original";
    }
}

TEST(StrokeSharedPoints, aRestoredGeometryIsNotChangedByLaterEdits) {
    const auto stroke = makeStroke();
    const auto before = numbers(*stroke);
    const auto geometry = stroke->rememberGeometry();
    EXPECT_TRUE(geometry->isOf(*stroke));
    stroke->move(1, 1);
    EXPECT_FALSE(geometry->isOf(*stroke));
    geometry->restore(*stroke);
    EXPECT_TRUE(geometry->isOf(*stroke));
    EXPECT_EQ(numbers(*stroke), before);
    stroke->move(1, 1);
    geometry->restore(*stroke);
    EXPECT_EQ(numbers(*stroke), before) << "the second time";
}

TEST(StrokeSharedPoints, newStrokesDoNotShareWhatIsAddedToThem) {
    Stroke first;
    Stroke second;
    first.addPoint(Point(1, 2));
    EXPECT_EQ(second.getPointCount(), 0U);
}

}  // namespace
