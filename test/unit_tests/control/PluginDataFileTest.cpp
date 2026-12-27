/*
 * Xournal++
 *
 * Data of plugins in a file: the form cannot be changed any more, so it is written out here
 *
 * @license GNU GPLv2 or later
 */

#include <fstream>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "control/xojfile/LoadHandler.h"
#include "control/xojfile/SaveHandler.h"
#include "model/Document.h"
#include "model/Element.h"
#include "model/Layer.h"
#include "model/XojPage.h"
#include "undo/EditRecorder.h"
#include "undo/UndoRedoHandler.h"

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
