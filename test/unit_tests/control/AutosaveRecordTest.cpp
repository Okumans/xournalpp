/*
 * Xournal++
 *
 * Which autosaves are offered at the next start, and which are not
 *
 * @license GNU GPLv2 or later
 */

#include <chrono>
#include <deque>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include <glib.h>
#include <gtest/gtest.h>

#include "control/AutosaveRecord.h"
#include "control/CrashHandler.h"
#include "control/WorkRecovery.h"
#include "model/Document.h"
#include "model/DocumentHandler.h"
#include "model/XojPage.h"
#include "util/FileLock.h"
#include "util/PathUtil.h"

#include "DocumentEdit.h"
#include "SystemCalls.h"
#include "filesystem.h"

using namespace std::chrono_literals;

namespace {

class AutosaveRecordTest: public ::testing::Test {
protected:
    void SetUp() override {
        gchar* raw = g_dir_make_tmp("xopp-autosave-record-XXXXXX", nullptr);
        ASSERT_NE(raw, nullptr);
        dir = raw;
        g_free(raw);
        folder = dir / "records";
        fs::create_directories(folder);
        fs::create_directories(dir / "notes");
    }
    void TearDown() override {
        std::error_code ec;
        fs::remove_all(dir, ec);
    }

    AutosaveRecord::Work work(const std::string& name, bool withFiles = true) {
        AutosaveRecord::Work work{dir / "notes" / ("." + name + ".autosave.xopp"), dir / "notes" / (name + ".xopp")};
        if (withFiles) {
            std::ofstream(work.document) << "document";
            std::ofstream(work.autosave) << "autosave";
        }
        return work;
    }

    /// As a killed program leaves it: its lock is free
    AutosaveRecord::Work leaveBehind(const std::string& name, bool withFiles = true) {
        auto result = work(name, withFiles);
        EXPECT_TRUE(AutosaveRecord(folder).write(result) || !withFiles);
        return result;
    }

    std::deque<WorkRecovery::Leftover> find() {
        return WorkRecovery::findAutosaves(AutosaveRecord::claimLeftovers(folder));
    }

    size_t filesInFolder() const {
        return static_cast<size_t>(std::distance(fs::directory_iterator(folder), fs::directory_iterator()));
    }

    fs::path dir;
    fs::path folder;
};

TEST_F(AutosaveRecordTest, aLockIsHeldByOneOnly) {
    const auto path = dir / "a.lock";
    auto first = FileLock::tryAcquire(path);
    ASSERT_TRUE(first);
    EXPECT_FALSE(FileLock::tryAcquire(path));

    auto moved = std::move(*first);
    first.reset();
    EXPECT_FALSE(FileLock::tryAcquire(path)) << "the lock goes with the object it was moved to";

    std::move(moved).remove();
    EXPECT_FALSE(fs::exists(path));
    EXPECT_TRUE(FileLock::tryAcquire(path));
    EXPECT_FALSE(FileLock::tryAcquire(dir / "missing" / "a.lock"));
}

TEST_F(AutosaveRecordTest, theWorkOfADeadProgramIsFound) {
    const auto left = leaveBehind("dead");
    const auto found = find();
    ASSERT_EQ(found.size(), 1U);
    EXPECT_EQ(found[0].record.getWork(), left);
}

TEST_F(AutosaveRecordTest, theWorkOfARunningProgramIsNot) {
    AutosaveRecord running(folder);
    ASSERT_TRUE(running.write(work("running")));
    EXPECT_TRUE(find().empty());
    EXPECT_TRUE(running.isStored());
    EXPECT_EQ(filesInFolder(), 2U);
}

TEST_F(AutosaveRecordTest, whatOneProgramAsksAboutNoOtherDoes) {
    leaveBehind("dead");
    auto asking = find();
    ASSERT_EQ(asking.size(), 1U);
    EXPECT_TRUE(find().empty());
    asking.clear();  // "Later"
    EXPECT_EQ(find().size(), 1U);
}

#ifndef _WIN32  // There an open file cannot be deleted
/// Two programs start at once. The first one is done with the record, but could not delete it: see clear()
TEST_F(AutosaveRecordTest, aRecordWhoseLockIsDeletedMeanwhileIsOfferedByOneProgramOnly) {
    const auto left = leaveBehind("dead");
    xoj::test::beforeFlock = [&]() {
        auto other = AutosaveRecord::claimLeftovers(folder);
        ASSERT_EQ(other.size(), 1U);
        const fs::path file = folder / (other[0].getId() + ".ini");
        fs::copy_file(file, dir / "kept");
        other[0].clear();
        fs::rename(dir / "kept", file);
    };
    const auto asking = find();
    ASSERT_EQ(asking.size(), 1U);
    EXPECT_EQ(asking[0].record.getWork(), left);
    EXPECT_TRUE(find().empty()) << "two programs would restore the same work";
}
#endif

TEST_F(AutosaveRecordTest, aClearedRecordLeavesNothing) {
    AutosaveRecord record(folder);
    ASSERT_TRUE(record.write(work("one")));
    const auto id = record.getId();
    EXPECT_FALSE(id.empty());
    ASSERT_TRUE(record.write(work("two")));
    EXPECT_EQ(record.getId(), id);
    record.clear();
    EXPECT_EQ(filesInFolder(), 0U);
    EXPECT_FALSE(record.getWork());
    record.clear();

    ASSERT_TRUE(record.write(work("three")));
    EXPECT_NE(record.getId(), id);
}

TEST_F(AutosaveRecordTest, anyPathAndAnUntitledDocumentAreRead) {
    std::vector<AutosaveRecord::Work> all = {{dir / "7.autosave.xopp", {}}};
    all.push_back({dir / u8"n\u00f6t=e;.xopp", dir / u8"caf\u00e9 [x].xopp"});
#ifndef _WIN32
    // Any bytes make a file name. Where names are in another encoding than UTF-8, Util::GFilename refuses such ones.
    if (g_get_filename_charsets(nullptr)) {
        all.push_back({dir / "n\xf6t=e;\n.xopp", dir / "caf\xe9 [x].xopp"});
    }
#endif
    for (const auto& work: all) {
        ASSERT_TRUE(AutosaveRecord(folder).write(work));
        auto records = AutosaveRecord::claimLeftovers(folder);
        ASSERT_EQ(records.size(), 1U);
        EXPECT_EQ(records[0].getWork(), work);
        records[0].clear();
    }
}

TEST_F(AutosaveRecordTest, theNewestIsFirstAndANewerDocumentIsNoticed) {
    const auto now = fs::file_time_type::clock::now();
    const auto older = leaveBehind("older");
    fs::last_write_time(older.autosave, now - 2h);
    fs::last_write_time(older.document, now - 1h);
    const auto newer = leaveBehind("newer");
    fs::last_write_time(newer.autosave, now - 1h);
    fs::last_write_time(newer.document, now - 2h);
    const auto gone = leaveBehind("gone");
    fs::last_write_time(gone.autosave, now - 3h);
    fs::remove(gone.document);

    const auto found = find();
    ASSERT_EQ(found.size(), 3U);
    EXPECT_EQ(found[0].record.getWork(), newer);
    EXPECT_FALSE(found[0].documentIsNewer);
    EXPECT_EQ(found[1].record.getWork(), older);
    EXPECT_TRUE(found[1].documentIsNewer);
    EXPECT_EQ(found[2].record.getWork(), gone);
    EXPECT_FALSE(found[2].documentIsNewer);
}

TEST_F(AutosaveRecordTest, aVanishedFileIsForgottenButNotAVanishedFolder) {
    fs::remove(leaveBehind("deleted").autosave);
    EXPECT_TRUE(find().empty());
    EXPECT_EQ(filesInFolder(), 0U);

    const auto away = leaveBehind("away");
    fs::rename(dir / "notes", dir / "unplugged");
    EXPECT_TRUE(find().empty());
    fs::rename(dir / "unplugged", dir / "notes");
    const auto found = find();
    ASSERT_EQ(found.size(), 1U);
    EXPECT_EQ(found[0].record.getWork(), away);
}

TEST_F(AutosaveRecordTest, damagedRecordsAreSkipped) {
    std::ofstream(folder / "empty.ini") << "";
    std::ofstream(folder / "garbage.ini") << std::string(300, '\0') << "\xff\xfe";
    std::ofstream(folder / "nouri.ini") << "[Autosave]\nfile=nonsense\n";
    std::ofstream(folder / "baddocument.ini") << "[Autosave]\nfile=file:///a.xopp\ndocument=nonsense\n";
    const auto good = leaveBehind("good");
    const auto found = find();
    ASSERT_EQ(found.size(), 1U);
    EXPECT_EQ(found[0].record.getWork(), good);
}

TEST_F(AutosaveRecordTest, aFolderWhichCannotBeUsedIsNoError) {
    AutosaveRecord record(dir / "missing");
    const auto w = work("doc");
    EXPECT_FALSE(record.write(w));
    EXPECT_EQ(record.getWork(), w) << "the program still knows its own file";
    EXPECT_FALSE(record.isStored());
    record.clear();
    EXPECT_TRUE(AutosaveRecord::claimLeftovers(dir / "missing").empty());
}

TEST_F(AutosaveRecordTest, theEmergencySaveNotesTheRecordOfItsDocument) {
    DocumentHandler handler;
    Document doc(&handler);
    doc.addPage(xoj::test::writeTo(doc), std::make_shared<XojPage>(100, 100));
    const auto note = AutosaveRecord::emergencySaveNote(Util::getStateSubfolder("autosaves"));
    const auto read = [&] {
        std::ifstream in(note, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(in), {});
    };
    setEmergencyDocument(&doc);
    setEmergencyRecord("0123-abcd");
    emergencySave();
    EXPECT_EQ(read(), "0123-abcd");
    setEmergencyRecord("");
    emergencySave();
    EXPECT_FALSE(fs::exists(note)) << "the note of the last crash is not true for this one";
    setEmergencyDocument(nullptr);
    fs::remove(Util::getConfigFile("emergencysave.xopp"));
}

}  // namespace
