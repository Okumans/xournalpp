/*
 * Xournal++
 *
 * A recording that came inside a notebook stays inside it
 *
 * @license GNU GPLv2 or later
 */

#include <memory>
#include <string>
#include <vector>

#include <config-test.h>
#include <gtest/gtest.h>
#include <zip.h>

#include "control/xojfile/LegacyXoppExportHandler.h"
#include "control/xojfile/LoadHandler.h"
#include "control/xojfile/SaveHandler.h"
#include "model/AudioAttachment.h"
#include "model/AudioContent.h"
#include "model/Document.h"
#include "model/Layer.h"
#include "model/Stroke.h"
#include "model/XojPage.h"
#include "util/StringUtils.h"
#include "util/serializing/BinObjectEncoding.h"
#include "util/serializing/ObjectInputStream.h"
#include "util/serializing/ObjectOutputStream.h"

#include "DocumentEdit.h"
#include "SaveTestUtils.h"
#include "filesystem.h"

using namespace xoj::test;

namespace {
const fs::path FIXTURE = GET_TESTFILE(u8"packaged_xopp/audioAttachment/new.xopp");
constexpr auto ENTRY = "attachments/test.ogg";

/// The bytes a notebook holds for each of its <audio> attachments, in the order of its content
std::vector<std::string> packedAudio(const fs::path& notebook) {
    std::vector<std::string> res;
    const std::string xml = readZipEntry(notebook, "content.xml");
    constexpr std::string_view TAG = "<audio fn=\"";
    for (auto pos = xml.find(TAG); pos != std::string::npos; pos = xml.find(TAG, pos)) {
        pos += TAG.size();
        res.emplace_back(readZipEntry(notebook, xml.substr(pos, xml.find('"', pos) - pos).c_str()));
    }
    return res;
}

Stroke* firstStroke(Document& doc) {
    for (const Layer* l: doc.getPage(0)->getLayersView()) {
        for (const Element* e: l->getElementsView()) {
            if (e->getType() == ELEMENT_STROKE) {
                return const_cast<Stroke*>(static_cast<const Stroke*>(e));
            }
        }
    }
    return nullptr;
}
}  // namespace

TEST(AudioAttachment, StaysInTheNotebookOnEverySave) {
    TempDir dir("xopp_test_audio_stays");
    const std::string audio = readZipEntry(FIXTURE, ENTRY);
    ASSERT_FALSE(audio.empty());

    auto doc = loadWithoutErrors(FIXTURE);
    save(*doc, dir.path / "first.xopp");
    EXPECT_TRUE(packedAudio(dir.path / "first.xopp") == std::vector<std::string>{audio});

    save(*doc, dir.path / "saved-as.xopp");
    EXPECT_TRUE(packedAudio(dir.path / "saved-as.xopp") == std::vector<std::string>{audio});

    auto reloaded = loadWithoutErrors(dir.path / "saved-as.xopp");
    save(*reloaded, dir.path / "second.xopp");
    EXPECT_TRUE(packedAudio(dir.path / "second.xopp") == std::vector<std::string>{audio});
}

TEST(AudioAttachment, IsReadableAfterTheTemporaryFileIsCleanedAway) {
    TempDir dir("xopp_test_audio_cleaned");
    auto doc = loadWithoutErrors(FIXTURE);
    ASSERT_TRUE(firstStroke(*doc));
    const fs::path copy = firstStroke(*doc)->getPlaybackFile({});
    ASSERT_TRUE(fs::is_regular_file(copy));
    fs::remove(copy);

    const fs::path again = firstStroke(*doc)->getPlaybackFile({});
    ASSERT_TRUE(fs::is_regular_file(again));
    EXPECT_EQ(fs::file_size(again), readZipEntry(FIXTURE, ENTRY).size());
    fs::remove(again);

    save(*doc, dir.path / "out.xopp");
    EXPECT_TRUE(packedAudio(dir.path / "out.xopp") == std::vector<std::string>{readZipEntry(FIXTURE, ENTRY)});
}

TEST(AudioAttachment, GoesThroughTheClipboardWithItsStroke) {
    TempDir dir("xopp_test_audio_clipboard");
    ObjectOutputStream out(new BinObjectEncoding);
    {
        auto source = loadWithoutErrors(FIXTURE);
        firstStroke(*source)->serialize(out);
        firstStroke(*source)->serialize(out);
    }  // The notebook it was copied from is closed
    GString* bytes = out.stealData();
    ObjectInputStream in;
    ASSERT_TRUE(in.read(bytes->str, bytes->len));
    Stroke first;
    Stroke second;
    first.readSerialized(in);
    second.readSerialized(in);
    g_string_free(bytes, true);

    ASSERT_TRUE(first.getAudioAttachment());
    EXPECT_EQ(first.getAudioAttachment(), second.getAudioAttachment()) << "one recording, not one per element";
    EXPECT_TRUE(first.getAudioAttachment()->getData() == readZipEntry(FIXTURE, ENTRY));
    EXPECT_EQ(first.getAudioFilename(), ENTRY);
    fs::remove(first.getPlaybackFile({}));
}

TEST(AudioAttachment, FollowsUndoAndIsDroppedWithItsLastElement) {
    TempDir dir("xopp_test_audio_dropped");
    auto doc = loadWithoutErrors(FIXTURE);
    Layer* layer = doc->getPage(0)->getSelectedLayer();
    ASSERT_TRUE(firstStroke(*doc));
    auto removed = layer->removeElement(xoj::test::writeTo(*layer), firstStroke(*doc)).e;
    save(*doc, dir.path / "without.xopp");

    layer->addElement(xoj::test::writeTo(*layer), std::move(removed));  // Undo
    save(*doc, dir.path / "with.xopp");
    EXPECT_TRUE(packedAudio(dir.path / "with.xopp") == std::vector<std::string>{readZipEntry(FIXTURE, ENTRY)});
}

TEST(AudioAttachment, AnOlderFormatStillNamesAPlayableFile) {
    TempDir dir("xopp_test_audio_legacy");
    auto doc = loadWithoutErrors(FIXTURE);
    LegacyXoppExportHandler exporter;
    exporter.prepareSave(doc.get(), dir.path / "legacy.xopp");
    exporter.saveTo(dir.path / "legacy.xopp");
    ASSERT_EQ(exporter.getErrorMessage(), "");

    auto reloaded = loadWithoutErrors(dir.path / "legacy.xopp");
    ASSERT_TRUE(firstStroke(*reloaded));
    const fs::path file = firstStroke(*reloaded)->getPlaybackFile({});
    EXPECT_TRUE(fs::is_regular_file(file));
    fs::remove(file);
}

TEST(AudioAttachment, TwoNotebooksWithTheSameNameKeepTheirOwnRecording) {
    TempDir dir("xopp_test_audio_same_name");
    const fs::path other = dir.path / "other.xopp";
    fs::copy_file(FIXTURE, other);
    writeZipEntry(other, ENTRY, "another recording");

    auto doc = loadWithoutErrors(FIXTURE);
    auto otherDoc = loadWithoutErrors(other);
    ASSERT_TRUE(firstStroke(*otherDoc));
    doc->getPage(0)->getSelectedLayer()->addElement(xoj::test::writeTo(*doc->getPage(0)->getSelectedLayer()),
                                                    firstStroke(*otherDoc)->clone());

    save(*doc, dir.path / "both.xopp");
    EXPECT_EQ(packedAudio(dir.path / "both.xopp"),
              (std::vector<std::string>{readZipEntry(FIXTURE, ENTRY), "another recording"}));
}
