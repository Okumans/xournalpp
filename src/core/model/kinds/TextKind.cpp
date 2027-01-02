#include <cstddef>  // for size_t
#include <memory>   // for make_shared, make_unique
#include <string>  // for string
#include <vector>  // for vector

#include "model/Text.h"   // for Text
#include "util/Length.h"  // for isUsableLength
#include "util/i18n.h"    // for _, N_

#include "BuiltInKinds.h"
#include "ElementKind.h"
#include "PropertyValues.h"
#include "WholeText.h"

namespace xoj::kinds {

namespace {

const Text& text(const Element& e) { return static_cast<const Text&>(e); }
Text& text(Element& e) { return static_cast<Text&>(e); }

/// A value for the words without a style of their own swallows the equal ones of the others, and one for all of them
/// takes the place of many
class WordsMemory final: public PropertyMemory {
public:
    explicit WordsMemory(const Text& t):
            words(t.getText()), font(t.getFont()), color(t.getColor()), runs(t.getStyleRuns()) {}
    void restore(Element& e) const override {
        Text& t = text(e);
        if (t.getText() != words) {
            t.setStyleRuns({});
            t.setText(words);
        }
        t.setFont(font);
        t.setColor(color);
        t.setStyleRuns(runs);
    }
    bool equals(const PropertyMemory& other) const override {
        const auto& o = static_cast<const WordsMemory&>(other);
        return words == o.words && font == o.font && color == o.color && runs == o.runs;
    }

private:
    std::string words;
    XojFont font;
    Color color;
    std::vector<Text::StyleRun> runs;
};

PropertyMemoryPtr remember(const Element& e) { return std::make_shared<WordsMemory>(text(e)); }
Offer notInTheBar(const Element&) { return Offer::NO; }

constexpr const char* FORMAT = N_("Change text formatting");

using Get = PropertyValue (*)(const Text&);
using Set = bool (*)(Text&, const PropertyValue&);

/// The look of every word
template <Get get, Set set>
constexpr Property ofWords(std::string_view name, ValueType type) {
    return {.name = name,
            .type = type,
            .get = [](const Element& e) { return get(text(e)); },
            .set = [](Element& e, const PropertyValue& v) { return set(text(e), v); },
            .remember = remember,
            .undoText = FORMAT};
}
template <Text::InlineAttribute attribute>
constexpr Property ofAttribute(std::string_view name) {
    return ofWords<[](const Text& t) { return whole::attribute(t, attribute); },
                   [](Text& t, const PropertyValue& v) { return whole::setAttribute(t, attribute, v); }>(
            name, ValueType::BOOL);
}

constexpr Property PROPERTIES[] = {
        {.name = name::COLOR,
         .type = ValueType::COLOR,
         .get = [](const Element& e) -> PropertyValue { return e.getColor(); },
         .set =
                 [](Element& e, const PropertyValue& v) {
                     const Color* c = std::get_if<Color>(&v);
                     return c && (e.setColor(*c), true);
                 },
         // It has "textColor"
         .offer = notInTheBar,
         .remember = remember,
         .undoText = N_("Change color")},
        {.name = name::TEXT,
         .type = ValueType::STRING,
         .get = [](const Element& e) -> PropertyValue { return text(e).getText(); },
         .set = [](Element& e, const PropertyValue& v) { return whole::setText(text(e), v); },
         .offer = notInTheBar,
         .remember = remember,
         .undoText = N_("Edit text")},
        {.name = name::FONT,
         .type = ValueType::FONT,
         .get = [](const Element& e) -> PropertyValue { return text(e).getFont(); },
         .set =
                 [](Element& e, const PropertyValue& v) {
                     const auto* f = std::get_if<XojFont>(&v);
                     return f && positiveIn(f->getSize()) && (text(e).setFont(*f), true);
                 },
         .offer = notInTheBar,
         .remember = remember,
         .undoText = N_("Change font")},
        ofWords<whole::font, whole::setFont>(name::TEXT_FONT, ValueType::FONT),
        ofWords<whole::family, whole::setFamily>(name::FONT_FAMILY, ValueType::STRING),
        [] {
            Property p = ofWords<whole::size, whole::setSize>(name::FONT_SIZE, ValueType::NUMBER);
            p.add = [](Element& e, double difference) { return whole::addToSize(text(e), difference); };
            return p;
        }(),
        ofWords<whole::bold, whole::setBold>(name::BOLD, ValueType::BOOL),
        ofWords<whole::italic, whole::setItalic>(name::ITALIC, ValueType::BOOL),
        ofAttribute<Text::UNDERLINE>(name::UNDERLINE),
        ofAttribute<Text::STRIKETHROUGH>(name::STRIKETHROUGH),
        ofAttribute<Text::SUPERSCRIPT>(name::SUPERSCRIPT),
        ofAttribute<Text::SUBSCRIPT>(name::SUBSCRIPT),
        ofWords<whole::color, whole::setColor>(name::TEXT_COLOR, ValueType::COLOR),
        ofWords<whole::highlight, whole::setHighlight>(name::TEXT_HIGHLIGHT, ValueType::COLOR),
        [] {
            Property p = ofWords<whole::highlightOpacity, whole::setHighlightOpacity>(name::TEXT_HIGHLIGHT_OPACITY,
                                                                                      ValueType::NUMBER);
            p.offer = notInTheBar;
            return p;
        }(),
        {.name = name::TEXT_ALIGNMENT,
         .type = ValueType::STRING,
         .get = [](const Element& e) { return wordFor(text(e).getAlign()); },
         .set = [](Element& e, const PropertyValue& v) { return whole::setAlignment(text(e), v); },
         .undoText = FORMAT},
        {.name = name::JUSTIFY,
         .type = ValueType::BOOL,
         .get = [](const Element& e) -> PropertyValue { return text(e).getJustify(); },
         .set = [](Element& e, const PropertyValue& v) { return whole::setJustify(text(e), v); },
         .undoText = FORMAT},
        {.name = name::WRAP,
         .type = ValueType::NUMBER,
         .get = [](const Element& e) -> PropertyValue {
             const double width = text(e).getWrap();
             return width == Text::NO_WRAP ? PropertyValue(None{}) : PropertyValue(width);
         },
         .set =
                 [](Element& e, const PropertyValue& v) {
                     if (std::holds_alternative<None>(v)) {
                         text(e).setWrap(Text::NO_WRAP);
                         return true;
                     }
                     const auto width = positiveIn(v);
                     return width && xoj::util::isUsableLength(*width) && (text(e).setWrap(*width), true);
                 },
         .offer = notInTheBar,
         .undoText = FORMAT},
};

class TextKind final: public ElementKind {
public:
    std::string_view id() const override { return "text"; }
    std::string undoText(UndoVerb verb) const override {
        switch (verb) {
            case UndoVerb::INSERT:
                return _("Write text");
            case UndoVerb::PASTE:
                return _("Paste text");
            case UndoVerb::REMOVE:
                return _("Delete text");
        }
        return {};
    }
    std::span<const Property> properties() const override { return PROPERTIES; }
    std::string searchText(const Element& e) const override { return text(e).getText(); }
    std::optional<std::string> plainText(const Element& e) const override { return text(e).getText(); }
    std::optional<xoj::shape::BindTargetGeometry> bindTarget(const Element& e) const override {
        const Text& t = text(e);
        if (t.getText().empty() || t.getId() == 0) {
            return std::nullopt;
        }
        return xoj::shape::rectBindTarget(t.getId(), t.getTransformation(), t.getEffectiveBounds(),
                                          xoj::shape::TEXT_BINDING_PAD);
    }
    std::vector<XojPdfRectangle> findText(const Element& e, const std::string& search) const override {
        return text(e).findText(search);
    }
    Replaced replaceText(Element& e, const std::string& search, const std::string& replacement) const override {
        const size_t count = text(e).replaceWords(search, replacement);
        return {count, count > 0 && text(e).getText().empty()};
    }
    ElementPtr make(Values& values, std::string& problem) const override {
        auto t = std::make_unique<Text>();
        const auto words = values.find(name::TEXT);
        if (words == values.end() || !whole::setText(*t, words->second)) {
            problem = "a new text needs \"text\", which must not be empty";
            return nullptr;
        }
        values.erase(words);
        t->setColor(Colors::black);
        return t;
    }
};

}  // namespace

const ElementKind& textKind() {
    static const TextKind kind;
    return kind;
}

}  // namespace xoj::kinds
