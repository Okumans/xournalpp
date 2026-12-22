#include "LinkInteraction.h"

#include "gui/PageView.h"  // for XojPageView

namespace xoj::interaction {

bool LinkInteraction::activate(const Element&, const ActivateContext& ctx) const {
    ctx.view.editLinkOnRelease();
    return true;
}

}  // namespace xoj::interaction
