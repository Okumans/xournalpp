#include "model/TexImage.h"  // for TexImage
#include "util/i18n.h"       // for _

#include "BuiltInKinds.h"
#include "ElementKind.h"

namespace xoj::kinds {

namespace {

constexpr Property PROPERTIES[] = {
        // The picture of a formula is made by LaTeX, with its color in it
        {.name = name::COLOR,
         .type = ValueType::COLOR,
         .get = [](const Element& e) -> PropertyValue { return e.getColor(); },
         .change = Change::LATER},
        {.name = name::TEXT,
         .type = ValueType::STRING,
         .get = [](const Element& e) -> PropertyValue { return static_cast<const TexImage&>(e).getText(); }},
};

class FormulaKind final: public ElementKind {
public:
    std::string_view id() const override { return "formula"; }
    std::string undoText(UndoVerb verb) const override {
        switch (verb) {
            case UndoVerb::INSERT:
                return _("Insert latex");
            case UndoVerb::PASTE:
                return _("Paste latex");
            case UndoVerb::REMOVE:
                return _("Delete latex");
        }
        return {};
    }
    std::span<const Property> properties() const override { return PROPERTIES; }
    std::optional<xoj::shape::BindTargetGeometry> bindTarget(const Element& e) const override {
        const auto& tex = static_cast<const TexImage&>(e);
        if ((!tex.getPdf() && !tex.getImage()) || tex.getId() == 0) {
            return std::nullopt;
        }
        return xoj::shape::rectBindTarget(tex.getId(), tex.getTransformation(), {{0, 0}, tex.getNaturalSize()},
                                          xoj::shape::TEXT_BINDING_PAD);
    }
};

}  // namespace

const ElementKind& formulaKind() {
    static const FormulaKind kind;
    return kind;
}

}  // namespace xoj::kinds
