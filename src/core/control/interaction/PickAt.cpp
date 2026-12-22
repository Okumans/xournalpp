#include "PickAt.h"

#include <cstddef>  // for size_t

#include "model/Element.h"  // for Element
#include "model/Layer.h"    // for Layer
#include "model/XojPage.h"  // for XojPage
#include "util/Point.h"     // for Point

namespace xoj::interaction {

namespace {
/// Lower ranks win over higher ones when both are in range: a future midpoint never steals an end
int handleRank(HandleRole role) {
    switch (role) {
        case HandleRole::Endpoint:
        case HandleRole::Point:
            return 0;
        case HandleRole::Midpoint:
            return 1;
    }
    return 1;
}

/// The best handle within HANDLE_HIT_RADIUS_PX of the press
Picked handleAt(std::span<const HandleSet> sets, double x, double y, const HitContext& ctx) {
    const double radius = HANDLE_HIT_RADIUS_PX / (ctx.zoom > 0.0 ? ctx.zoom : 1.0);
    const xoj::util::Point<double> press(x, y);
    Picked best;
    int bestRank = 0;
    for (std::size_t s = 0; s < sets.size(); ++s) {
        const auto& handles = sets[s].handles;
        for (std::size_t h = 0; h < handles.size(); ++h) {
            const double d = press.distance(handles[h].pos);
            if (!(d < radius)) {
                continue;
            }
            const int rank = handleRank(handles[h].role);
            if (!best || rank < bestRank || (rank == bestRank && d < best.hit.distance)) {
                Hit hit{HitKind::Handle, d};
                hit.handle = h;
                best = {sets[s].element, 0, s, hit};
                bestRank = rank;
            }
        }
    }
    return best;
}

/// The topmost element whose inside holds the press, searched front to back; an occluding hit ends the search
Picked interiorAt(std::span<const PickLayer> layers, double x, double y, const HitContext& ctx) {
    const HitContext activate{ctx.zoom, ctx.tool, HitPurpose::Activate};
    for (std::size_t l = 0; l < layers.size(); ++l) {
        const auto& elements = layers[l].elements;
        for (std::size_t i = elements.size(); i-- > 0;) {
            const Element& e = *elements[i];
            const Hit hit = interactionFor(e).hitTest(e, x, y, activate);
            if (hit.kind == HitKind::Interior) {
                return {&e, l, i, hit};
            }
            if (hit.occludes) {
                return {};
            }
        }
    }
    return {};
}
}  // namespace

Picked pickAt(std::span<const PickLayer> layers, double x, double y, const HitContext& ctx, PickOptions options) {
    if (!options.handles.empty()) {
        if (Picked handle = handleAt(options.handles, x, y, ctx)) {
            return handle;
        }
    }

    Picked best;
    for (std::size_t l = 0; l < layers.size() && !best; ++l) {
        const auto& elements = layers[l].elements;
        for (std::size_t i = elements.size(); i-- > 0;) {
            const Element& e = *elements[i];
            const Hit hit = interactionFor(e).hitTest(e, x, y, ctx);
            if (hit.isOutline() && hit.distance < best.hit.distance) {
                best = {&e, l, i, hit};
                if (hit.distance == 0.0) {
                    return best;
                }
            }
            if (hit.occludes) {
                return best;
            }
        }
    }
    if (best || !options.interior) {
        return best;
    }
    return interiorAt(layers, x, y, ctx);
}

std::vector<PickLayer> pickLayers(XojPage& page, bool multiLayer) {
    auto elementsOf = [](const Layer& layer, Layer::Index id) {
        PickLayer pick;
        pick.layerId = id;
        const auto view = layer.getElementsView();
        pick.elements.assign(view.begin(), view.end());
        return pick;
    };

    std::vector<PickLayer> result;
    if (page.getLayerCount() == 0) {
        return result;
    }
    if (!multiLayer) {
        // A hidden layer shows nothing to click on, even when it is the selected one
        if (const Layer* layer = page.getSelectedLayer(); layer->isVisible()) {
            result.push_back(elementsOf(*layer, page.getSelectedLayerId()));
        }
        return result;
    }
    const auto layers = page.getLayersView();
    for (std::size_t id = layers.size(); id > 0; --id) {
        const Layer& layer = *layers[id - 1];
        if (layer.isVisible()) {
            result.push_back(elementsOf(layer, id));
        }
    }
    return result;
}

}  // namespace xoj::interaction
