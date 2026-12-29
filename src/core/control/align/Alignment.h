/*
 * Xournal++
 *
 * Lining up selected elements: which of them move as one, and how far each has to go. No GTK, no document changes.
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstddef>   // for size_t
#include <optional>  // for optional
#include <span>      // for span
#include <vector>    // for vector

#include "util/Rectangle.h"  // for Rectangle

class Element;

namespace xoj::align {

/// The order is that of the targets of win.align-selection
enum class AlignEdge { LEFT, CENTER, RIGHT, TOP, MIDDLE, BOTTOM, BOTH };

/// What the units are lined up with; the order is that of the targets of win.align-to
enum class AlignTo { SELECTION, CHOSEN, PAGE };

/// The order is that of the targets of win.space-selection
enum class SpaceAxis { ACROSS, DOWN };

/// Something which moves as a whole: an element, or strokes of one handwriting (later a group)
struct AlignUnit {
    std::vector<Element*> elements;
    xoj::util::Rectangle<double> bounds;
    bool movable = true;  ///< false: it counts, but stays
};

struct Move {
    size_t unit;
    double dx, dy;
};

/// Strokes of one kind whose boxes are less than this far apart are one unit, in points
constexpr double HANDWRITING_GAP = 16.0;

/// Which of the elements move together. The only place which knows what a unit is. In the order of the first element of
/// each unit. The caller holds the document lock.
std::vector<AlignUnit> unitsOf(std::span<Element* const> selected, double handwritingGap = HANDWRITING_GAP);

/// The units row by row, each from left to right. A row are those whose middle lies above the lower edge of its first
/// one
std::vector<size_t> readingOrder(std::span<const AlignUnit> units);

/// The box around all units, nothing if there is none
std::optional<xoj::util::Rectangle<double>> boundsOf(std::span<const AlignUnit> units);

/**
 * How the units have to move so that their edge or centre lies on that of the target. Units which are there already,
 * which cannot move, and the one which stays are left out.
 */
std::vector<Move> align(std::span<const AlignUnit> units, AlignEdge edge, const xoj::util::Rectangle<double>& target,
                        std::optional<size_t> stays = std::nullopt);

/// Whether there is anything between two outer units: it takes three which can move
bool canSpaceEvenly(std::span<const AlignUnit> units);

/**
 * How the units have to move so that the gaps between their boxes are equal. The two outermost stay; with too little
 * room between them all overlap by the same amount. Units which cannot move (marks on PDF text) belong to the page
 * below: they do not count, so that the gaps between the others are equal wherever the marks are.
 */
std::vector<Move> spaceEvenly(std::span<const AlignUnit> units, SpaceAxis axis);

}  // namespace xoj::align
