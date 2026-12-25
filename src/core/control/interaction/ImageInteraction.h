/*
 * Xournal++
 *
 * Select-tool behaviour of images
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include "ElementInteraction.h"

namespace xoj::interaction {

/// Classic hit rule (CLASSIC_PICK_RADIUS, CLASSIC_ACTIVATE_RADIUS); border-band binding; a double-click does nothing.
class ImageInteraction final: public ElementInteraction {
public:
    Hit hitTest(const Element& e, double x, double y, const HitContext& ctx) const override {
        if (ctx.purpose == HitPurpose::Bind) {
            return hitTestBindTarget(e, x, y, ctx, /*wholeInterior=*/false);
        }
        return ElementInteraction::hitTest(e, x, y, ctx);
    }
    std::unique_ptr<xoj::view::LinkLook> linkLook(const Element& e) const override;
};

}  // namespace xoj::interaction
