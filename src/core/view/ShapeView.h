/*
 * Xournal++
 *
 * Draw a live shape
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include "View.h"  // for ElementView

class Shape;

class xoj::view::ShapeView: public xoj::view::ElementView {
public:
    explicit ShapeView(const Shape* s);
    ~ShapeView() override = default;

    /// Fills the closed shape (if a fill is set), then strokes every outline path in the shape's colour
    void draw(const Context& ctx) const override;

private:
    const Shape* s;
};
