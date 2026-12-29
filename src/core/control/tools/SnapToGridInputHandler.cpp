#include "SnapToGridInputHandler.h"

#include <algorithm>  // for lower_bound
#include <cmath>      // for abs, hypot, remainder
#include <cstddef>    // for size_t
#include <limits>     // for numeric_limits

#include "control/settings/Settings.h"
#include "model/BackgroundConfig.h"  // for BackgroundConfig
#include "model/Snapping.h"
#include "model/XojPage.h"                // for XojPage
#include "view/background/PagePattern.h"  // for findPagePattern

namespace {

/// The index of the line which is nearest to v; there is at least one
std::ptrdiff_t nearestIndex(const std::vector<double>& lines, double v) {
    auto it = std::lower_bound(lines.begin(), lines.end(), v);
    if (it == lines.end() || (it != lines.begin() && v - *(it - 1) < *it - v)) {
        --it;
    }
    return it - lines.begin();
}

struct Line {
    double at;
    double spacing;  ///< of which the tolerance is a share
};

/// The line which the pen may snap to in one direction: of the paper, or of the grid of the settings
Line nearestLine(const xoj::view::SnapLines& lines, double v, double gridSize, double tolerance) {
    if (!lines.at.empty()) {
        const double line = lines.at[static_cast<size_t>(nearestIndex(lines.at, v))];
        if (lines.spacing) {
            return {line, *lines.spacing};
        }
        if (std::abs(line - v) < tolerance * gridSize / 2.0) {
            return {line, gridSize};  // A single line goes before the grid
        }
    }
    return {v - std::remainder(v, gridSize), gridSize};
}

/// Whether the paper has lines in this direction, not only the grid of the settings with a single line on it
bool hasLines(const xoj::view::SnapLines& lines) { return lines.spacing && !lines.at.empty(); }

/// Above, below or between the lines of the paper: none within half their spacing
bool isBesideLines(const xoj::view::SnapLines& lines, double v) {
    return hasLines(lines) &&
           std::abs(lines.at[static_cast<size_t>(nearestIndex(lines.at, v))] - v) > *lines.spacing / 2.0;
}

/// The nearest corner of a lattice of triangles (SnapGrid::staggered): beside the nearest lines, or one line further
Point nearestCorner(const xoj::view::SnapGrid& grid, const Point& pos) {
    const auto column = nearestIndex(grid.x.at, pos.x);
    const auto row = nearestIndex(grid.y.at, pos.y);
    Point res = pos;
    double best = std::numeric_limits<double>::max();
    for (auto i = column - 1; i <= column + 1; ++i) {
        for (auto j = row - 1; j <= row + 1; ++j) {
            if (i < 0 || j < 0 || i >= std::ssize(grid.x.at) || j >= std::ssize(grid.y.at) || (i + j) % 2 == 0) {
                continue;
            }
            const Point corner(grid.x.at[static_cast<size_t>(i)], grid.y.at[static_cast<size_t>(j)], pos.z);
            if (const double d = std::hypot(corner.x - pos.x, corner.y - pos.y); d < best) {
                best = d;
                res = corner;
            }
        }
    }
    return res;
}

}  // namespace

SnapToGridInputHandler::SnapToGridInputHandler(const Settings* settings): settings(settings), currentPage(nullptr) {}

void SnapToGridInputHandler::setPageRef(PageRef page) { this->currentPage = page; }

xoj::view::SnapGrid SnapToGridInputHandler::grid() const {
    if (!currentPage) {
        return {};
    }
    const PageType type = currentPage->getBackgroundType();
    const auto pattern = xoj::view::findPagePattern(type.id);
    if (!pattern) {
        return {};
    }
    return pattern->snapGrid(currentPage->getWidth(), currentPage->getHeight(), BackgroundConfig(type.config));
}

double SnapToGridInputHandler::snapVertically(double y, bool alt) const {
    if (alt == settings->isSnapGrid()) {
        return y;
    }
    const double tolerance = settings->getSnapGridTolerance();
    const Line line = nearestLine(grid().y, y, settings->getSnapGridSize(), tolerance);
    return std::abs(line.at - y) < tolerance * line.spacing / 2.0 ? line.at : y;
}

double SnapToGridInputHandler::snapHorizontally(double x, bool alt) const {
    if (alt == settings->isSnapGrid()) {
        return x;
    }
    const double tolerance = settings->getSnapGridTolerance();
    const Line line = nearestLine(grid().x, x, settings->getSnapGridSize(), tolerance);
    return std::abs(line.at - x) < tolerance * line.spacing / 2.0 ? line.at : x;
}

Point SnapToGridInputHandler::snapToGrid(Point const& pos, bool alt) const {
    if (alt == settings->isSnapGrid()) {
        return pos;
    }
    const auto lines = grid();
    const double size = settings->getSnapGridSize();
    const double tolerance = settings->getSnapGridTolerance();
    const Line x = nearestLine(lines.x, pos.x, size, tolerance);
    const Line y = nearestLine(lines.y, pos.y, size, tolerance);

    // Where the lines of one direction are far, the direction without lines still has the grid of the settings
    auto alone = [tolerance](const Line& line, double v) {
        return std::abs(line.at - v) < tolerance * line.spacing / 2.0 ? line.at : v;
    };
    if (!hasLines(lines.x) && isBesideLines(lines.y, pos.y)) {
        return Point(alone(x, pos.x), pos.y, pos.z);
    }
    if (!hasLines(lines.y) && isBesideLines(lines.x, pos.x)) {
        return Point(pos.x, alone(y, pos.y), pos.z);
    }

    Point nearest(x.at, y.at, pos.z);
    if (lines.staggered && !lines.x.at.empty() && !lines.y.at.empty()) {
        nearest = nearestCorner(lines, pos);
    }
    // Only snap if within tolerance threshold (fraction of the half-diagonal)
    const double threshold = 0.5 * std::hypot(x.spacing, y.spacing) * tolerance;
    return std::hypot(nearest.x - pos.x, nearest.y - pos.y) < threshold ? nearest : pos;
}

double SnapToGridInputHandler::snapAngle(double radian, bool alt) const {
    if (alt != settings->isSnapRotation()) {
        return Snapping::snapAngle(radian, settings->getSnapRotationTolerance());
    }
    return radian;
}

Point SnapToGridInputHandler::snapRotation(Point const& pos, Point const& center, bool alt) const {
    if (alt != settings->isSnapRotation()) {
        return Snapping::snapRotation(pos, center, settings->getSnapRotationTolerance());
    }
    return pos;
}

Point SnapToGridInputHandler::snap(Point const& pos, Point const& center, bool alt) const {
    Point rotationSnappedPoint{snapRotation(pos, center, alt)};
    return snapToGrid(rotationSnappedPoint, alt);
}
