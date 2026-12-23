/*
 * Xournal++
 *
 * Helpers of the tests that save notebooks and look at what is on disk
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <memory>
#include <string>
#include <system_error>
#include <vector>

#include <gtest/gtest.h>
#include <zip.h>

#include "control/xojfile/LoadHandler.h"
#include "control/xojfile/SaveHandler.h"
#include "model/Document.h"
#include "util/StringUtils.h"

#include "filesystem.h"

namespace xoj::test {

struct TempDir {
    fs::path path;
    explicit TempDir(const char* name): path(fs::temp_directory_path() / name) {
        remove();
        fs::create_directories(path);
    }
    ~TempDir() { remove(); }
    void remove() const {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
};

inline std::unique_ptr<Document> loadWithoutErrors(const fs::path& path) {
    std::vector<std::string> errors;
    LoadHandler loader(&errors);
    auto doc = loader.loadDocument(path);
    EXPECT_EQ(errors, std::vector<std::string>{});
    return doc;
}

inline void save(Document& doc, const fs::path& target) {
    SaveHandler saver;
    saver.prepareSave(&doc, target);
    saver.saveTo(target);
    ASSERT_TRUE(saver.getErrorMessage().empty()) << saver.getErrorMessage();
    saver.updateDocumentInfo(&doc);
    doc.setFilepath(target);
}

inline zip_t* openZip(const fs::path& path) {
    int err = 0;
    return zip_open(char_cast(path.u8string().c_str()), 0, &err);
}

/// The bytes of one entry. Fails the test (and gives "") if there is no such entry or `path` is not a ZIP.
inline std::string readZipEntry(const fs::path& path, const char* entry) {
    zip_t* zip = openZip(path);
    if (!zip) {
        ADD_FAILURE() << path << " is not a ZIP file";
        return {};
    }
    std::string res;
    zip_stat_t stat{};
    if (zip_stat(zip, entry, 0, &stat) == 0) {
        zip_file_t* file = zip_fopen(zip, entry, 0);
        res.resize(stat.size);
        EXPECT_EQ(zip_fread(file, res.data(), res.size()), static_cast<zip_int64_t>(res.size()));
        zip_fclose(file);
    } else {
        ADD_FAILURE() << "no entry " << entry << " in " << path;
    }
    zip_discard(zip);
    return res;
}

inline void writeZipEntry(const fs::path& path, const char* entry, const std::string& data) {
    zip_t* zip = openZip(path);
    ASSERT_NE(zip, nullptr);
    zip_source_t* source = zip_source_buffer(zip, data.data(), data.size(), 0);
    ASSERT_GE(zip_file_add(zip, entry, source, ZIP_FL_OVERWRITE), 0);
    ASSERT_EQ(zip_close(zip), 0);
}

}  // namespace xoj::test
