/*
 * Xournal++
 *
 * Pictures of a plugin: xoj.image() and layer:insert{kind = "image"}
 *
 * @license GNU GPLv2 or later
 */

#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include <cairo.h>

#include "model/Image.h"

#include "DamagedPng.h"
#include "LuaApiFixture.h"
#include "TinyJpeg.h"
#include "WaitFor.h"

#ifdef ENABLE_PLUGINS

namespace {

class LuaImageGtk: public LuaApiTest {
protected:
    void SetUp() override {
        if (!gtk_init_check() || gdk_display_get_default() == nullptr) {
            GTEST_SKIP() << "Requires a GTK display";
        }
        LuaApiTest::SetUp();
    }
    void TearDown() override {
        if (control) {
            LuaApiTest::TearDown();
        }
    }

    /// A plugin with the file "stamp.png" of 40 x 20 pixels in its folder
    TestPlugin& withPicture(const std::string& body, const std::string& ini = "") {
        TestPlugin& p = load("function run()\n" + body + "\nend", ini);
        cairo_surface_t* surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 40, 20);
        cairo_t* cr = cairo_create(surface);
        cairo_set_source_rgb(cr, 1, 0, 0);
        cairo_paint(cr);
        cairo_destroy(cr);
        EXPECT_EQ(cairo_surface_write_to_png(surface, (p.dir / "stamp.png").string().c_str()), CAIRO_STATUS_SUCCESS);
        cairo_surface_destroy(surface);
        std::ofstream(p.dir / "text.png") << "not a picture";
        return p;
    }

    static std::string bytesOf(const fs::path& file) {
        std::ifstream in(file, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    }
};

TEST_F(LuaImageGtk, anInsertedPictureKeepsTheBytesOfTheFile) {
    TestPlugin& p = withPicture(R"lua(
local picture = xoj.image("stamp.png")
report(picture.width, picture.height, picture.other)
xoj.document.edit("Stamp", function()
  xoj.document.currentPage().layerInUse:insert{kind = "image", image = picture, x = 10, y = 20, width = 80, height = 40}
end)
)lua");
    ASSERT_TRUE(p.call("run"));
    pump();
    EXPECT_EQ(p.output(), (std::vector<std::string>{"40 20 nil"}));
    ASSERT_EQ(elementCount(), 1U);
    const auto* element = page->getSelectedLayer()->getElementsView().front();
    ASSERT_EQ(element->getType(), ELEMENT_IMAGE);
    const auto* image = static_cast<const Image*>(element);
    EXPECT_EQ(image->getBinaryData(), bytesOf(p.dir / "stamp.png")) << "not encoded again";
    const auto bounds = image->getBoundingBox();
    EXPECT_DOUBLE_EQ(bounds.x, 10);
    EXPECT_DOUBLE_EQ(bounds.y, 20);
    EXPECT_DOUBLE_EQ(bounds.width, 80);
    EXPECT_DOUBLE_EQ(bounds.height, 40);
    undo();
    EXPECT_EQ(elementCount(), 0U);
}

/// Such a plugin cannot write a report either: the script asserts
TEST_F(LuaImageGtk, withoutThePermissionOnlyItsOwnFolderIsRead) {
    TestPlugin& p = withPicture(R"lua(
assert(xoj.image("stamp.png").width == 40)
local ok, message = pcall(xoj.image, "../outside.png")
assert(not ok and message:find("outside of the plugin's folder", 1, true), message)
)lua",
                                "permissions=\n");
    const fs::path outside = p.dir.parent_path() / "outside.png";
    fs::copy_file(p.dir / "stamp.png", outside, fs::copy_options::overwrite_existing);
    EXPECT_TRUE(p.call("run"));
    fs::remove(outside);
}

TEST_F(LuaImageGtk, aPictureWhichClaimsTooManyPixelsIsRefusedByItsHeader) {
    TestPlugin& p = withPicture(R"lua(
local ok, message = pcall(xoj.image, "huge.png")
report(ok, message)
)lua");
    // The start of the small picture, up to the end of its header, which claims 100000 x 100000 pixels
    std::string huge = bytesOf(p.dir / "stamp.png").substr(0, 33);
    for (size_t at: {16U, 20U}) {
        huge.replace(at, 4, std::string("\x00\x01\x86\xa0", 4));
    }
    std::ofstream(p.dir / "huge.png", std::ios::binary) << huge;
    ASSERT_TRUE(p.call("run"));
    ASSERT_EQ(p.output().size(), 1U);
    EXPECT_NE(p.output()[0].find("\"huge.png\" cannot be used: a picture has at most 16 megapixels"), std::string::npos)
            << p.output()[0];
}

/// A photo which says in its EXIF data that it is turned: its size is that of the picture as it is painted
TEST_F(LuaImageGtk, theSizeIsThatOfTheTurnedPicture) {
    TestPlugin& p = withPicture(R"lua(
local picture = xoj.image("turned.jpg")
report(picture.width, picture.height)
xoj.document.edit("Photo", function()
  xoj.document.currentPage().layerInUse:insert{kind = "image", image = picture, x = 10, y = 20, width = 20, height = 40}
end)
)lua");
    std::ofstream(p.dir / "turned.jpg", std::ios::binary) << xoj::test::makeTinyJpeg(true);
    ASSERT_TRUE(p.call("run"));
    pump();
    EXPECT_EQ(p.output(), (std::vector<std::string>{"2 4"}));
    ASSERT_EQ(elementCount(), 1U);
    const auto* element = page->getSelectedLayer()->getElementsView().front();
    const auto bounds = element->getBoundingBox();
    EXPECT_DOUBLE_EQ(bounds.width, 20);
    EXPECT_DOUBLE_EQ(bounds.height, 40);
}

TEST_F(LuaImageGtk, aPictureOfBytesTellsWhenItIsUnpacked) {
    TestPlugin& p = withPicture(R"lua(
picture = xoj.image({bytes = xoj.image("stamp.png").bytes}, {onReady = function(ok, message) report(ok, message) end})
report("made")
)lua");
    ASSERT_TRUE(p.call("run"));
    EXPECT_TRUE(xoj::test::waitFor([&] { return p.output().size() == 2; }));
    EXPECT_EQ(p.output(), (std::vector<std::string>{"made", "true nil"}));
}

TEST_F(LuaImageGtk, whatCannotBeReadOrInsertedIsAnError) {
    TestPlugin& p = withPicture(R"lua(
local function try(fn)
  local ok, message = pcall(fn)
  report(ok, (tostring(message):gsub("^.-:%d+: ", "")))
end
try(function() xoj.image("none.png") end)
try(function() xoj.image("text.png") end)
local picture = xoj.image("stamp.png")
for _, what in ipairs{
    {kind = "image", image = picture, x = 1, y = 1, width = 10},
    {kind = "image", image = picture, x = 1, y = 1, width = 0, height = 10},
    {kind = "image", image = "stamp.png", x = 1, y = 1, width = 10, height = 10},
    {kind = "image", image = picture, x = 1, y = 1, width = 10, height = 10, rotation = 1}} do
  try(function()
    xoj.document.edit("Stamp", function() xoj.document.currentPage().layerInUse:insert(what) end)
  end)
end
)lua");
    ASSERT_TRUE(p.call("run"));
    pump();
    const auto lines = p.output();
    const char* wanted[] = {"there is no picture \"none.png\"", "text.png", "height", "width", "image", "rotation"};
    ASSERT_EQ(lines.size(), std::size(wanted));
    for (size_t i = 0; i < lines.size(); ++i) {
        EXPECT_TRUE(lines[i].starts_with("false ")) << lines[i];
        EXPECT_NE(lines[i].find(wanted[i]), std::string::npos) << lines[i];
    }
    EXPECT_EQ(elementCount(), 0U);
}

/// Its structure is whole: only unpacking it shows that it is damaged, and that is not waited for
TEST_F(LuaImageGtk, aPictureWhosePixelsAreDamagedIsAnErrorWhenItGoesOntoAPage) {
    TestPlugin& p = withPicture(R"lua(
local picture = xoj.image("damaged.png")
report(picture.width, picture.height)
local ok, message = pcall(function()
  xoj.document.edit("Stamp", function()
    xoj.document.currentPage().layerInUse:insert{kind = "image", image = picture, x = 1, y = 1, width = 4, height = 2}
  end)
end)
report(ok, (tostring(message):gsub("^.-:%d+: ", "")))
)lua");
    fs::copy_file(p.dir / "stamp.png", p.dir / "damaged.png");
    xoj::test::damagePixelsOf(p.dir / "damaged.png");
    ASSERT_TRUE(p.call("run"));
    pump();
    const auto lines = p.output();
    ASSERT_EQ(lines.size(), 2U);
    EXPECT_EQ(lines[0], "40 20");
    EXPECT_TRUE(lines[1].starts_with("false ")) << lines[1];
    EXPECT_NE(lines[1].find("cannot be read"), std::string::npos) << lines[1];
    EXPECT_EQ(elementCount(), 0U);
}

TEST_F(LuaImageGtk, aFileWhichEndsTooSoonIsAnErrorAtOnce) {
    TestPlugin& p = withPicture(R"lua(
for _, name in ipairs{ "half.png", "half.jpg" } do
  local ok, message = pcall(xoj.image, name)
  report(ok, (tostring(message):gsub("^.-:%d+: ", "")))
end
)lua");
    const std::string png = bytesOf(p.dir / "stamp.png");
    std::ofstream(p.dir / "half.png", std::ios::binary) << png.substr(0, png.size() / 2);
    // Ends inside of the header of the picture, before any pixel
    const std::string jpeg = xoj::test::makeTinyJpeg(false);
    std::ofstream(p.dir / "half.jpg", std::ios::binary) << jpeg.substr(0, jpeg.find("\xff\xda"));
    ASSERT_TRUE(p.call("run"));
    pump();
    const auto lines = p.output();
    ASSERT_EQ(lines.size(), 2U);
    for (const auto& line: lines) {
        EXPECT_TRUE(line.starts_with("false ")) << line;
        EXPECT_NE(line.find("cannot be read"), std::string::npos) << line;
    }
}

}  // namespace

#endif
