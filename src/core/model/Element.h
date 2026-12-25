/*
 * Xournal++
 *
 * An element on the Document
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <atomic>  // for atomic
#include <cstddef>  // for ptrdiff_t
#include <functional>  // for function
#include <memory>      // for unique_ptr
#include <mutex>    // for mutex
#include <optional>  // for optional
#include <vector>   // for vector

#include <gdk/gdk.h>  // for GdkRectangle

#include "util/Color.h"                     // for Color
#include "util/Rectangle.h"                 // for Rectangle
#include "util/serializing/Serializable.h"  // for Serializable

#include "Extras.h"      // for Extras
#include "LinkTarget.h"  // for LinkTargetPtr
#include "ShapeTypes.h"  // for ShapeId

class ObjectInputStream;
class ObjectOutputStream;

namespace xoj::util {
template <class T>
struct Point;
};

enum ElementType { ELEMENT_STROKE = 1, ELEMENT_IMAGE, ELEMENT_TEXIMAGE, ELEMENT_TEXT, ELEMENT_LINK, ELEMENT_SHAPE };

class ShapeContainer {
public:
    virtual bool contains(double x, double y) const = 0;

    virtual ~ShapeContainer() = default;
};

class Element;
using ElementPtr = std::unique_ptr<Element>;

class Element: public Serializable {
protected:
    Element(ElementType type);
    Element(const Element& other);
    Element& operator=(const Element& other);
    Element(Element&& other) noexcept;
    Element& operator=(Element&& other) noexcept;

public:
    ~Element() override = default;

    using Index = std::ptrdiff_t;
    static constexpr auto InvalidIndex = static_cast<Index>(-1);

public:
    ElementType getType() const;

    virtual const xoj::util::Point<double>& getOrigin() const = 0;

    virtual void move(double dx, double dy) = 0;
    virtual void scale(double x0, double y0, double fx, double fy, double rotation, bool restoreLineWidth) = 0;
    virtual void rotate(double x0, double y0, double th) = 0;

    /// Scales everything about the origin of the page, line widths, dashes and text included, as if the page itself
    /// became larger or smaller
    virtual void scaleWithPage(double factor);

    using GeometryRestorer = std::function<void()>;
    /// What puts back exactly (rather than by calculating backwards) all that the functions above change. It refers to
    /// this element, and can be called any number of times.
    [[nodiscard]] virtual auto rememberGeometry() -> GeometryRestorer = 0;

    virtual void setColor(Color color);
    Color getColor() const;

    /// Where a click on the element leads; nullptr if it is not a link
    const LinkTargetPtr& getLink() const;
    void setLink(LinkTargetPtr target);

    /// Whether the element, or a part of it (words of its text), is a link
    virtual bool hasLinks() const;
    /// Removes the links `keep` returns false for, those of parts too
    virtual void keepLinks(const std::function<bool(const LinkTarget&)>& keep);

    /// What the file said about this element that this version does not understand
    const xoj::Extras& getExtras() const { return extras; }
    void setExtras(xoj::Extras value) { extras = std::move(value); }

    const xoj::util::Rectangle<double>& getSnappedBounds() const;

    const xoj::util::Rectangle<double>& getBoundingBox() const;

    /// Bounds used for selection, which may be tighter than the redraw bounds.
    virtual xoj::util::Rectangle<double> getSelectionBounds() const { return getBoundingBox(); }

    /// Returns true if the element's bounding box intersects the given rectangle, in Page coordinates
    bool intersectsArea(double x, double y, double width, double height) const;
    /// Returns the distance between the element "as drawn" and the point (x,y), in Page coordinates
    virtual double distanceTo(double x, double y) const = 0;
    bool hasBoundingBoxContaining(double x, double y) const;

    /// Unique id used as a target of arrow/line bindings, or 0 if this element is not bindable.
    virtual ShapeId getBindingId() const { return 0; }
    virtual void setBindingId(ShapeId) {}

    virtual bool isInSelection(ShapeContainer* container) const = 0;
    /**
     * Take 1:1 copy of this element
     */
    virtual auto clone() const -> ElementPtr = 0;

    void serialize(ObjectOutputStream& out) const override;
    void readSerialized(ObjectInputStream& in) override;

private:
protected:
    void ensureSizeCalculated() const;
    virtual void calcSize() const = 0;

    /// The one way to take over what calcSize() of `other` has cached, as a render job may be calculating it just
    /// now. `also` copies what the subclass caches beyond the bounds, under the same mutex
    template <class Also>
    void copyCachedSize(const Element& other, Also&& also) {
        std::lock_guard lock(other.sizeMutex);
        copyBoundsLocked(other);
        also();
    }
    void copyCachedSize(const Element& other) {
        copyCachedSize(other, [] {});
    }

private:
    void copyBoundsLocked(const Element& other) {
        this->sizeCalculated.store(other.sizeCalculated.load(std::memory_order_acquire), std::memory_order_relaxed);
        this->boundingBox = other.boundingBox;
        this->snappedBounds = other.snappedBounds;
    }

protected:
    /// Whether the size has been calculated or not
    mutable std::atomic<bool> sizeCalculated{false};

    /// Serializes lazy bounds calculation across threads holding Document::lock_shared()
    mutable std::mutex sizeMutex;

    /// Rectangular area containing the element as drawn
    mutable xoj::util::Rectangle<double> boundingBox{};

    /// The position and dimensions on the screen used for snapping
    mutable xoj::util::Rectangle<double> snappedBounds{};

private:
    /// Type of this element
    ElementType type;

    /// The color in RGB format
    Color color{0U};

    LinkTargetPtr link;

    xoj::Extras extras;
};

namespace xoj {

/// The link all of the elements have (nullptr if none of them has one), or nothing if they differ
auto commonLink(const std::vector<const Element*>& elements) -> std::optional<LinkTargetPtr>;

auto refElementContainer(const std::vector<ElementPtr>& elements) -> std::vector<Element*>;

}  // namespace xoj
