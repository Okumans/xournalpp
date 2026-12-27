#include "model/Link.h"  // for Link
#include "util/i18n.h"   // for _

#include "BuiltInKinds.h"
#include "ElementKind.h"
#include "PropertyValues.h"

namespace xoj::kinds {

namespace {

const Link& link(const Element& e) { return static_cast<const Link&>(e); }

/// Old files have such elements. Nothing makes or edits them any more
constexpr Property PROPERTIES[] = {
        {.name = name::COLOR,
         .type = ValueType::COLOR,
         .get = [](const Element& e) -> PropertyValue { return e.getColor(); }},
        {.name = name::TEXT,
         .type = ValueType::STRING,
         .get = [](const Element& e) -> PropertyValue { return link(e).getText(); }},
        {.name = name::FONT,
         .type = ValueType::FONT,
         .get = [](const Element& e) -> PropertyValue { return link(e).getFont(); }},
        {.name = name::TEXT_ALIGNMENT,
         .type = ValueType::STRING,
         .get = [](const Element& e) { return wordFor(link(e).getAlignment()); }},
};

class LinkKind final: public ElementKind {
public:
    std::string_view id() const override { return "link"; }
    std::string undoText(UndoVerb verb) const override {
        switch (verb) {
            case UndoVerb::INSERT:
                return _("Insert link");
            case UndoVerb::PASTE:
                return _("Paste link");
            case UndoVerb::REMOVE:
                return _("Delete link");
        }
        return {};
    }
    std::span<const Property> properties() const override { return PROPERTIES; }
};

}  // namespace

const ElementKind& linkKind() {
    static const LinkKind kind;
    return kind;
}

}  // namespace xoj::kinds
