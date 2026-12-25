/*
 * Xournal++
 *
 * This file is part of the Xournal UnitTests
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */


#include <filesystem>

#include <gtest/gtest.h>

#include "util/PathUtil.h"
#include "util/raii/CStringWrapper.h"

#include "filesystem.h"


TEST(UtilPath, testUnsupportedUri) {
    auto a = Util::fromUri("http://localhost/test.txt");
    EXPECT_EQ(true, !a);
    auto b = Util::fromUri("file://invalid");
    EXPECT_EQ(true, !b);
}

TEST(UtilPath, testPathFromUri) {
    auto b = Util::fromUri("file:///tmp/test.txt");
    EXPECT_EQ(false, !b);
    EXPECT_EQ(G_DIR_SEPARATOR_S + std::string("tmp") + G_DIR_SEPARATOR_S + std::string("test.txt"), b->string());
}

TEST(UtilPath, testPathIsChildOf) {
    EXPECT_TRUE(Util::isChildOrEquivalent("C:/Users/Subdir", "C:/Users"));
    EXPECT_TRUE(Util::isChildOrEquivalent("C:/Users/Subdir", "C:/Users/"));
    EXPECT_TRUE(Util::isChildOrEquivalent("C:/Users/Subdir/", "C:/Users/"));
    EXPECT_TRUE(Util::isChildOrEquivalent("C:/Users/Subdir/", "C:/Users"));
    EXPECT_TRUE(Util::isChildOrEquivalent("C:/Users/Subdir/", "C:/Users/Subdir/"));
    EXPECT_TRUE(Util::isChildOrEquivalent("D:/Users/Subdir", "D:/Users"));
    EXPECT_TRUE(!Util::isChildOrEquivalent("D:/Users/Subdir", "D:/users"));

    EXPECT_TRUE(!Util::isChildOrEquivalent("C:/A/B", "C:/B/A"));
    EXPECT_TRUE(!Util::isChildOrEquivalent("C:/B/A", "C:/A/B"));

    EXPECT_TRUE(!Util::isChildOrEquivalent("D:/Users/Subdir", "C:/Users"));
    EXPECT_TRUE(!Util::isChildOrEquivalent("D:/Users/Subdir", "C:/Users"));

    // Todo add a symlink test
}

TEST(UtilPath, testClearExtensions) {
    // These tests use the preferred separator (i.e. "\\" on Windows and "/" on POSIX)
    auto a = fs::path("C:") / "test" / "abc" / "xyz.txt";
    fs::path old_path(a);
    Util::clearExtensions(a);
    EXPECT_EQ(old_path.string(), a.string());

    a = fs::path("C:") / "test" / "abc" / "xyz";
    old_path = a;
    a += ".xopp";
    Util::clearExtensions(a);
    EXPECT_EQ(old_path.string(), a.string());


    // The following tests use the generic separator which works on all systems
    auto b = fs::path("/test/asdf.TXT");
    Util::clearExtensions(b);
    EXPECT_EQ(std::string("/test/asdf.TXT"), b.string());
    Util::clearExtensions(b, ".txt");
    EXPECT_EQ(std::string("/test/asdf"), b.string());

    b = fs::path("/test/asdf.asdf/asdf");
    Util::clearExtensions(b);
    EXPECT_EQ(std::string("/test/asdf.asdf/asdf"), b.string());

    b = fs::path("/test/asdf.PDF");
    Util::clearExtensions(b);
    EXPECT_EQ(std::string("/test/asdf.PDF"), b.string());
    Util::clearExtensions(b, ".pdf");
    EXPECT_EQ(std::string("/test/asdf"), b.string());

    b = fs::path("/test/asdf.PDF.xoj");
    Util::clearExtensions(b);
    EXPECT_EQ(std::string("/test/asdf.PDF"), b.string());

    b = fs::path("/test/asdf.PDF.xoj");
    Util::clearExtensions(b, ".Pdf");
    EXPECT_EQ(std::string("/test/asdf"), b.string());

    b = fs::path("/test/asdf.pdf.pdf");
    Util::clearExtensions(b, ".pdf");
    EXPECT_EQ(std::string("/test/asdf.pdf"), b.string());

    b = fs::path("/test/asdf.xopp.xopp");
    Util::clearExtensions(b);
    EXPECT_EQ(std::string("/test/asdf.xopp"), b.string());

    b = fs::path("/test/asdf.PDF.xopp");
    Util::clearExtensions(b);
    EXPECT_EQ(std::string("/test/asdf.PDF"), b.string());

    b = fs::path("/test/asdf.SVG.xopp");
    Util::clearExtensions(b, ".svg");
    EXPECT_EQ(std::string("/test/asdf"), b.string());

    b = fs::path("/test/asdf.xoj");
    Util::clearExtensions(b);
    EXPECT_EQ(std::string("/test/asdf"), b.string());

    b = fs::path("/test/asdf.xopp");
    Util::clearExtensions(b);
    EXPECT_EQ(std::string("/test/asdf"), b.string());

    b = fs::path("/test/asdf.pdf");
    Util::clearExtensions(b);
    EXPECT_EQ(std::string("/test/asdf.pdf"), b.string());
}

TEST(UtilPath, siblingFileKeepsShortNames) {
    const fs::path file = fs::path("folder") / "note.xopp";
    EXPECT_EQ(Util::siblingFile(file, "", ".tmp"), fs::path("folder") / "note.xopp.tmp");
    EXPECT_EQ(Util::siblingFile(file, ".", ".autosave.xopp"), fs::path("folder") / ".note.xopp.autosave.xopp");
    EXPECT_EQ(Util::siblingFile("note.xopp", "", "~"), fs::path("note.xopp~"));
}

TEST(UtilPath, siblingFileCutsLongNames) {
    std::u8string thai;
    for (int i = 0; i < 83; ++i) {
        thai += u8"\u0e01";
    }
    for (const auto& name: {std::u8string(250, u8'n'), thai, thai.substr(3) + u8"ab"}) {
        const fs::path file = fs::path("folder") / (name + u8".xopp");
        const fs::path sibling = Util::siblingFile(file, ".", ".autosave.xopp");
        const std::u8string result = sibling.filename().u8string();
        EXPECT_EQ(sibling.parent_path(), file.parent_path());
        EXPECT_LE(result.size(), 235U);
        EXPECT_TRUE(result.starts_with(u8"." + name.substr(0, 60)));
        EXPECT_TRUE(result.ends_with(u8".autosave.xopp"));
        EXPECT_TRUE(g_utf8_validate(reinterpret_cast<const char*>(result.data()), as_signed(result.size()), nullptr));
        EXPECT_EQ(sibling, Util::siblingFile(file, ".", ".autosave.xopp")) << "the same every time";
        EXPECT_LE(Util::siblingFile(sibling, "", ".swap").filename().u8string().size(), 235U);
    }
    // They differ only in what is cut
    EXPECT_NE(Util::siblingFile(std::string(240, 'n') + "1.xopp", "", ".tmp"),
              Util::siblingFile(std::string(240, 'n') + "2.xopp", "", ".tmp"));
}

TEST(UtilPath, normalizeAssetPath) {
    auto p = fs::path();

#ifdef _WIN32
    // Test \\ to / conversion + not relative

    // Test, if the implementation of std::filesystem::proximate and std::filesystem::relative resolves "/" and "\\" to
    // the same path
    EXPECT_EQ(std::filesystem::proximate("D:/home/freddy", "C:/home"),
              std::filesystem::proximate("D:\\home\\freddy", "C:\\home"));
    EXPECT_EQ(std::filesystem::relative("D:/home/freddy", "C:/home"),
              std::filesystem::relative("D:\\home\\freddy", "C:\\home"));

    p = Util::normalizeAssetPath("C:\\dir\\file.txt", "D:", Util::PathStorageMode::AS_RELATIVE_PATH);
    EXPECT_EQ(std::u8string_view(u8"C:/dir/file.txt"), p.u8string());
    p = Util::normalizeAssetPath("C:\\dir\\file.txt", "D:\\base", Util::PathStorageMode::AS_RELATIVE_PATH);
    EXPECT_EQ(std::u8string_view(u8"C:/dir/file.txt"), p.u8string());

    p = Util::normalizeAssetPath("C:/dir/file.txt", "D:", Util::PathStorageMode::AS_RELATIVE_PATH);
    EXPECT_EQ(std::u8string_view(u8"C:/dir/file.txt"), p.u8string());
    p = Util::normalizeAssetPath("C:/dir/file.txt", "D:/base", Util::PathStorageMode::AS_RELATIVE_PATH);
    EXPECT_EQ(std::u8string_view(u8"C:/dir/file.txt"), p.u8string());

    // Test \\ to / conversion + relative
    p = Util::normalizeAssetPath("C:\\dir\\file.txt", "C:\\dir", Util::PathStorageMode::AS_RELATIVE_PATH);
    EXPECT_EQ(std::u8string_view(u8"file.txt"), p.u8string());
    p = Util::normalizeAssetPath("C:\\dir\\file.txt", "C:\\base", Util::PathStorageMode::AS_RELATIVE_PATH);
    EXPECT_EQ(std::u8string_view(u8"../dir/file.txt"), p.u8string());

    p = Util::normalizeAssetPath("C:\\dir\\..\\dir2\\.\\dir3\\..\\file.txt", "C:\\base",
                                 Util::PathStorageMode::AS_RELATIVE_PATH);
    EXPECT_EQ(std::u8string_view(u8"../dir2/file.txt"), p.u8string());
    p = Util::normalizeAssetPath("C:\\dir\\..\\dir2\\.\\dir3\\..\\file.txt", "C:\\base",
                                 Util::PathStorageMode::AS_ABSOLUTE_PATH);
    EXPECT_EQ(std::u8string_view(u8"C:/dir2/file.txt"), p.u8string());

    auto current = fs::current_path();
    auto gen = fs::weakly_canonical((current / "..\\dir\\file.txt")).generic_u8string();
    // relative asset path
    p = Util::normalizeAssetPath("..\\dir\\file.txt", "H:", Util::PathStorageMode::AS_RELATIVE_PATH);
    EXPECT_EQ(gen, p.u8string());

    p = Util::normalizeAssetPath(".\\file.txt", fs::current_path(), Util::PathStorageMode::AS_RELATIVE_PATH);
    EXPECT_EQ(std::u8string_view(u8"file.txt"), p.u8string());
#else
    p = Util::normalizeAssetPath("/dir/file.txt", "/", Util::PathStorageMode::AS_RELATIVE_PATH);
    EXPECT_EQ(std::u8string_view(u8"dir/file.txt"), p.u8string());

    p = Util::normalizeAssetPath("/dir/file.txt", "/base", Util::PathStorageMode::AS_RELATIVE_PATH);
    EXPECT_EQ(std::u8string_view(u8"../dir/file.txt"), p.u8string());

    p = Util::normalizeAssetPath("/dir/../dir2/./dir3/../file.txt", "/base", Util::PathStorageMode::AS_RELATIVE_PATH);
    EXPECT_EQ(std::u8string_view(u8"../dir2/file.txt"), p.u8string());

    p = Util::normalizeAssetPath("../../dir/../dir2/./dir3/../file.txt", {}, Util::PathStorageMode::AS_RELATIVE_PATH);
    EXPECT_EQ(std::u8string_view(u8"../../dir2/file.txt"), p.u8string());

    p = Util::normalizeAssetPath("/dir/../dir2/./dir3/../file.txt", "/base", Util::PathStorageMode::AS_ABSOLUTE_PATH);
    EXPECT_EQ(std::u8string_view(u8"/dir2/file.txt"), p.u8string());

    p = Util::normalizeAssetPath("dir/file.txt", "dir/..", Util::PathStorageMode::AS_RELATIVE_PATH);
    EXPECT_EQ(std::u8string_view(u8"dir/file.txt"), p.u8string());

    // do not return empty if asset_path is relative
    p = Util::normalizeAssetPath("../dir/file.txt", "/", Util::PathStorageMode::AS_RELATIVE_PATH);
    EXPECT_TRUE(!p.empty());

    p = Util::normalizeAssetPath("../dir/file.txt", "/base", Util::PathStorageMode::AS_RELATIVE_PATH);
    EXPECT_TRUE(!p.empty());

    // symlinks are not resolved
    if (!fs::exists("xournalpp-test-symlink")) {
        fs::create_directory_symlink("../dir", "xournalpp-test-symlink");
        p = Util::normalizeAssetPath("xournalpp-test-symlink/file.txt", "base",
                                     Util::PathStorageMode::AS_RELATIVE_PATH);
        EXPECT_EQ(std::u8string_view(u8"../xournalpp-test-symlink/file.txt"), p.u8string());
        fs::remove("xournalpp-test-symlink");
    } else {
        FAIL() << "File named \"xournalpp-test-symlink\" already exists";
    }

#endif
}

TEST(UtilPath, pathGFilenameConvertion) {
    auto test = [](const char8_t* str) {
        fs::path p = fs::path(str);
        auto gf = xoj::util::OwnedCString::assumeOwnership(
                g_filename_from_utf8(char_cast(str), -1, nullptr, nullptr, nullptr));

        EXPECT_EQ(p.u8string(), str);
        EXPECT_STREQ(Util::toGFilename(p).c_str(), gf.get());
        EXPECT_EQ(p, Util::fromGFilename(gf.get()));

        xoj::util::GObjectSPtr<GFile> gfile(g_file_new_for_path(gf.get()), xoj::util::adopt);
        EXPECT_TRUE(g_file_equal(Util::toGFile(p).get(), gfile.get()));
        EXPECT_EQ(fs::absolute(p), fs::absolute(Util::fromGFile(gfile.get())));

        EXPECT_EQ(fs::absolute(p), fs::absolute(Util::fromUri(Util::toUri(p).value()).value()));
    };
    test(u8"foo/µbar/Ñ/ë€ds测试q.pdf");
    test(u8"/foo/µbar/Ñ/ë€ds测试q.pdf");
}
