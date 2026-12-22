/*
 * Xournal++
 *
 * Draw a live shape
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <memory>  // for unique_ptr

#include "View.h"  // for ElementView

class Shape;

class xoj::view::ShapeView: public xoj::view::ElementView {
public:
    explicit ShapeView(const Shape* s);
    ~ShapeView() override = default;

    /// Fills the closed shape (if a fill is set), then strokes every outline path in the shape's colour
    void draw(const Context& ctx) const override;

    /// Creates an immutable shape-hugging hover highlight (or nullptr when invisible or outline is empty).
    static std::unique_ptr<HoverHighlight> createHoverHighlight(const Shape& s);

private:
    const Shape* s;
};
