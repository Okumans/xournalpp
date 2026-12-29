/*
 * Xournal++
 *
 * Made-up handwriting for tests: letters as short pen strokes, in words and lines
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <algorithm>  // for max
#include <cmath>      // for sin, cos
#include <memory>     // for make_unique, unique_ptr
#include <random>     // for mt19937
#include <vector>     // for vector

#include "model/Point.h"   // for Point
#include "model/Stroke.h"  // for Stroke

namespace xoj::test {

/// Printed lower case writing with an x-height of `size`, in points: letters are 0.4 to 0.7 of it wide and 0.15 to
/// 0.35 apart, words 0.8 to 1.3; some letters reach up or down by 0.6, some have a dot
class Handwriting {
public:
    explicit Handwriting(double size, unsigned seed = 1): size(size), random(seed) {}

    /// Writes a line with the baseline at y, from x on
    void line(double x, double y, int words, int letters = 5) {
        for (int w = 0; w < words; ++w) {
            for (int l = 0; l < letters; ++l) {
                const double width = between(0.4, 0.7) * size;
                letter(x, y, width);
                x += width + between(0.15, 0.35) * size;
            }
            x += between(0.6, 1.0) * size;  // Together with the letter space
        }
    }

    std::vector<std::unique_ptr<Stroke>> strokes;

private:
    double between(double a, double b) { return std::uniform_real_distribution<double>(a, b)(random); }

    void letter(double x, double y, double width) {
        const double kind = between(0, 1);
        const double top = y - size * (kind < 0.2 ? 1.6 : 1.0);
        const double bottom = y + size * (kind > 0.85 ? 0.6 : 0.0);
        add({{x + width, top}, {x, top + 0.3 * (bottom - top)}, {x, bottom}, {x + width, y}});
        if (kind > 0.75 && kind <= 0.85) {  // a dot
            add({{x + width / 2, top - 0.35 * size}, {x + width / 2 + 0.05 * size, top - 0.3 * size}});
        }
    }

    void add(const std::vector<std::pair<double, double>>& points) {
        auto s = std::make_unique<Stroke>();
        s->setToolType(StrokeTool::PEN);
        s->setWidth(1.41);
        for (auto [x, y]: points) {
            s->addPoint(Point(x, y));
        }
        strokes.push_back(std::move(s));
    }

    const double size;
    std::mt19937 random;
};

}  // namespace xoj::test
