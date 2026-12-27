#include "util/i18n.h"  // for _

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
};

}  // namespace

const ElementKind& imageKind() {
    static const ImageKind kind;
    return kind;
}

}  // namespace xoj::kinds
