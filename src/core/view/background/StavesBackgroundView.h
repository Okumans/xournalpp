/*
 * Xournal++
 *
 * Class for staves backgrounds
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cairo.h>  // for cairo_t

#include "util/Color.h"  // for Color

#include "OneColorBackgroundView.h"  // for OneColorBackgroundView
#include "SnapGrid.h"                // for SnapGrid

class BackgroundConfig;

namespace xoj::view {
class StavesBackgroundView: public OneColorBackgroundView {
public:
    StavesBackgroundView(double pageWidth, double pageHeight, Color backgroundColor, const BackgroundConfig& config);
    virtual ~StavesBackgroundView() = default;

    virtual void draw(cairo_t* cr) const override;

    /**
     * The lines of the staves and the middles of the spaces between them, and the bars which close each stave. A note
     * head is as high as a space: its upper edge lies on a line in a space, and in the middle of a space on a line.
     */
    SnapGrid snapGrid() const;

private:
    /// Of one stave to the next
    double distanceOfStaves() const;

protected:
    constexpr static Color DEFAULT_LINE_COLOR = Colors::black;
    constexpr static Color ALT_DEFAULT_LINE_COLOR = Colors::white;
    constexpr static double DEFAULT_LINE_WIDTH = 0.5;

    constexpr static double HEADER_SIZE = 80.0;
    constexpr static double FOOTER_SIZE = 60.0;
    constexpr static double MARGIN = 50.0;
    constexpr static double STAVES_SPACING = 40.0;  // Between two staves
    constexpr static double LINES_SPACING = 5.0;    // Between two lines within a staff
};
};  // namespace xoj::view
