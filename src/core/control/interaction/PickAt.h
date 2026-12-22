/*
 * Xournal++
 *
 * The one rule that decides which element a press is on. Every select-tool gesture that picks an element goes through
 * pickAt(): a click or a drag, a double-click on the page, a double-click on an element that is already selected.
 * The elements themselves answer through interactionFor(e).hitTest(); this file only ranks their answers.
 * No GTK.
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstddef>  // for size_t
#include <span>     // for span
#include <vector>   // for vector

#include "model/Layer.h"  // for Layer::Index

#include "ElementInteraction.h"  // for HitContext, ElementHandle
#include "HitResult.h"           // for Hit

class Element;
class XojPage;

namespace xoj::interaction {

/// The elements of one layer (or of a selection) that a press may pick, back to front as they are drawn
struct PickLayer {
    std::vector<const Element*> elements;
    /// The layer's 1-based id on its page, as LayerController::switchToLay takes it; 0 when it is not a page layer
    Layer::Index layerId = 0;
};

/// How close to a handle a press must be, in screen pixels (divided by the zoom for page units)
constexpr double HANDLE_HIT_RADIUS_PX = 12.0;

/// The handles of one element, as ElementInteraction::handles() lists them (page coordinates)
struct HandleSet {
    const Element* element = nullptr;
    std::span<const ElementHandle> handles;
};

struct PickOptions {
    /// When no element has an Outline hit, take the topmost one whose inside holds the press (HitKind::Interior,
    /// asked with HitPurpose::Activate). A double-click does this; a click or a drag never does.
    bool interior = false;
    /// Handles searched before any layer: a press on a handle picks it, whatever lies under it
    std::span<const HandleSet> handles = {};
};

/// What pickAt() found. `element` is null when the press is on nothing.
struct Picked {
    const Element* element = nullptr;
    /// Index of the element's layer in the layers given to pickAt(); 0 for a Handle hit
    std::size_t layer = 0;
    /// Index of the element in that layer's `elements`: its position in the layer for a page layer.
    /// For a Handle hit: the index of the HandleSet in options.handles (hit.handle is the handle in that set).
    std::size_t index = 0;
    Hit hit;

    explicit operator bool() const { return element != nullptr; }
};

/**
 * The element under a press at (x, y), in page coordinates.
 *  - options.handles come first. A handle within HANDLE_HIT_RADIUS_PX / ctx.zoom is a HitKind::Handle hit on its set's
 *    element. Endpoint and Point handles outrank Midpoint handles in range; within one rank the nearest wins (the
 *    first given on a tie). With no handle in range, the layers are searched:
 *  - The layers are searched in the order given, topmost first. The first layer with a hit ends the search.
 *  - In a layer, elements are asked front to back with `ctx`. The nearest Outline hit wins (the one in front on a
 *    tie); a hit at distance 0 wins at once.
 *  - A hit that occludes (an opaque fill) ends the search: what lies behind it cannot be seen, so it cannot be picked.
 *  - With options.interior and no Outline hit, the topmost Interior hit wins (asked with HitPurpose::Activate).
 */
Picked pickAt(std::span<const PickLayer> layers, double x, double y, const HitContext& ctx, PickOptions options = {});

/// The layers a select tool searches, topmost first: the selected layer, or every visible layer for the multi-layer
/// tools. The caller holds the document lock for as long as it uses the result.
std::vector<PickLayer> pickLayers(XojPage& page, bool multiLayer);

}  // namespace xoj::interaction
