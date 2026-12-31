#include "model/Image.h"  // for Image
#include "util/i18n.h"    // for _

#include "BuiltInKinds.h"
#include "ElementKind.h"

namespace xoj::kinds {

namespace {

class ImageKind final: public ElementKind {
public:
    std::string_view id() const override { return "image"; }
    std::string undoText(UndoVerb verb) const override {
        switch (verb) {
            case UndoVerb::INSERT:
                return _("Insert image");
            case UndoVerb::PASTE:
                return _("Paste image");
            case UndoVerb::REMOVE:
                return _("Delete image");
        }
        return {};
    }
    std::span<const Property> properties() const override { return {}; }
    std::optional<xoj::shape::BindTargetGeometry> bindTarget(const Element& e) const override {
        const auto& img = static_cast<const Image&>(e);
        // hasNaturalSize() first: hover and fill never decode the picture for this
        if (!img.hasNaturalSize() || img.getId() == 0) {
            return std::nullopt;
        }
        return xoj::shape::rectBindTarget(img.getId(), img.getTransformation(), {{0, 0}, img.getNaturalSize()}, 0.0);
    }
};

}  // namespace

const ElementKind& imageKind() {
    static const ImageKind kind;
    return kind;
}

}  // namespace xoj::kinds
