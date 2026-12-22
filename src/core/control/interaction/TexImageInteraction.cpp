#include "TexImageInteraction.h"

#include "gui/PageView.h"  // for XojPageView

namespace xoj::interaction {

Hit TexImageInteraction::hitTest(const Element& e, double x, double y, const HitContext& ctx) const {
    if (ctx.purpose == HitPurpose::Bind) {
        return hitTestBindTarget(e, x, y, ctx, /*wholeInterior=*/true);
    }
    return ElementInteraction::hitTest(e, x, y, ctx);
}

bool TexImageInteraction::activate(const Element&, const ActivateContext& ctx) const {
    ctx.view.editLatexOnRelease(ctx.pos);
    return true;
}

}  // namespace xoj::interaction
