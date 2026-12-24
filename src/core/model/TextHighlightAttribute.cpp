#include "TextHighlightAttribute.h"

namespace xoj::text {

namespace {
struct HighlightAttribute {
    PangoAttribute attribute;  // First: Pango only knows this part
    Color color;
};

const PangoAttrClass* highlightClass() {
    static const PangoAttrClass klass = {
            pango_attr_type_register("xournalpp-text-highlight"),
            +[](const PangoAttribute* a) { return newHighlightAttribute(*highlightColorOf(a)); },
            +[](PangoAttribute* a) { delete reinterpret_cast<HighlightAttribute*>(a); },
            +[](const PangoAttribute* a, const PangoAttribute* b) -> gboolean {
                return highlightColorOf(a) == highlightColorOf(b);
            }};
    return &klass;
}
}  // namespace

PangoAttribute* newHighlightAttribute(Color color) {
    auto* result = new HighlightAttribute{{}, color};
    pango_attribute_init(&result->attribute, highlightClass());
    return &result->attribute;
}

std::optional<Color> highlightColorOf(const PangoAttribute* attribute) {
    if (attribute->klass->type != highlightClass()->type) {
        return std::nullopt;
    }
    return reinterpret_cast<const HighlightAttribute*>(attribute)->color;
}

}  // namespace xoj::text
