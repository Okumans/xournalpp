#include "LinkInteraction.h"

#include <string>  // for string

#include "gui/PageView.h"   // for XojPageView
#include "model/Link.h"     // for Link
#include "view/LinkLook.h"  // for UnderlineLook

namespace xoj::interaction {

std::unique_ptr<xoj::view::LinkLook> LinkInteraction::linkLook(const Element& e) const {
    const auto& link = static_cast<const Link&>(e);
    const std::string content = link.getText();
    const auto layout = link.createPangoLayout();
    pango_layout_set_text(layout.get(), content.c_str(), static_cast<int>(content.length()));
    // Its text is underlined on its own, also in print
    return std::make_unique<xoj::view::UnderlineLook>(
            xoj::view::UnderlineLook::linesOf(link.getTransformation(), layout.get()), /*rests=*/false);
}

bool LinkInteraction::activate(const Element&, const ActivateContext& ctx) const {
    ctx.view.editLinkOnRelease();
    return true;
}

}  // namespace xoj::interaction
