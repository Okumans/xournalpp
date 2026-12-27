/*
 * Xournal++
 *
 * Data of plugins in a file: the form cannot be changed any more, so it is written out here
 *
 * @license GNU GPLv2 or later
 */

#include <algorithm>
#include <cstring>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include <glib.h>
#include <gtest/gtest.h>
#include <zip.h>

#include "control/xojfile/LegacyXoppExportHandler.h"
#include "control/xojfile/LoadHandler.h"
#include "control/xojfile/SaveHandler.h"
#include "control/xojfile/XojExportHandler.h"
#include "model/AudioAttachment.h"
#include "model/AudioContent.h"
#include "model/Document.h"
#include "model/Element.h"
#include "model/Layer.h"
#include "model/PluginData.h"
#include "model/XojPage.h"
#include "undo/EditRecorder.h"
#include "undo/UndoRedoHandler.h"

#include "DocumentEdit.h"
#include "TempDir.h"
#include "XoppXml.h"
#include "filesystem.h"

namespace {

using xoj::test::Tag;

/// A file with data of plugins, as this and all later versions have to read it
constexpr auto FILE_WITH_DATA =
        R"(<?xml version="1.0" standalone="no"?>
<xournal creator="by hand" fileversion="8" plugin.color-by-tag="{&quot;colors&quot;:{&quot;exam&quot;:16711680}}">
<page width="200" height="300" plugin.my__tags="[&quot;week 3&quot;,&quot;physics&quot;]">
<background type="solid" color="#ffffffff" style="plain"/>
<layer plugin.Notes_20f_c3_bcr_20A4="true">
<stroke tool="pen" color="#000000ff" width="1.41" plugin.color-by-tag="{&quot;tag&quot;:&quot;exam&quot;}">10 10 20 20</stroke>
<stroke tool="pen" color="#000000ff" width="1.41" plugin.color-by-tag="{&quot;tag&quot;:" plugin.other="">10 30 20 30</stroke>
<text font="Sans" size="12" x="1" y="2" color="#000000ff" plugin.color-by-tag="{ &quot;b&quot;: 1.50, &quot;a&quot;: null }">hi</text>
</layer>
</page>
</xournal>
)";

using Data = std::vector<std::map<std::string, std::string>>;

/// The attributes of plugins of each tag in turn
Data dataIn(const std::string& xml) {
    Data all;
    for (const Tag& tag: xoj::test::tagsOf(xml)) {
        auto& data = all.emplace_back();
        for (const auto& [name, value]: tag.attributes) {
            if (name.starts_with("plugin.")) {
                data.emplace(name, value);
            }
        }
        EXPECT_TRUE(tag.repeated.empty()) << tag.name;
    }
    return all;
}

struct Opened {
    explicit Opened(const std::string& xml) {
        std::ofstream(dir / "in.xopp", std::ios::binary) << xml;
        doc = loader.loadDocument(dir / "in.xopp");
    }
    std::string save(SaveHandler&& handler = SaveHandler()) {
        handler.prepareSave(doc.get(), dir / "out.xopp");
        handler.saveTo(dir / "out.xopp");
        EXPECT_EQ(handler.getErrorMessage(), "");
        return xoj::test::readXml(dir / "out.xopp");
    }

    xoj::test::TempDir dir;
    std::vector<std::string> messages;
    LoadHandler loader{&messages};  ///< Has the DocumentHandler of the document
    std::unique_ptr<Document> doc;
};

}  // namespace

TEST(PluginDataFile, surviveLoadEditCopyUndoAndSave) {
    const Data data = dataIn(FILE_WITH_DATA);
    ASSERT_EQ(data.size(), 7U);  // xournal, page, background, layer, two strokes and a text
    Opened opened(FILE_WITH_DATA);
    EXPECT_TRUE(opened.messages.empty());
    const std::string before = opened.save();
    EXPECT_EQ(dataIn(before), data);

    Document& doc = *opened.doc;
    UndoRedoHandler undoRedo(doc, nullptr);
    const PageRef page = doc.getPage(0);
    Layer& layer = *page->getLayers()[0];
    EditRecorder edit(doc);
    for (int i = 0; i < 3; ++i) {
        const Element* old = layer.getElementsView()[static_cast<size_t>(i)];
        ElementPtr changed = old->clone();
        changed->setColor(Color(0xff0000U));
        edit.insert(page, layer, old->clone());
        edit.replace(page, layer, old, std::move(changed), EditRecorder::Identity::SAME);
    }
    edit.insertLayer(page, std::unique_ptr<Layer>(layer.clone()), 1);
    edit.insertPages({std::make_shared<XojPage>(*page)}, 1);
    undoRedo.addUndoAction(edit.finish("Edit"));

    // Each tag as often as it is there now: a page with two layers, twice
    Data expected{data[0]};
    for (int pages = 0; pages < 2; ++pages) {
        expected.insert(expected.end(), {data[1], data[2]});
        for (int layers = 0; layers < 2; ++layers) {
            expected.push_back(data[3]);
            for (int copies = 0; copies < 2; ++copies) {
                expected.insert(expected.end(), {data[4], data[5], data[6]});
            }
        }
    }
    const std::string after = opened.save();
    EXPECT_EQ(dataIn(after), expected);
    undoRedo.undo();
    EXPECT_EQ(opened.save(), before);
    undoRedo.redo();
    EXPECT_EQ(opened.save(), after);
    EXPECT_EQ(Opened(after).save(), after);
}

namespace {
std::string versionOf(const std::string& xml) { return xoj::test::tagsOf(xml).at(0).attributes.at("fileversion"); }

/// The id for the name of an attribute: there is only one
std::string idFrom(const std::string& attribute) {
    std::string id;
    for (size_t i = std::string("plugin.").size(); i < attribute.size(); ++i) {
        if (attribute[i] != '_') {
            id += attribute[i];
        } else if (attribute[++i] == '_') {
            id += '_';
        } else {
            id += static_cast<char>(std::stoi(attribute.substr(i++, 2), nullptr, 16));
        }
    }
    return id;
}
}  // namespace

TEST(PluginDataFile, namesOfAttributes) {
    auto name = [](const char* id) { return xoj::PluginData(id).getAttribute(); };
    EXPECT_EQ(name("color-by-tag"), "plugin.color-by-tag");
    EXPECT_EQ(name("com.example.Tags2"), "plugin.com.example.Tags2");
    EXPECT_EQ(name("my_tags"), "plugin.my__tags");
    EXPECT_EQ(name("Notes für A4"), "plugin.Notes_20f_c3_bcr_20A4");
    EXPECT_EQ(name("a:b<\"'&>=/"), "plugin.a_3ab_3c_22_27_26_3e_3d_2f");

    // Ids which could be mistaken for each other
    std::vector<std::string> ids = {"a_b", "a__b", "a_5fb", "a__5fb", "a b", "a_20b", "a__20b",    "A b",  "_",
                                    "__",  "___",  "a-b",   "a.b",    ".a",  "ü",     "u\xcc\x88", "\xc3", "_c3"};
    for (int c = 1; c < 256; ++c) {
        ids.emplace_back(1, static_cast<char>(c));
    }
    std::set<std::string> names;
    std::set<std::string> different;
    for (const auto& id: ids) {
        const std::string attribute = xoj::PluginData(id).getAttribute();
        EXPECT_EQ(idFrom(attribute), id);
        EXPECT_TRUE(std::ranges::all_of(attribute, [](char c) { return g_ascii_isalnum(c) || strchr("._-", c); }));
        names.insert(attribute);
        different.insert(id);
    }
    EXPECT_EQ(names.size(), different.size());
}

TEST(PluginDataFile, theNumberSaysWhetherThereIsAny) {
    Opened opened(FILE_WITH_DATA);
    EXPECT_EQ(versionOf(opened.save()), "8");
    EXPECT_EQ(versionOf(opened.save(LegacyXoppExportHandler())), "6");
    EXPECT_EQ(dataIn(opened.save(LegacyXoppExportHandler())), dataIn(FILE_WITH_DATA));
    for (const auto& data: dataIn(opened.save(XojExportHandler()))) {
        EXPECT_TRUE(data.empty());
    }

    // Each place alone is enough, and with the last one it is 7 again. No plugin is there
    Document& doc = *opened.doc;
    XojPage& page = *doc.getPage(0);
    Layer& layer = *page.getLayers()[0];
    const xoj::Extras data({{"plugin.gone", "1"}});
    const xoj::Extras none({{"later", "1"}, {"plugins", "1"}});
    auto setAll = [&](const xoj::Extras& extras) {
        doc.setExtras(xoj::test::writeTo(doc), extras);
        page.setExtras(xoj::test::writeTo(doc), extras);
        page.setBackgroundExtras(xoj::test::writeTo(doc), extras);
        layer.setExtras(xoj::test::writeTo(doc), extras);
        for (const auto& e: layer.getElements()) {
            e->setExtras(extras);
        }
    };
    setAll(none);
    EXPECT_EQ(versionOf(opened.save()), "7");
    const std::vector<std::function<void(const xoj::Extras&)>> places = {
            [&](const auto& e) { doc.setExtras(xoj::test::writeTo(doc), e); },
            [&](const auto& e) { page.setExtras(xoj::test::writeTo(doc), e); },
            [&](const auto& e) { page.setBackgroundExtras(xoj::test::writeTo(doc), e); },
            [&](const auto& e) { layer.setExtras(xoj::test::writeTo(doc), e); },
            [&](const auto& e) { layer.getElements()[2]->setExtras(e); }};
    for (size_t i = 0; i < places.size(); ++i) {
        places[i](data);
        EXPECT_EQ(versionOf(opened.save()), "8") << i;
        places[i](none);
        EXPECT_EQ(versionOf(opened.save()), "7") << i;
    }
}

TEST(PluginDataFile, theSameHandlerCanWriteAnotherDocument) {
    SaveHandler handler;
    xoj::test::TempDir dir;
    Opened with(FILE_WITH_DATA);
    Opened without(R"(<xournal creator="x" fileversion="7"><page width="1" height="1"><layer/></page></xournal>)");
    for (const auto& [doc, version]: {std::pair{with.doc.get(), "8"}, std::pair{without.doc.get(), "7"}}) {
        handler.prepareSave(doc, dir / "out.xopp");
        handler.saveTo(dir / "out.xopp");
        EXPECT_EQ(versionOf(xoj::test::readXml(dir / "out.xopp")), version);
    }
}

TEST(PluginDataFile, theContainerHasTheSameNumber) {
    // A recording makes the file a container
    Opened opened(FILE_WITH_DATA);
    auto& layer = *opened.doc->getPage(0)->getLayers()[0];
    auto& stroke = dynamic_cast<AudioContent&>(*layer.getElements()[0]);
    stroke.setAudioFilename(u8"take.ogg");
    stroke.setAudioAttachment(AudioAttachment::create(fs::path(u8"take.ogg"), "sound"));
    EXPECT_EQ(versionOf(opened.save()), "8");
    int error = 0;
    zip_t* zip = zip_open(char_cast((opened.dir / "out.xopp").u8string().c_str()), ZIP_RDONLY, &error);
    ASSERT_NE(zip, nullptr);
    zip_file_t* entry = zip_fopen(zip, "META-INF/version", 0);
    char text[32] = {};
    zip_fread(entry, text, sizeof(text) - 1);
    zip_fclose(entry);
    zip_close(zip);
    EXPECT_STREQ(text, "current=8\nmin=8\n");
}

TEST(PluginDataFile, theSameNameTwice) {
    auto file = [](const std::string& attributes) {
        return R"(<xournal creator="x" fileversion="8"><page width="9" height="9" )" + attributes +
               "><layer/></page></xournal>";
    };
    Opened same(file(R"(plugin.a="1" plugin.a="1")"));
    EXPECT_TRUE(same.messages.empty());
    Opened different(file(R"(plugin.a="1" plugin.a="2" plugin.a="3")"));
    EXPECT_EQ(different.messages.size(), 1U) << "nothing is lost in silence";
    EXPECT_TRUE(different.doc->getFilepath().empty()) << "and the file is not overwritten";
    EXPECT_EQ(dataIn(different.save()).at(1), (std::map<std::string, std::string>{{"plugin.a", "1"}}));
}
