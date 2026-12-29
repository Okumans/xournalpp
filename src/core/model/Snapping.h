/*
 * Xournal++
 *
 * Snapping methods
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */
#pragma once

#include "Point.h"

namespace Snapping {

/**
 * @brief if the angles distance to a multiple quarter of PI is under a certain tolerance, it returns the latter.
 * Otherwise the original angle.
 * @param radian the angle (in radian)
 * @param tolerance the tolerance as a fraction of M_PI/8 (assumed to be between 0 and 1)
 */
[[nodiscard]] double snapAngle(double radian, double tolerance);

/**
 * @brief Snaps the angle between the horizontal axis and the line between the given point and center
 * and returns the point rotated accordingly
 * @param pos the coordinate of the point
 * @param center the center of rotation
 * @param tolerance the tolerance as a fraction of M_PI/8 (assumed to be between 0 and 1)
 */
[[nodiscard]] Point snapRotation(Point const& pos, Point const& center, double tolerance);

/**
 * @brief For a given point computes the nearest point on a straight line specified by two points lying on it
 * @param pos the given point
 * @param first the first point of the straight line
 * @param second the second point of the straight line
 */
[[nodiscard]] Point projToLine(Point const& pos, Point const& first, Point const& second);

/**
 * @brief Computes the distance from a given point to a line sgement specified by its end points
 * @param pos the given point
 * @param first the first end point of the line segment
 * @param second the second end point of the line segment
 */
[[nodiscard]] double distanceLine(Point const& pos, Point const& first, Point const& second);

}  // namespace Snapping
