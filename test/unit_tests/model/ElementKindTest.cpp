/*
 * Xournal++
 *
 * The tables of the kinds of elements: every property of every kind, values which are none, and a kind of its own
 *
 * @license GNU GPLv2 or later
 */

#include <algorithm>
#include <cmath>
#include <limits>
#include <memory>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "control/interaction/ElementInteraction.h"
#include "control/stylebar/SelectionStyleProvider.h"
#include "model/RectangularElement.h"
#include "model/kinds/ElementKind.h"
#include "undo/ElementSteps.h"

#include "KindValues.h"

using namespace xoj::kinds;
using namespace xoj::test;

namespace {

bool isOf(ValueType type, const PropertyValue& v) {
    switch (type) {
        case ValueType::BOOL:
            return std::holds_alternative<bool>(v);
        case ValueType::NUMBER:
            return std::holds_alternative<double>(v);
        case ValueType::STRING:
            return std::holds_alternative<std::string>(v);
        case ValueType::COLOR:
            return std::holds_alternative<Color>(v);
        case ValueType::FONT:
            return std::holds_alternative<XojFont>(v);
        case ValueType::LINE_STYLE:
            return std::holds_alternative<LineStyle>(v);
        case ValueType::POINTS:
            return std::holds_alternative<std::vector<Point>>(v);
    }
    return false;
}

}  // namespace

TEST(ElementKindTest, theTablesAreWellFormed) {
    forEachProperty([](Element& e, const Property& p) {
        EXPECT_EQ(kindOf(e).find(p.name), &p) << "each name once";
        EXPECT_EQ(p.set != nullptr, p.change == Change::YES);
        EXPECT_EQ(p.set != nullptr, p.undoText != nullptr);
        const auto value = p.get(e);
        EXPECT_TRUE(isOf(p.type, value) || std::holds_alternative<None>(value) || std::holds_alternative<Mixed>(value));
        if (offerOf(p, e) == Offer::YES) {
            EXPECT_NE(p.change, Change::NO) << "a control for something that cannot be changed";
        }
    });
}

TEST(ElementKindTest, aValueCanBeSetAndPutBack) {
    int changed = 0;
    forEachProperty([&](Element& e, const Property& p) {
        if (!p.set) {
            return;
        }
        const std::string before = bytesOf(e);
        const PropertyValue old = p.get(e);
        const PropertyMemoryPtr memory = p.remember ? p.remember(e) : nullptr;

        const PropertyValue value = anotherValue(p);
        if (p.name == name::FILL_OPACITY && std::holds_alternative<None>(old) && kindOf(e).find(name::FILL)) {
            EXPECT_FALSE(p.set(e, value)) << "no fill to change";
            return;
        }
        ASSERT_TRUE(p.set(e, value));
        const PropertyValue now = p.get(e);
        if (p.type == ValueType::NUMBER) {
            EXPECT_NEAR(std::get<double>(now), std::get<double>(value), 0.002);
        } else {
            EXPECT_TRUE(now == value);
        }
        EXPECT_NE(bytesOf(e), before);

        if (memory) {
            EXPECT_FALSE(memory->equals(*p.remember(e)));
            memory->restore(e);
            EXPECT_TRUE(memory->equals(*p.remember(e)));
        } else {
            ASSERT_TRUE(p.set(e, old));
        }
        EXPECT_EQ(bytesOf(e), before) << "exactly as it was";
        ++changed;
    });
    EXPECT_GT(changed, 60);
}

TEST(ElementKindTest, theSameValueChangesNothing) {
    forEachProperty([](Element& e, const Property& p) {
        const PropertyValue value = p.get(e);
        if (!p.set || std::holds_alternative<Mixed>(value)) {
            return;
        }
        const std::string before = bytesOf(e);
        const bool noFill =
                p.name == name::FILL_OPACITY && kindOf(e).find(name::FILL) && value == PropertyValue(None{});
        EXPECT_EQ(p.set(e, value), !noFill);
        if (p.name != name::TEXT_COLOR && p.name != name::FONT_SIZE) {
            // These give the words of a label the look of its base
            EXPECT_EQ(bytesOf(e), before);
        }
    });
}

TEST(ElementKindTest, aWrongValueIsRefusedAndChangesNothing) {
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const double inf = std::numeric_limits<double>::infinity();
    const std::vector<PropertyValue> values = {None{},
                                               Mixed{},
                                               true,
                                               1.5,
                                               -1.0,
                                               nan,
                                               inf,
                                               std::string(),
                                               std::string("no such word"),
                                               std::string("\xff\xfe"),
                                               Color(0xff000000U),
                                               XojFont("Sans", 0),
                                               XojFont("Sans", nan),
                                               LineStyle(),
                                               std::vector<Point>{},
                                               std::vector<Point>{{1, 1}},
                                               std::vector<Point>{{1, 1}, {nan, 2}}};
    forEachProperty([&](Element& e, const Property& p) {
        if (!p.set) {
            return;
        }
        const std::string before = bytesOf(e);
        for (size_t i = 0; i < values.size(); ++i) {
            const auto& v = values[i];
            const bool noneIsAValue =
                    std::holds_alternative<None>(v) && (p.name == name::FILL || p.name == name::TEXT_HIGHLIGHT ||
                                                        (p.name == name::FILL_OPACITY && !kindOf(e).find(name::FILL)));
            if (noneIsAValue) {
                continue;
            }
            // Good ones for their type
            const bool good = (i == 2 && p.type == ValueType::BOOL) ||
                              (i == 3 && p.type == ValueType::NUMBER && p.name != name::OPACITY &&
                               p.name != name::FILL_OPACITY) ||
                              (i == 8 && (p.name == name::TEXT || p.name == name::FONT_FAMILY)) ||
                              (i == 9 && p.name == name::FONT_FAMILY) || (i == 10 && p.type == ValueType::COLOR) ||
                              (i == 13 && p.type == ValueType::LINE_STYLE);
            if (good) {
                continue;
            }
            EXPECT_FALSE(p.set(e, v)) << "value " << i;
            EXPECT_EQ(bytesOf(e), before) << "value " << i;
        }
    });
}

TEST(ElementKindTest, aPropertyIsFoundByName) {
    const auto pen = makeElement("pen");
    const auto image = makeElement("image");
    const auto link = makeElement("link");
    EXPECT_EQ(getProperty(*pen, "color"), PropertyValue(Color(0xff101010U)));
    EXPECT_FALSE(getProperty(*pen, "font"));
    EXPECT_FALSE(getProperty(*image, "color"));
    EXPECT_TRUE(setProperty(*pen, "color", Color(0xff00ff00U)));
    EXPECT_EQ(pen->getColor(), Color(0xff00ff00U));
    EXPECT_FALSE(setProperty(*pen, "tool", std::string("highlighter"))) << "only to be read";
    EXPECT_FALSE(setProperty(*link, "color", Color(0xff00ff00U))) << "only to be read";
    EXPECT_FALSE(setProperty(*image, "color", Color(0xff00ff00U)));
}

TEST(ElementKindTest, onlyWhatAnElementHas) {
    const auto has = [](const char* id, std::string_view name) {
        return getProperty(*makeElement(id), name).has_value();
    };
    EXPECT_TRUE(has("pen", name::FILL_OPACITY));
    EXPECT_FALSE(has("whiteout", name::FILL_OPACITY));
    EXPECT_TRUE(has("box", name::CORNERS));
    EXPECT_FALSE(has("box", name::START_HEAD));
    EXPECT_FALSE(has("box", name::POINTS));
    EXPECT_FALSE(has("box", name::FONT_SIZE)) << "no label";
    EXPECT_TRUE(has("labelled", name::FONT_SIZE));
    EXPECT_TRUE(has("labelled", name::TEXT_ALIGNMENT));
    EXPECT_FALSE(has("arrow", name::TEXT_ALIGNMENT)) << "always centered";
    EXPECT_FALSE(has("arrow", name::CORNERS));
}

TEST(ElementKindTest, wordsWhichDifferAreMixed) {
    const auto text = makeElement("text");
    EXPECT_EQ(getProperty(*text, name::BOLD), PropertyValue(Mixed{}));
    EXPECT_EQ(getProperty(*text, name::TEXT_COLOR), PropertyValue(Mixed{}));
    EXPECT_EQ(getProperty(*text, name::TEXT_HIGHLIGHT), PropertyValue(Mixed{}));
    EXPECT_EQ(getProperty(*text, name::FONT_SIZE), PropertyValue(12.0));
    EXPECT_FALSE(setProperty(*text, name::BOLD, Mixed{}));
    EXPECT_TRUE(setProperty(*text, name::BOLD, true));
    EXPECT_EQ(getProperty(*text, name::BOLD), PropertyValue(true));
}

// ---- A kind of its own: a stamp, which only this file knows

namespace {

constexpr auto STAMP_TYPE = static_cast<ElementType>(9);

class Stamp final: public RectangularElement {
public:
    Stamp(): RectangularElement(STAMP_TYPE) {}
    ElementPtr clone() const override {
        auto s = std::make_unique<Stamp>();
        s->setColor(getColor());
        s->words = words;
        s->width = width;
        return s;
    }
    void calcSize() const override {}

    std::string words = "approved";
    double width = 2;
};

Stamp& stamp(Element& e) { return static_cast<Stamp&>(e); }
const Stamp& stamp(const Element& e) { return static_cast<const Stamp&>(e); }

constexpr Property STAMP_PROPERTIES[] = {
        {.name = name::COLOR,
         .type = ValueType::COLOR,
         .get = [](const Element& e) -> PropertyValue { return e.getColor(); },
         .set =
                 [](Element& e, const PropertyValue& v) {
                     const auto* c = std::get_if<Color>(&v);
                     return c && (e.setColor(*c), true);
                 },
         .undoText = "Change color"},
        {.name = name::LINE_WIDTH,
         .type = ValueType::NUMBER,
         .get = [](const Element& e) -> PropertyValue { return stamp(e).width; },
         .set =
                 [](Element& e, const PropertyValue& v) {
                     const auto* d = std::get_if<double>(&v);
                     return d && *d > 0 && (stamp(e).width = *d, true);
                 },
         .undoText = "Change stamp width"},
        {.name = "inkLeft", .type = ValueType::NUMBER, .get = [](const Element&) -> PropertyValue { return 0.5; }},
};

class StampKind final: public ElementKind {
public:
    std::string_view id() const override { return "stamp"; }
    std::string undoText(UndoVerb verb) const override {
        return verb == UndoVerb::INSERT ? "Put stamp" : verb == UndoVerb::PASTE ? "Paste stamp" : "Delete stamp";
    }
    std::span<const Property> properties() const override { return STAMP_PROPERTIES; }
    std::string searchText(const Element& e) const override { return stamp(e).words; }
};

const StampKind STAMP_KIND;

}  // namespace

TEST(ElementKindTest, aKindOfItsOwnNeedsOneRegistration) {
    const auto registration = registerKind(STAMP_TYPE, STAMP_KIND);
    Stamp s;
    s.setColor(Color(0xff112233U));
    EXPECT_EQ(kindOf(s).id(), "stamp");
    EXPECT_EQ(kindOf(s).searchText(s), "approved");
    EXPECT_EQ(getProperty(s, "inkLeft"), PropertyValue(0.5));

    // Its names in the undo menu
    EXPECT_EQ(xoj::undo::insertText(s), "Put stamp");
    EXPECT_EQ(xoj::undo::deleteText({&s}), "Delete stamp");

    // The style bar shows what it has, alone and with others
    xoj::stylebar::SelectionWidthTables tables;
    tables.pen = {1, 2, 3, 4, 5};
    auto state = xoj::stylebar::makeSelectionState({&s}, tables);
    EXPECT_TRUE(state.showStroke);
    EXPECT_TRUE(state.showWidth);
    EXPECT_FALSE(state.showLineStyle);
    EXPECT_EQ(state.color, Color(0xff112233U));
    EXPECT_EQ(state.toolSize, TOOL_SIZE_FINE);
    const auto pen = makeElement("pen");
    state = xoj::stylebar::makeSelectionState({&s, pen.get()}, tables);
    EXPECT_TRUE(state.showStroke);
    EXPECT_TRUE(state.showWidth);
    EXPECT_FALSE(state.width) << "they differ";

    // The pointer treats it as any element with a frame
    const auto& interaction = xoj::interaction::interactionFor(s);
    EXPECT_EQ(interaction.selectionLook(s), xoj::interaction::SelectionLook::Frame);
    EXPECT_TRUE(interaction.handles(s).empty());
}

TEST(ElementKindTest, aKindGoesWithItsRegistration) {
    { const auto registration = registerKind(STAMP_TYPE, STAMP_KIND); }
    // The type is free again
    const auto registration = registerKind(STAMP_TYPE, STAMP_KIND);
    EXPECT_EQ(kindOf(Stamp()).id(), "stamp");
}
