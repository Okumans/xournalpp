#include "WholeText.h"

#include <algorithm>  // for max, none_of
#include <cmath>      // for isfinite
#include <cstddef>    // for size_t
#include <cstdint>    // for uint8_t
#include <optional>   // for optional
#include <string>     // for string
#include <utility>    // for move
#include <variant>    // for get_if

#include <glib.h>  // for g_utf8_validate

#include "PropertyValues.h"  // for positiveIn, orNone, ...

namespace xoj::kinds::whole {

namespace {
/// The value of `get` for all words, or Mixed. `get` is asked with a run, or with null for words without one
template <class Get>
PropertyValue common(const Text& t, Get get) {
    using Value = decltype(get(nullptr));
    const size_t length = t.getText().size();
    std::optional<Value> first;
    const auto differs = [&](const Text::StyleRun* run) {
        Value v = get(run);
        if (!first) {
            first = std::move(v);
            return false;
        }
        return !(v == *first);
    };
    size_t pos = 0;
    for (const auto& run: t.getStyleRuns()) {
        if ((run.start > pos && differs(nullptr)) || differs(&run)) {
            return Mixed{};
        }
        pos = run.end;
    }
    if ((pos < length || length == 0) && differs(nullptr)) {
        return Mixed{};
    }
    if constexpr (requires { first->has_value(); }) {
        return orNone(*first);
    } else {
        return PropertyValue(std::move(*first));
    }
}

const XojFont& fontOf(const Text& t, const Text::StyleRun* run) { return run ? run->font : t.getFont(); }

/// The font of the words without one of their own. It goes before the others: a run which then looks like it is dropped
template <class Change>
void changeBaseFont(Text& t, Change change) {
    t.setFont(change(t.getFont()));
}
}  // namespace

PropertyValue font(const Text& t) {
    return common(t, [&](const Text::StyleRun* r) { return fontOf(t, r); });
}
PropertyValue family(const Text& t) {
    return common(t, [&](const Text::StyleRun* r) { return Text::familyOf(fontOf(t, r)); });
}
PropertyValue size(const Text& t) {
    return common(t, [&](const Text::StyleRun* r) { return fontOf(t, r).getSize(); });
}
PropertyValue bold(const Text& t) {
    return common(t, [&](const Text::StyleRun* r) { return Text::isBold(fontOf(t, r)); });
}
PropertyValue italic(const Text& t) {
    return common(t, [&](const Text::StyleRun* r) { return Text::isItalic(fontOf(t, r)); });
}
PropertyValue attribute(const Text& t, Text::InlineAttribute attribute) {
    return common(t, [&](const Text::StyleRun* r) { return r && (r->attributes & attribute) != 0; });
}
PropertyValue color(const Text& t) {
    return common(t, [&](const Text::StyleRun* r) {
        Color c = r && r->color ? *r->color : t.getColor();
        c.alpha = 0xff;
        return c;
    });
}
PropertyValue highlight(const Text& t) {
    return common(t, [&](const Text::StyleRun* r) { return r ? r->highlight : std::optional<Color>(); });
}
PropertyValue highlightOpacity(const Text& t) {
    std::optional<uint8_t> alpha;
    for (const auto& run: t.getStyleRuns()) {
        if (run.highlight && run.highlight->alpha != alpha.value_or(run.highlight->alpha)) {
            return Mixed{};
        }
        if (run.highlight) {
            alpha = run.highlight->alpha;
        }
    }
    return alpha ? PropertyValue(opacityOf(*alpha)) : PropertyValue(None{});
}

bool setText(Text& t, const PropertyValue& value) {
    const auto* words = std::get_if<std::string>(&value);
    // A text without words cannot be seen or selected
    if (!words || words->empty() || !g_utf8_validate(words->data(), static_cast<gssize>(words->size()), nullptr)) {
        return false;
    }
    if (*words != t.getText()) {
        // The styles belong to the old words
        t.setStyleRuns({});
        t.setText(*words);
    }
    return true;
}

bool setFont(Text& t, const PropertyValue& value) {
    const auto* f = std::get_if<XojFont>(&value);
    if (!f || !std::isfinite(f->getSize()) || f->getSize() <= 0) {
        return false;
    }
    changeBaseFont(t, [&](const XojFont&) { return *f; });
    t.setFontRange(0, t.getText().size(), *f);
    return true;
}

bool setFamily(Text& t, const PropertyValue& value) {
    const auto* name = std::get_if<std::string>(&value);
    if (!name || name->empty()) {
        return false;
    }
    changeBaseFont(t, [&](const XojFont& f) { return Text::withFamily(f, *name); });
    auto runs = t.getStyleRuns();
    for (auto& run: runs) {
        run.font = Text::withFamily(run.font, *name);
    }
    t.setStyleRuns(std::move(runs));
    return true;
}

bool setSize(Text& t, const PropertyValue& value) {
    const auto size = positiveIn(value);
    if (!size) {
        return false;
    }
    changeBaseFont(t, [&](const XojFont& f) { return Text::withSize(f, *size); });
    t.setFontSize(0, t.getText().size(), *size);
    return true;
}

bool addToSize(Text& t, double difference) {
    if (!std::isfinite(difference)) {
        return false;
    }
    // The runs first: a segment without run takes the base font, which must not be shifted twice
    t.adjustFontSize(0, t.getText().size(), difference);
    changeBaseFont(t, [&](const XojFont& f) { return Text::withSize(f, std::max(1.0, f.getSize() + difference)); });
    return true;
}

bool setBold(Text& t, const PropertyValue& value) {
    const bool* on = std::get_if<bool>(&value);
    if (!on) {
        return false;
    }
    changeBaseFont(t, [&](const XojFont& f) { return Text::withBold(f, *on); });
    t.setBold(0, t.getText().size(), *on);
    return true;
}

bool setItalic(Text& t, const PropertyValue& value) {
    const bool* on = std::get_if<bool>(&value);
    if (!on) {
        return false;
    }
    changeBaseFont(t, [&](const XojFont& f) { return Text::withItalic(f, *on); });
    t.setItalic(0, t.getText().size(), *on);
    return true;
}

bool setAttribute(Text& t, Text::InlineAttribute attribute, const PropertyValue& value) {
    const bool* on = std::get_if<bool>(&value);
    if (!on) {
        return false;
    }
    if (const size_t end = t.getText().size(); end > 0) {
        t.setAttribute(0, end, attribute, *on);
    }
    return true;
}

bool setColor(Text& t, const PropertyValue& value) {
    const Color* given = std::get_if<Color>(&value);
    if (!given) {
        return false;
    }
    Color c = *given;
    c.alpha = 0xff;
    // The base color first: a run with that color is made to follow it
    t.setColor(c);
    t.setColorRange(0, t.getText().size(), c);
    return true;
}

bool setHighlight(Text& t, const PropertyValue& value) {
    const auto color = colorOrNoneIn(value);
    if (!color) {
        return false;
    }
    t.setHighlightRange(0, t.getText().size(), *color);
    return true;
}

bool setHighlightOpacity(Text& t, const PropertyValue& value) {
    const auto alpha = alphaIn(value);
    auto runs = t.getStyleRuns();
    if (!alpha || *alpha == 0 || std::ranges::none_of(runs, [](const auto& r) { return r.highlight.has_value(); })) {
        return false;
    }
    for (auto& run: runs) {
        if (run.highlight) {
            run.highlight->alpha = static_cast<uint8_t>(*alpha);
        }
    }
    t.setStyleRuns(std::move(runs));
    return true;
}

bool setAlignment(Text& t, const PropertyValue& value) {
    const auto alignment = alignmentIn(value);
    if (!alignment) {
        return false;
    }
    t.setAlignment(*alignment);
    return true;
}

bool setJustify(Text& t, const PropertyValue& value) {
    const bool* on = std::get_if<bool>(&value);
    if (!on) {
        return false;
    }
    t.setJustify(*on);
    return true;
}

}  // namespace xoj::kinds::whole
