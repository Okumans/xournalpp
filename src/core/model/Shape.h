/*
 * Xournal++
 *
 * A live shape (rectangle, diamond, ellipse, line, arrow) on the document
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <memory>  // for unique_ptr
#include <mutex>   // for mutex
#include <vector>  // for vector

#include "util/Color.h"  // for Color
#include "util/Point.h"  // for Point

#include "AudioContent.h"   // for AudioContent
#include "Element.h"        // for Element, ElementPtr
#include "ShapeGeometry.h"  // for Frame, OutlinePath
#include "ShapeTypes.h"     // for ShapeKind, ShapeStyle, ShapeId

class ObjectInputStream;
class ObjectOutputStream;
class ShapeContainer;

class Shape: public Element, public AudioContent {
public:
    /// Rectangle, empty. Used by deserialisation and the loader
    Shape();
    Shape(const Shape& other);
    Shape& operator=(const Shape&) = delete;
    ~Shape() override = default;

    /// Both factories assign a fresh id
    static auto makeClosed(ShapeKind kind, const xoj::shape::Frame& frame, Color color, const ShapeStyle& style)
            -> std::unique_ptr<Shape>;
    static auto makeLinear(ShapeKind kind, std::vector<xoj::util::Point<double>> pts, Color color,
                           const ShapeStyle& style) -> std::unique_ptr<Shape>;

    ShapeKind getKind() const;
    bool isClosed() const;

    ShapeId getId() const;
    void setId(ShapeId id);

    const xoj::shape::Frame& getFrame() const;
    /// Closed shapes only
    void setFrame(const xoj::shape::Frame& frame);

    const std::vector<xoj::util::Point<double>>& getPoints() const;
    /// Linear shapes only
    void setPoints(std::vector<xoj::util::Point<double>> pts);

    const ShapeStyle& getStyle() const;
    void setStyle(const ShapeStyle& style);

    void setColor(Color color) override;

    using OutlinePtr = std::shared_ptr<const std::vector<xoj::shape::OutlinePath>>;
    /// Immutable snapshot, cached and rebuilt lazily after any setter. Safe to keep and iterate while the shape
    /// changes.
    auto getOutline() const -> OutlinePtr;

    const xoj::util::Point<double>& getOrigin() const override;

    void move(double dx, double dy) override;
    void scale(double x0, double y0, double fx, double fy, double rotation, bool restoreLineWidth) override;
    void rotate(double x0, double y0, double th) override;

    double distanceTo(double x, double y) const override;
    bool isInSelection(ShapeContainer* container) const override;

    auto clone() const -> ElementPtr override;

    void serialize(ObjectOutputStream& out) const override;
    void readSerialized(ObjectInputStream& in) override;

protected:
    void calcSize() const override;

private:
    void invalidate();

    ShapeId id = 0;
    ShapeKind kind = ShapeKind::Rectangle;
    xoj::shape::Frame frame{};
    std::vector<xoj::util::Point<double>> points{};
    ShapeStyle style{};

    mutable std::mutex outlineMutex;
    mutable OutlinePtr outline;
};
