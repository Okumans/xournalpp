/*
 * Xournal++
 *
 * The undo step for properties of elements: every property of every kind goes back and forth exactly
 *
 * @license GNU GPLv2 or later
 */

#include <memory>
#include <string>

#include <gtest/gtest.h>

#include "model/Document.h"
#include "model/DocumentHandler.h"
#include "model/DocumentWrite.h"
#include "model/XojPage.h"
#include "undo/PropertyUndoAction.h"

#include "KindValues.h"

using namespace xoj::kinds;
using namespace xoj::test;

namespace {
class PropertyUndoActionTest: public testing::Test {
protected:
    DocumentHandler handler;
    Document doc{&handler};
    PageRef page = std::make_shared<XojPage>(200, 200);
};
}  // namespace

TEST_F(PropertyUndoActionTest, everyPropertyGoesBackAndForth) {
    const DocumentWrite write(doc);
    int steps = 0;
    forEachProperty([&](Element& e, const Property& p) {
        PropertyUndoAction step(page);
        const std::string before = bytesOf(e);
        const bool noFill =
                p.name == name::FILL_OPACITY && kindOf(e).find(name::FILL) && p.get(e) == PropertyValue(None{});
        ASSERT_EQ(step.set(e, p, anotherValue(p)), p.set && !noFill);
        const std::string after = bytesOf(e);
        EXPECT_EQ(step.empty(), before == after);
        if (step.empty()) {
            return;
        }
        ++steps;
        EXPECT_FALSE(step.getText().empty());
        for (int i = 0; i < 2; ++i) {
            ASSERT_TRUE(step.takeBack(write));
            EXPECT_EQ(bytesOf(e), before);
            ASSERT_TRUE(step.repeat(write));
            EXPECT_EQ(bytesOf(e), after);
        }
        step.takeBack(write);  // The next property finds the element as it was
    });
    EXPECT_GT(steps, 60);
}

TEST_F(PropertyUndoActionTest, severalPropertiesOfOneElementAreOneStep) {
    const DocumentWrite write(doc);
    for (const auto& id: ELEMENTS) {
        SCOPED_TRACE(id);
        const auto e = makeElement(id);
        const std::string before = bytesOf(*e);
        PropertyUndoAction step(page);
        for (const Property& p: kindOf(*e).properties()) {
            step.set(*e, p.name, anotherValue(p));
        }
        const std::string after = bytesOf(*e);
        step.takeBack(write);
        EXPECT_EQ(bytesOf(*e), before);
        step.repeat(write);
        EXPECT_EQ(bytesOf(*e), after);
    }
}

TEST_F(PropertyUndoActionTest, theValueItHasIsNoStep) {
    const auto pen = makeElement("pen");
    const auto image = makeElement("image");
    PropertyUndoAction step(page);
    EXPECT_FALSE(step.set(*pen, name::LINE_WIDTH, 1.41));
    EXPECT_FALSE(step.set(*pen, name::COLOR, Color(0xff101010U)));
    EXPECT_FALSE(step.set(*pen, name::LINE_WIDTH, -1.0));
    EXPECT_FALSE(step.set(*pen, name::FONT, XojFont("Sans", 12)));
    EXPECT_FALSE(step.set(*image, name::COLOR, Color(0xff101010U)));
    EXPECT_TRUE(step.empty());
}

TEST_F(PropertyUndoActionTest, aSizeIsAddedToEveryWord) {
    const DocumentWrite write(doc);
    auto element = makeElement("text");
    auto& text = static_cast<Text&>(*element);
    text.setFontSize(0, 4, 20);
    const std::string before = bytesOf(text);
    PropertyUndoAction step(page);
    ASSERT_TRUE(step.add(text, *kindOf(text).find(name::FONT_SIZE), 2));
    EXPECT_EQ(text.getFontAtByteOffset(1).getSize(), 22);
    EXPECT_EQ(text.getFontAtByteOffset(6).getSize(), 14);
    step.takeBack(write);
    EXPECT_EQ(bytesOf(text), before);
}

TEST_F(PropertyUndoActionTest, aMixedStepHasTheNameOfOneKind) {
    const auto box = makeElement("box");
    const auto pen = makeElement("pen");
    PropertyUndoAction step(page);
    step.set(*box, name::LINE_WIDTH, 5.0);
    EXPECT_EQ(step.getText(), "Change shape style");
    step.set(*pen, name::LINE_WIDTH, 5.0);
    EXPECT_EQ(step.getText(), "Change stroke width");
    step.nameAfter("shape");
    EXPECT_EQ(step.getText(), "Change shape style");
    step.setText("Tidy up");
    EXPECT_EQ(step.getText(), "Tidy up");
}
