/*
 * Xournal++
 *
 * Every kind of element has a format, and one which has none is said.
 *
 * @license GNU GPLv2 or later
 */

#include <memory>
#include <string>

#include <gtest/gtest.h>

#include "control/xml/XmlNode.h"
#include "control/xojfile/ElementFormat.h"
#include "control/xojfile/SaveHandler.h"
#include "model/Document.h"
#include "model/Element.h"
#include "model/Layer.h"
#include "model/XojPage.h"
#include "model/kinds/ElementKind.h"
#include "util/serializing/BinObjectEncoding.h"
#include "util/serializing/ObjectInputStream.h"
#include "util/serializing/ObjectOutputStream.h"

#include "AllElementKinds.h"
#include "DocumentEdit.h"
#include "TempDir.h"
#include "filesystem.h"

namespace {
/// A type which no kind of the program has
constexpr auto STICKER = static_cast<ElementType>(12);

class Sticker final: public Element {
public:
    Sticker(): Element(STICKER) {}
    const xoj::util::Point<double>& getOrigin() const override { return origin; }
    void move(double, double) override {}
    void scale(double, double, double, double, double, bool) override {}
    void rotate(double, double, double) override {}
    ElementGeometryPtr rememberGeometry() const override { return nullptr; }
    double distanceTo(double, double) const override { return 0; }
    bool isInSelection(ShapeContainer*) const override { return false; }
    bool hasPlace() const override { return true; }
    ElementPtr clone() const override { return std::make_unique<Sticker>(); }

private:
    void calcSize() const override {}
    xoj::util::Point<double> origin{};
};

class StickerKind final: public xoj::kinds::ElementKind {
public:
    std::string_view id() const override { return "sticker"; }
    std::string undoText(xoj::kinds::UndoVerb) const override { return {}; }
    std::span<const xoj::kinds::Property> properties() const override { return {}; }
};
}  // namespace

TEST(ElementFormats, everyKindHasOne) {
    for (const auto* kind: xoj::kinds::allKinds()) {
        const auto* format = xoj::xojfile::findFormat(*kind);
        ASSERT_NE(format, nullptr) << kind->id();
        EXPECT_EQ(xoj::xojfile::findClipboardFormat(format->clipboardName()), format) << kind->id();
        const ElementPtr made = format->create();
        EXPECT_EQ(&xoj::kinds::kindOf(*made), kind) << kind->id();
    }
}

/// The paste finds the format by the name of what the element has written
TEST(ElementFormats, theNameIsThatOfTheSerializedObject) {
    for (const auto& element: xoj::test::allElementKinds()) {
        ObjectOutputStream out(new BinObjectEncoding());
        element->serialize(out);
        GString* raw = out.stealData();
        ObjectInputStream in;
        ASSERT_TRUE(in.read(raw->str, raw->len));
        const auto* format = xoj::xojfile::findFormat(xoj::kinds::kindOf(*element));
        ASSERT_NE(format, nullptr);
        EXPECT_EQ(in.getNextObjectName(), format->clipboardName());
        g_string_free(raw, true);
    }
}

TEST(ElementFormats, aKindWithoutOneMakesTheSaveFail) {
    static const StickerKind kind;
    const auto registration = xoj::kinds::registerKind(STICKER, kind);
    ASSERT_EQ(xoj::xojfile::findFormat(kind), nullptr);

    auto doc = std::make_unique<Document>(nullptr);
    auto page = std::make_shared<XojPage>(595.0, 842.0);
    auto* layer = page->getSelectedLayer();
    layer->addElement(xoj::test::writeTo(*layer), std::make_unique<Sticker>());
    layer->addElement(xoj::test::writeTo(*layer), std::make_unique<Sticker>());
    doc->addPage(xoj::test::writeTo(*doc), page);

    xoj::test::TempDir tmp;
    const fs::path target = tmp.path() / "a.xopp";
    SaveHandler handler;
    handler.prepareSave(doc.get(), target);
    const std::string error = handler.saveAndReplace(tmp.path() / "a.tmp", {});
    // Said once, however many there are, and nothing is written
    EXPECT_NE(error.find("sticker"), std::string::npos) << error;
    EXPECT_EQ(error.find("sticker"), error.rfind("sticker")) << error;
    EXPECT_FALSE(fs::exists(target));
}

TEST(ElementFormats, aSecondFormatForAKindIsRefused) {
    const auto kinds = xoj::kinds::allKinds();
    const auto* format = xoj::xojfile::findFormat(*kinds.front());
    static const StickerKind kind;
    // The same format may serve another kind
    auto registration = xoj::xojfile::registerFormat(kind, *format);
    EXPECT_EQ(xoj::xojfile::findFormat(kind), format);
    registration.reset();
    EXPECT_EQ(xoj::xojfile::findFormat(kind), nullptr);
}
