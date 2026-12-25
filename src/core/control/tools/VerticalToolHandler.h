/*
 * Xournal++
 *
 * Vertical Space tool
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstddef>   // for ptrdiff_t
#include <memory>    // for unique_ptr
#include <unordered_map>
#include <vector>    // for vector

#include <cairo.h>  // for cairo_surface_t, cairo_t

#include "model/ElementContainer.h"  // for ElementContainer
#include "model/ElementHolder.h"     // for ElementHolder
#include "model/OverlayBase.h"
#include "model/PageRef.h"  // for PageRef
#include "util/Range.h"

#include "InputHandler.h"            // for InputHandler
#include "SnapToGridInputHandler.h"  // for SnapToGridInputHandler

class Element;
class Layer;
class MoveUndoAction;
class Control;
struct KeyEvent;

using ElementPtr = std::unique_ptr<Element>;

namespace xoj::view {
class OverlayView;
class Repaintable;
class VerticalToolView;
};  // namespace xoj::view

namespace xoj::util {
template <class T>
class DispatchPool;
};  // namespace xoj::util

/**
 * Handler class for the Vertical Spacing tool.
 */
class VerticalToolHandler: public ElementContainer, public InputHandler, public ElementHolder {
public:
    VerticalToolHandler(Control* control, const PageRef& page);
    ~VerticalToolHandler() override;
    VerticalToolHandler(VerticalToolHandler&) = delete;
    VerticalToolHandler& operator=(VerticalToolHandler&) = delete;
    VerticalToolHandler(VerticalToolHandler&&) = delete;
    VerticalToolHandler&& operator=(VerticalToolHandler&&) = delete;

    /**
     * Starts the spacing at the pressed height. With Control held down, what lies above it is moved instead of what
     * lies below.
     */
    void onButtonPressEvent(const PositionInputData& pos, double zoom) override;
    bool onMotionNotifyEvent(const PositionInputData& pos, double zoom) override;
    /// Moves the elements, as one undo step
    void onButtonReleaseEvent(const PositionInputData& pos, double zoom) override;
    /// A cancelled sequence keeps the move made so far
    void onSequenceCancelEvent() override;
    void onButtonDoublePressEvent(const PositionInputData&, double) override {}
    bool onKeyPressEvent(const KeyEvent& event) override;
    bool onKeyReleaseEvent(const KeyEvent& event) override;
    /// Gives the adopted elements back to their places in the layer, unmoved
    bool abandon() override;
    bool holdsElements() const override { return true; }
    /// The adopted elements where they were: they are only moved when the drag ends
    InsertionOrder copyHeldElements(const Layer* layer) const override;

    std::unique_ptr<xoj::view::OverlayView> createView(xoj::view::Repaintable* parent) const override;

    void forEachElement(std::function<void(const Element*)> f) const override;

    enum class Side {
        /** elements above the reference line */
        Above = -1,
        /** elements below the reference line */
        Below = 1,
    };

    inline double getStartY() const { return startY; }
    inline double getEndY() const { return endY; }
    inline Side getSide() const { return spacingSide; }
    double getPageWidth() const;

    inline auto getViewPool() const -> std::shared_ptr<xoj::util::DispatchPool<xoj::view::VerticalToolView>> {
        return viewPool;
    }

private:
    /// Moves the adopted elements to where the pointer is and returns that as an undo step (nullptr: nothing moved)
    std::unique_ptr<MoveUndoAction> finalize();
    /// finalize() into the undo stack
    void commit();

    /**
     * Returns a vector of pointers to the elements we have adopted
     * This function copies the element ptrs into a new vector
     */
    auto refElements() const -> std::vector<Element*>;
    /**
     * Clear the currently moved elements, and then select all elements
     * above/below startY (depending on the side) to use for the spacing.
     * Lastly, redraw the elements to the buffer.
     */
    void adoptElements(Side side);

    /// The depth each element of the layer had when the drag started
    auto depths() const -> std::unordered_map<const Element*, ptrdiff_t>;

    /// Puts the adopted elements back on the layer, each at the depth it had. The document must be locked
    void returnElements();

    /**
     * @brief Get the bounding range of the collection of elements we have adopted
     * @return The returned range may be empty if no elements have been adopted
     */
    Range computeElementsBoundingBox() const;


    Layer* layer = nullptr;
    std::vector<ElementPtr> elements;
    std::vector<const Element*> orderBefore;  ///< of the layer, to restore it on cancel
    /**
     * @brief Stores the smallest box containing all the adopted elements.
     *     Used to only refresh the part of the screen that needs refreshing.
     */
    Range ownedElementsOriginalBoundingBox;

    double startY = 0;
    double endY = 0;

    /**
     * Indicates whether to move elements above or below the anchor line.
     */
    Side spacingSide = Side::Below;

    /**
     * The handler for snapping points
     */
    SnapToGridInputHandler snappingHandler;

    std::shared_ptr<xoj::util::DispatchPool<xoj::view::VerticalToolView>> viewPool;
};
