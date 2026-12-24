#include "TextLinkAttribute.h"

#include <utility>  // for move

namespace xoj::text {

namespace {
struct LinkAttribute {
    PangoAttribute attribute;  // First: Pango only knows this part
    LinkTargetPtr target;
};

const PangoAttrClass* linkClass() {
    static const PangoAttrClass klass = {pango_attr_type_register("xournalpp-text-link"),
                                         +[](const PangoAttribute* a) { return newLinkAttribute(linkTargetOf(a)); },
                                         +[](PangoAttribute* a) { delete reinterpret_cast<LinkAttribute*>(a); },
                                         +[](const PangoAttribute* a, const PangoAttribute* b) -> gboolean {
                                             return sameTarget(linkTargetOf(a), linkTargetOf(b));
                                         }};
    return &klass;
}
}  // namespace

PangoAttribute* newLinkAttribute(LinkTargetPtr target) {
    auto* result = new LinkAttribute{{}, std::move(target)};
    pango_attribute_init(&result->attribute, linkClass());
    return &result->attribute;
}

LinkTargetPtr linkTargetOf(const PangoAttribute* attribute) {
    if (attribute->klass->type != linkClass()->type) {
        return nullptr;
    }
    return reinterpret_cast<const LinkAttribute*>(attribute)->target;
}

}  // namespace xoj::text
