#include "ImageInteraction.h"

#include <vector>  // for vector

#include "model/Image.h"     // for Image
#include "util/Rectangle.h"  // for Rectangle
#include "view/LinkLook.h"   // for OutlineLook

namespace xoj::interaction {

std::unique_ptr<xoj::view::LinkLook> ImageInteraction::linkLook(const Element& e) const {
    using xoj::view::OutlineLook;
    const auto& image = static_cast<const Image&>(e);
    const xoj::util::Rectangle<double> natural({0.0, 0.0}, image.getNaturalSize());
    return std::make_unique<OutlineLook>(std::vector{OutlineLook::border(image.getTransformation(), natural)}, 0.0);
}

}  // namespace xoj::interaction
