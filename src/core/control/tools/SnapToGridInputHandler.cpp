#include "SnapToGridInputHandler.h"

#include "control/settings/Settings.h"
#include "model/BackgroundConfig.h"  // for BackgroundConfig
#include "model/Snapping.h"
#include "model/XojPage.h"                // for XojPage
#include "view/background/PagePattern.h"  // for findPagePattern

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
    if (alt != settings->isSnapGrid()) {
        return Snapping::snapVertically(y, settings->getSnapGridSize(), settings->getSnapGridTolerance(),
                                        grid().yOffset);
    }
    return y;
}

double SnapToGridInputHandler::snapHorizontally(double x, bool alt) const {
    if (alt != settings->isSnapGrid()) {
        return Snapping::snapHorizontally(x, settings->getSnapGridSize(), settings->getSnapGridTolerance(),
                                          grid().xOffset);
    }
    return x;
}

Point SnapToGridInputHandler::snapToGrid(Point const& pos, bool alt) const {
    if (alt == settings->isSnapGrid()) {
        return pos;
    }
    const auto points = grid();
    const double size = settings->getSnapGridSize();
    const auto [xStep, yStep] = points.step.value_or(std::pair{size, size});
    return Snapping::snapToGrid(pos, xStep, yStep, settings->getSnapGridTolerance(), points.xOffset, points.yOffset);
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
