#include "TexImageInteraction.h"

#include "gui/PageView.h"  // for XojPageView

namespace xoj::interaction {

bool TexImageInteraction::activate(const Element&, const ActivateContext& ctx) const {
    ctx.view.editLatexOnRelease(ctx.pos);
    return true;
}

}  // namespace xoj::interaction
