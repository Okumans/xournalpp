/*
 * Xournal++
 *
 * A ninth page pattern, which exists in the tests only: dots on the corners of hexagons. All it takes to be drawn,
 * snapped to, saved, loaded, exported, offered in the menu and set from Lua is this class and one registration.
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cmath>
#include <memory>
#include <string>

#include <cairo.h>

#include "model/BackgroundConfig.h"
#include "util/Color.h"
#include "view/background/PagePattern.h"

namespace xoj::test {

class HexDotsPattern final: public xoj::view::PagePattern {
public:
    static constexpr const char* ID = "hexdots";
    static constexpr double SIDE = 20.0;

    static double side(const BackgroundConfig& config) {
        double s = SIDE;
        config.loadValue("r1", s);
        return s;
    }

    std::string_view id() const override { return ID; }
    std::string name() const override { return "Hexagon dots"; }

    void draw(cairo_t* cr, const xoj::view::PatternArea& area, const BackgroundConfig& config) const override {
        Util::cairo_set_source_rgbi(cr, area.background);
        cairo_paint(cr);
        const double s = side(config);
        const double row = std::sqrt(3.0) / 2.0 * s;
        cairo_set_source_rgb(cr, 0, 0, 0);
        for (int j = 0; j * row <= area.height; ++j) {
            for (int i = 0; i * s / 2 <= area.width; ++i) {
                // Of the triangle lattice of this side, a third is the middle of a hexagon
                if ((i + j) % 2 == 0 && ((i - j) / 2) % 3 != 0) {
                    cairo_new_sub_path(cr);
                    cairo_arc(cr, i * s / 2, j * row, area.lineWidthFactor, 0, 2 * G_PI);
                }
            }
        }
        cairo_fill(cr);
    }

    xoj::view::SnapGrid snapGrid(double width, double height, const BackgroundConfig& config) const override {
        const double s = side(config);
        const double row = std::sqrt(3.0) / 2.0 * s;
        return {xoj::view::SnapLines::every(s / 2, 0.0, 0, static_cast<int>(width / (s / 2))),
                xoj::view::SnapLines::every(row, 0.0, 0, static_cast<int>(height / row))};
    }
};

/// The one line of registration
[[nodiscard]] inline auto registerHexDots() {
    return xoj::view::registerPagePattern(std::make_shared<HexDotsPattern>());
}

}  // namespace xoj::test
