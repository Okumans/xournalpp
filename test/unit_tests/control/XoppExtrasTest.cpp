/*
 * Xournal++
 *
 * What a file holds that this version does not know is still in it after saving.
 *
 * @license GNU GPLv2 or later
 */

#include <chrono>
#include <fstream>
#include <iostream>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include <config-test.h>
#include <gtest/gtest.h>

#include "control/xojfile/LegacyXoppExportHandler.h"
#include "control/xojfile/LoadHandler.h"
#include "control/xojfile/SaveHandler.h"
#include "control/xojfile/XmlParser.h"
#include "control/xojfile/XmlTags.h"
#include "control/xojfile/XojExportHandler.h"
#include "model/Document.h"
#include "model/DocumentHandler.h"
#include "model/Element.h"
#include "model/Image.h"
#include "model/Layer.h"
#include "model/Link.h"
#include "model/PageRef.h"
#include "model/PageType.h"
#include "model/Shape.h"
#include "model/Stroke.h"
#include "model/StrokeStyle.h"
#include "model/TexImage.h"
#include "model/Text.h"
#include "model/XojPage.h"
#include "util/Matrix.h"

#include "DocumentEdit.h"
#include "TempDir.h"
#include "XoppXml.h"
#include "filesystem.h"

namespace {

using xoj::test::Tag;
using Attributes = std::map<std::string, std::string>;
using TagType = xoj::xml_tags::Type;

constexpr auto PNG = "iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mNk+M9QDwADhgGAWjR9awAAAABJRU5ErkJggg==";

/// The tags of a document with one of everything, each with `extra(tag)` among its attributes
template <typename Extra>
std::string everything(Extra&& extra) {
    auto tag = [&](const std::string& name, TagType type, const std::string& attributes, const std::string& content) {
        return "<" + name + " " + attributes + " " + extra(type) +
               (content.empty() ? "/>\n" : ">" + content + "</" + name + ">\n");
    };
    std::string elements =
            tag("stroke", TagType::STROKE, R"(tool="pen" color="#000000ff" width="1.41")", "10 10 20 20") +
            tag("text", TagType::TEXT, R"(font="Sans" size="12" x="1" y="2" color="#000000ff")", "hi") +
            tag("image", TagType::IMAGE, R"(left="0" top="0" right="10" bottom="10")", PNG) +
            tag("teximage", TagType::TEXIMAGE, R"(text="x" left="0" top="0" right="10" bottom="10")", "") +
            tag("link", TagType::LINK,
                R"(align="left" font="Sans" size="12" x="1" y="2" color="#000000ff" url="https://example.org/")",
                "there") +
            tag("shape", TagType::SHAPE,
                R"(id="00000000000000b1" kind="rectangle" color="#000000ff" width="1" x="50" y="50" w="20" h="20")",
                tag("label", TagType::LABEL, R"(font="Sans" size="12" color="#000000ff")", "label"));
    return "<?xml version=\"1.0\" standalone=\"no\"?>\n" +
           tag("xournal", TagType::XOURNAL, R"(creator="a later version" fileversion="4")",
               tag("page", TagType::PAGE, R"(width="200" height="300")",
                   tag("background", TagType::BACKGROUND, R"(type="solid" color="#ffffffff" style="plain")", "") +
                           tag("layer", TagType::LAYER, R"(name="L")", elements)));
}

struct Loaded {
    xoj::test::TempDir dir;
    std::vector<std::string> messages;
    std::unique_ptr<Document> doc;

    explicit Loaded(const std::string& xml) {
        std::ofstream(dir / "in.xopp", std::ios::binary) << xml;
        doc = LoadHandler(&messages).loadDocument(dir / "in.xopp");
    }

    std::string saveWith(SaveHandler&& handler) {
        const fs::path out = dir / "out.xopp";
        handler.prepareSave(doc.get(), out);
        handler.saveTo(out);
        EXPECT_EQ(handler.getErrorMessage(), "");
        return xoj::test::readXml(out);
    }
    std::string save() { return saveWith(SaveHandler()); }

    const Layer* layer() const { return doc->getPage(0)->getLayersView()[0]; }

    /// Everything of the document that can have extras
    std::vector<const xoj::Extras*> allExtras() const {
        ConstPageRef page = static_cast<const Document*>(doc.get())->getPage(0);
        std::vector<const xoj::Extras*> all{&doc->getExtras(), &page->getExtras(), &page->getBackgroundExtras(),
                                            &layer()->getExtras()};
        for (const Element* e: layer()->getElementsView()) {
            all.push_back(&e->getExtras());
        }
        return all;
    }
};

/// What a later version or a plugin might add, as written and as read
const std::string TRICKY = R"( plugin.note="{&quot;a&quot;:&apos;1 &lt; 2 &amp; 3 &gt; 2&apos;}" )"
                           R"(lines="a&#10;b&#9;c&#13;d" words="héllo ✓ ไทย 𝄞" empty="" xmlns:later="urn:x" )";
const Attributes TRICKY_VALUES = {{"plugin.note", R"({"a":'1 < 2 & 3 > 2'})"},
                                  {"lines", "a\nb\tc\rd"},
                                  {"words", "héllo ✓ ไทย 𝄞"},
                                  {"empty", ""},
                                  {"xmlns:later", "urn:x"}};

std::string tagName(TagType type) {
    const auto name = xoj::xml_tags::NAMES[type];
    return std::string(name.begin(), name.end());
}

std::string unknownOnEveryTag(TagType type) {
    return "later-" + tagName(type) + "=\"of " + tagName(type) + "\"" + TRICKY;
}

/// Every tag of `xml` has what unknownOnEveryTag() gave it
void expectAllKept(const std::string& xml) {
    size_t seen = 0;
    for (const Tag& tag: xoj::test::tagsOf(xml)) {
        ++seen;
        Attributes expected = TRICKY_VALUES;
        expected.emplace("later-" + tag.name, "of " + tag.name);
        for (const auto& [name, value]: expected) {
            const auto it = tag.attributes.find(name);
            ASSERT_NE(it, tag.attributes.end()) << "<" << tag.name << " " << name << ">";
            EXPECT_EQ(it->second, value) << "<" << tag.name << " " << name << ">";
        }
        EXPECT_TRUE(tag.repeated.empty()) << tag.name;
    }
    EXPECT_EQ(seen, 11U);  // xournal, page, background, layer, six elements and the label
}

}  // namespace

TEST(XoppExtras, unknownAttributesStayOnTheirTags) {
    Loaded first(everything(unknownOnEveryTag));
    EXPECT_TRUE(first.messages.empty());
    const std::string saved = first.save();
    expectAllKept(saved);

    Loaded second(saved);
    EXPECT_EQ(second.save(), saved);
}

TEST(XoppExtras, longValuesAreKept) {
    const std::string big(64 * 1024, 'x');
    Loaded loaded(
            everything([&](TagType type) { return type == TagType::STROKE ? "big=\"" + big + "\"" : std::string(); }));
    EXPECT_TRUE(loaded.messages.empty());
    for (const Tag& tag: xoj::test::tagsOf(loaded.save())) {
        if (tag.name == "stroke") {
            EXPECT_EQ(tag.attributes.at("big"), big);
        }
    }
}

TEST(XoppExtras, unknownPageStyleKeepsItsNameAndIsDrawnPlain) {
    Loaded loaded(R"(<xournal creator="x" fileversion="4"><page width="200" height="300">)"
                  R"(<background type="solid" color="#ffffffff" style="hexgrid" config="f1=#123456"/><layer/></page>)"
                  R"(</xournal>)");
    EXPECT_TRUE(loaded.messages.empty());
    const PageRef page = loaded.doc->getPage(0);
    EXPECT_EQ(page->getBackgroundType().format, PageTypeFormat::Plain);
    EXPECT_NE(page->getBackgroundType(), PageType(PageTypeFormat::Plain));

    auto background = [](const std::string& xml) {
        for (const Tag& tag: xoj::test::tagsOf(xml)) {
            if (tag.name == "background") {
                return tag.attributes;
            }
        }
        return Attributes{};
    };
    EXPECT_EQ(background(loaded.save()).at("style"), "hexgrid");
    EXPECT_EQ(background(loaded.save()).at("config"), "f1=#123456");

    // A copy of the page has it too, another style replaces it
    EXPECT_EQ(background(Loaded(loaded.save()).save()).at("style"), "hexgrid");
    XojPage copy(*page);
    EXPECT_EQ(copy.getBackgroundType(), page->getBackgroundType());
    page->setBackgroundType(xoj::test::writeTo(*page), PageType(PageTypeFormat::Ruled));
    EXPECT_EQ(background(loaded.save()).at("style"), "ruled");
}

TEST(XoppExtras, noKnownAttributeIsKeptAsUnknown) {
    // Each tag gets every name the parser reads on it, after the valid ones, and with a value which is none
    auto allKnown = [](TagType type) {
        std::string attributes;
        for (const char8_t* name: XmlParser::knownAttributes(type)) {
            const std::u8string_view view(name);
            attributes += " " + std::string(view.begin(), view.end()) + "=\"??\"";
        }
        EXPECT_FALSE(attributes.empty()) << tagName(type);
        return attributes;
    };
    Loaded loaded(everything(allKnown));
    for (const xoj::Extras* extras: loaded.allExtras()) {
        for (const auto& [name, value]: extras->get()) {
            ADD_FAILURE() << name << " is kept as unknown";
        }
    }
    for (const Tag& tag: xoj::test::tagsOf(loaded.save())) {
        EXPECT_TRUE(tag.repeated.empty()) << tag.name << " " << tag.repeated.front();
    }
}

namespace {
/// A document with every property set away from its default, so that the writer writes every attribute it can
void fillWithEverything(Document& doc, const fs::path& folder) {
    auto page = std::make_shared<XojPage>(300, 400);
    page->setBackgroundName(xoj::test::writeTo(*page), "paper");
    PageType type(PageTypeFormat::Ruled);
    type.config = "f1=#123456";
    page->setBackgroundType(xoj::test::writeTo(*page), type);
    Layer* layer = page->getLayers()[0];
    layer->setName(xoj::test::writeTo(*layer), "first");

    auto common = [](Element& e) {
        e.setColor(Color(0x336699U));
        e.setLink(linkFromClipboardText("https://example.org/"));
        if (auto* audio = dynamic_cast<AudioContent*>(&e)) {
            audio->setAudioFilename(u8"take.ogg");
            audio->setTimestamp(4711);
        }
    };
    const auto turned = xoj::util::Matrix::TRANSLATION(20, 30) * xoj::util::Matrix::ROTATION(0.5);

    auto stroke = std::make_unique<Stroke>();
    common(*stroke);
    stroke->setWidth(2);
    stroke->setFill(99);
    stroke->setStrokeCapStyle(StrokeCapStyle::SQUARE);
    stroke->setLineStyle(StrokeStyle::parseStyle("dash"));
    stroke->addPoint(Point(1, 2, 0.5));
    stroke->addPoint(Point(30, 40));
    layer->addElement(xoj::test::writeTo(*layer), std::move(stroke));

    for (const auto& matrix: {xoj::util::Matrix::TRANSLATION(5, 6), turned}) {
        auto text = std::make_unique<Text>();
        common(*text);
        text->setText("some words");
        text->setWrap(90);
        text->setAlignment(TextAlignment::RIGHT);
        text->setJustify(true);
        text->setBold(0, 4, true);
        text->setTransformation(matrix);
        layer->addElement(xoj::test::writeTo(*layer), std::move(text));

        auto image = std::make_unique<Image>();
        common(*image);
        gsize size = 0;
        guchar* png = g_base64_decode(PNG, &size);
        image->setImage(std::string(reinterpret_cast<const char*>(png), size));
        g_free(png);
        image->setNaturalSize({1, 1});
        image->setTransformation(matrix);
        layer->addElement(xoj::test::writeTo(*layer), std::move(image));

        auto tex = std::make_unique<TexImage>();
        common(*tex);
        tex->setText("x^2");
        tex->setTransformation(matrix);
        layer->addElement(xoj::test::writeTo(*layer), std::move(tex));
    }

    auto link = std::make_unique<Link>();
    common(*link);
    link->setText("there");
    link->setAlignment(TextAlignment::CENTER);
    layer->addElement(xoj::test::writeTo(*layer), std::move(link));

    ShapeStyle style;
    style.width = 3;
    style.fill = Color(0x80ff0000U);
    style.opacity = 0.5;
    style.lineStyle = StrokeStyle::parseStyle("dot");
    style.endHead = ArrowHead::Arrow;
    auto closed = Shape::makeClosed(ShapeKind::Rectangle, {{100, 100}, 80, 60, 0.25}, Colors::black, style);
    common(*closed);
    auto label = std::make_unique<Text>();
    label->setText("label");
    label->setAlignment(TextAlignment::LEFT);
    label->setBold(0, 2, true);
    closed->setLabel(std::move(label));
    const ShapeId target = closed->getId();
    layer->addElement(xoj::test::writeTo(*layer), std::move(closed));

    auto arrow = Shape::makeLinear(ShapeKind::Arrow, {{100, 100}, {200, 200}}, Colors::black, style);
    common(*arrow);
    arrow->setBinding(ShapeEnd::Start, {target, xoj::util::Point<double>{0.5, 0.25}});
    arrow->setBinding(ShapeEnd::End, {target + 1, std::nullopt});
    layer->addElement(xoj::test::writeTo(*layer), std::move(arrow));

    doc.addPage(xoj::test::writeTo(doc), page);
    doc.setFilepath(folder / "made.xopp");
}
}  // namespace

TEST(XoppExtras, whatThisVersionWritesIsAllKnownToIt) {
    xoj::test::TempDir dir;
    DocumentHandler handler;
    Document doc(&handler);
    fillWithEverything(doc, dir.path());
    SaveHandler saver;
    saver.prepareSave(&doc, dir / "made.xopp");
    saver.saveTo(dir / "made.xopp");
    ASSERT_EQ(saver.getErrorMessage(), "");

    Loaded loaded(xoj::test::readXml(dir / "made.xopp"));
    EXPECT_TRUE(loaded.messages.empty());
    for (const xoj::Extras* extras: loaded.allExtras()) {
        for (const auto& [name, value]: extras->get()) {
            ADD_FAILURE() << name << " is kept as unknown";
        }
    }
    const Text* label = nullptr;
    for (const Element* e: loaded.layer()->getElementsView()) {
        if (const auto* shape = dynamic_cast<const Shape*>(e); shape && shape->getLabel()) {
            label = shape->getLabel();
        }
    }
    ASSERT_NE(label, nullptr);
    EXPECT_TRUE(label->getExtras().empty());
}

TEST(XoppExtras, xojExportLeavesThemOut) {
    Loaded loaded(everything(unknownOnEveryTag));
    for (const Tag& tag: xoj::test::tagsOf(loaded.saveWith(XojExportHandler()))) {
        EXPECT_FALSE(tag.attributes.contains("plugin.note")) << tag.name;
        EXPECT_FALSE(tag.attributes.contains("later-" + tag.name)) << tag.name;
    }
}

TEST(XoppExtras, legacyXoppExportKeepsThem) {
    Loaded loaded(everything(unknownOnEveryTag));
    size_t strokes = 0;
    for (const Tag& tag: xoj::test::tagsOf(loaded.saveWith(LegacyXoppExportHandler()))) {
        EXPECT_TRUE(tag.attributes.contains("plugin.note")) << tag.name;
        // The shape is written as strokes, which get its data as they get its link
        strokes += tag.attributes.contains("later-shape") && tag.name == "stroke";
    }
    EXPECT_GE(strokes, 1U);
}

TEST(XoppExtras, copiesOfLayerPageAndDocumentKeepThem) {
    Loaded loaded(everything(unknownOnEveryTag));
    Document assigned(nullptr);
    assigned = *loaded.doc;
    const auto output = loaded.doc->copyForOutput();
    const auto expected = loaded.allExtras();
    auto expectSame = [&](const Document& doc, const XojPage& page) {
        const Layer* layer = page.getLayersView()[0];
        std::vector<const xoj::Extras*> all{&doc.getExtras(), &page.getExtras(), &page.getBackgroundExtras(),
                                            &layer->getExtras()};
        for (const Element* e: layer->getElementsView()) {
            all.push_back(&e->getExtras());
        }
        ASSERT_EQ(all.size(), expected.size());
        for (size_t i = 0; i < all.size(); ++i) {
            EXPECT_FALSE(all[i]->empty()) << i;
            EXPECT_EQ(all[i]->get(), expected[i]->get()) << i;
        }
    };
    expectSame(assigned, *static_cast<const Document&>(assigned).getPage(0));
    expectSame(*output, *static_cast<const Document&>(*output).getPage(0));
    XojPage duplicate(*static_cast<const Document*>(loaded.doc.get())->getPage(0));
    expectSame(*loaded.doc, duplicate);
}

namespace {
/// How many extras the only stroke of the document has, after loading `attributes` on it
size_t keptOnStroke(const std::string& attributes, bool expectMessage) {
    const auto start = std::chrono::steady_clock::now();
    Loaded loaded(everything([&](TagType type) { return type == TagType::STROKE ? attributes : std::string(); }));
    std::cout << "loaded in " << std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count()
              << " s\n";
    EXPECT_EQ(loaded.messages.size(), expectMessage ? 1U : 0U);
    // With something left out, saving must not replace the file
    EXPECT_EQ(loaded.doc->getFilepath().empty(), expectMessage);
    return loaded.layer()->getElementsView()[0]->getExtras().get().size();
}
}  // namespace

TEST(XoppExtras, tooMuchIsLeftOutAndSaidSo) {
    EXPECT_EQ(keptOnStroke("a=\"1\" big=\"" + std::string(64 * 1024 + 1, 'x') + "\" b=\"2\"", true), 2U);
    EXPECT_EQ(keptOnStroke(std::string(300, 'n') + "=\"1\" b=\"2\"", true), 1U);

    std::string many;
    for (int i = 0; i < 500; ++i) {
        many += " a" + std::to_string(i) + "=\"\"";
    }
    EXPECT_EQ(keptOnStroke(many, true), 64U);
    EXPECT_EQ(keptOnStroke(" a=\"\""
                           " a=\"\"",
                           false),
              1U);
}

TEST(XoppExtras, aMillionAttributesAreDealtWithSoon) {
    std::string many;
    for (int i = 0; i < 1'000'000; ++i) {
        many += " a" + std::to_string(i) + "=\"\"";
    }
    const auto start = std::chrono::steady_clock::now();
    // A newer GLib refuses such a tag, and the file does not open. An older one reads it, and it is cut short here
    try {
        EXPECT_EQ(keptOnStroke(many, true), 64U);
    } catch (const std::runtime_error& e) {
        std::cout << "refused: " << e.what() << "\n";
    }
    EXPECT_LT(std::chrono::steady_clock::now() - start, std::chrono::seconds(20));
}

TEST(XoppExtras, theWholeDocumentHasALimit) {
    const std::string value(60 * 1024, 'x');
    std::string strokes;
    for (int i = 0; i < 600; ++i) {
        strokes += R"(<stroke tool="pen" color="#000000ff" width="1" big=")" + value + "\">1 1 2 2</stroke>\n";
    }
    Loaded loaded(R"(<xournal creator="x" fileversion="4"><page width="200" height="300"><layer>)" + strokes +
                  "</layer></page></xournal>");
    EXPECT_EQ(loaded.messages.size(), 1U);
    size_t total = 0;
    for (const Element* e: loaded.layer()->getElementsView()) {
        for (const auto& [name, text]: e->getExtras().get()) {
            total += name.size() + text.size();
        }
    }
    EXPECT_GT(total, 30U << 20);
    EXPECT_LE(total, 32U << 20);
}
