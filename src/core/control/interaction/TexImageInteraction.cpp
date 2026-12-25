#include "TexImageInteraction.h"

#include <vector>  // for vector

#include "gui/PageView.h"    // for XojPageView
#include "model/TexImage.h"  // for TexImage
#include "util/Rectangle.h"  // for Rectangle
#include "view/LinkLook.h"   // for UnderlineLook

namespace xoj::interaction {

Hit TexImageInteraction::hitTest(const Element& e, double x, double y, const HitContext& ctx) const {
    if (ctx.purpose == HitPurpose::Bind) {
        return hitTestBindTarget(e, x, y, ctx, /*wholeInterior=*/true);
    }
    return ElementInteraction::hitTest(e, x, y, ctx);
}

std::unique_ptr<xoj::view::LinkLook> TexImageInteraction::linkLook(const Element& e) const {
    using xoj::view::UnderlineLook;
    const auto& formula = static_cast<const TexImage&>(e);
    const xoj::util::Rectangle<double> natural({0.0, 0.0}, formula.getNaturalSize());
    return std::make_unique<UnderlineLook>(std::vector{UnderlineLook::line(formula.getTransformation(), natural)});
}

bool TexImageInteraction::activate(const Element&, const ActivateContext& ctx) const {
    ctx.view.editLatexOnRelease(ctx.pos);
    return true;
}

}  // namespace xoj::interaction
