/*
 * Xournal++
 *
 * util/PngChunk: put a chunk into a PNG, read it out, remove it, and survive any broken or random bytes
 *
 * @license GNU GPLv2 or later
 */

#include <cstddef>
#include <cstdint>
#include <memory>
#include <random>
#include <string>
#include <string_view>
#include <vector>

#include <cairo.h>
#include <gtest/gtest.h>

#include "model/ImageCodec.h"
#include "util/PngChunk.h"
#include "util/raii/CairoWrappers.h"

namespace {

std::string makePng(int w, int h) {
    xoj::util::CairoSurfaceSPtr surface(cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w, h), xoj::util::adopt);
    xoj::util::CairoSPtr cr(cairo_create(surface.get()), xoj::util::adopt);
    cairo_set_source_rgb(cr.get(), 0.2, 0.5, 0.8);
    cairo_paint(cr.get());
    std::string bytes;
    cairo_surface_write_to_png_stream(
            surface.get(),
            [](void* out, const unsigned char* data, unsigned int length) {
                static_cast<std::string*>(out)->append(reinterpret_cast<const char*>(data), length);
                return CAIRO_STATUS_SUCCESS;
            },
            &bytes);
    return bytes;
}

std::vector<uint32_t> decodePixels(const std::string& pngBytes) {
    auto shared = std::make_shared<const std::string>(pngBytes);
    const auto probe = xoj::media::probeEncodedImage(*shared);
    EXPECT_EQ(probe.format, xoj::media::ImageFormat::Png);
    auto decoded = xoj::media::decodeEncodedImage(shared, probe);
    EXPECT_FALSE(decoded.error.has_value());
    EXPECT_TRUE(decoded.firstFrame);
    if (!decoded.firstFrame) {
        return {};
    }
    cairo_surface_flush(decoded.firstFrame.get());
    const int w = cairo_image_surface_get_width(decoded.firstFrame.get());
    const int h = cairo_image_surface_get_height(decoded.firstFrame.get());
    const int stride = cairo_image_surface_get_stride(decoded.firstFrame.get());
    const auto* data = cairo_image_surface_get_data(decoded.firstFrame.get());
    std::vector<uint32_t> pixels;
    pixels.reserve(static_cast<size_t>(w) * static_cast<size_t>(h));
    for (int y = 0; y < h; ++y) {
        const auto* row = reinterpret_cast<const uint32_t*>(data + y * stride);
        pixels.insert(pixels.end(), row, row + w);
    }
    return pixels;
}

}  // namespace

TEST(PngChunk, validNames) {
    EXPECT_TRUE(xoj::png::isValidChunkName("xoDW"));
    EXPECT_TRUE(xoj::png::isValidChunkName("IHDR"));
    EXPECT_FALSE(xoj::png::isValidChunkName(""));
    EXPECT_FALSE(xoj::png::isValidChunkName("xoD"));
    EXPECT_FALSE(xoj::png::isValidChunkName("xoDWW"));
    EXPECT_FALSE(xoj::png::isValidChunkName("xo1W"));
    EXPECT_FALSE(xoj::png::isValidChunkName("xo_W"));
}

TEST(PngChunk, insertFindReplaceRemoveAndDecode) {
    const std::string original = makePng(12, 8);
    const auto originalPixels = decodePixels(original);
    EXPECT_FALSE(xoj::png::findChunk(original, "xoDW").has_value());
    EXPECT_FALSE(xoj::png::removeChunk(original, "xoDW").has_value());

    const std::string payload = std::string("hello\0world\xff", 12);
    const auto withChunk = xoj::png::insertChunk(original, "xoDW", payload);
    ASSERT_TRUE(withChunk.has_value());
    // Must stand directly after IHDR (8 signature + 25 IHDR chunk = offset 33, type at 37)
    ASSERT_GT(withChunk->size(), 41U);
    EXPECT_EQ(std::string_view(*withChunk).substr(37, 4), "xoDW");

    const auto found = xoj::png::findChunk(*withChunk, "xoDW");
    ASSERT_TRUE(found.has_value());
    EXPECT_EQ(*found, payload);
    EXPECT_EQ(decodePixels(*withChunk), originalPixels);

    // Replacing replaces the existing chunk rather than duplicating it
    const auto replaced = xoj::png::insertChunk(*withChunk, "xoDW", "second");
    ASSERT_TRUE(replaced.has_value());
    EXPECT_EQ(xoj::png::findChunk(*replaced, "xoDW"), std::optional<std::string_view>("second"));

    // Empty payload works too
    const auto emptyPayload = xoj::png::insertChunk(*replaced, "xoDW", "");
    ASSERT_TRUE(emptyPayload.has_value());
    EXPECT_EQ(xoj::png::findChunk(*emptyPayload, "xoDW"), std::optional<std::string_view>(""));

    // Removing restores the exact original PNG bytes
    const auto removed = xoj::png::removeChunk(*withChunk, "xoDW");
    ASSERT_TRUE(removed.has_value());
    EXPECT_EQ(*removed, original);
    EXPECT_FALSE(xoj::png::findChunk(*removed, "xoDW").has_value());
}

TEST(PngChunk, refusesWrongCrcDuplicateAndReservedNames) {
    const std::string original = makePng(4, 4);
    EXPECT_FALSE(xoj::png::insertChunk(original, "IHDR", "x").has_value());
    EXPECT_FALSE(xoj::png::insertChunk(original, "IEND", "x").has_value());
    EXPECT_FALSE(xoj::png::removeChunk(original, "IHDR").has_value());
    EXPECT_FALSE(xoj::png::removeChunk(original, "IEND").has_value());

    auto withChunk = xoj::png::insertChunk(original, "xoDW", "payload");
    ASSERT_TRUE(withChunk.has_value());
    // Flip one bit in the payload: CRC must fail
    std::string badPayload = *withChunk;
    badPayload[41] ^= 0x01;
    EXPECT_FALSE(xoj::png::findChunk(badPayload, "xoDW").has_value());
    // Removing still strips a chunk whose CRC is corrupt
    const auto stripped = xoj::png::removeChunk(badPayload, "xoDW");
    ASSERT_TRUE(stripped.has_value());
    EXPECT_EQ(*stripped, original);

    // Flip one bit in the CRC itself
    std::string badCrc = *withChunk;
    badCrc[41 + 7] = static_cast<char>(static_cast<unsigned char>(badCrc[41 + 7]) ^ 0x80U);
    EXPECT_FALSE(xoj::png::findChunk(badCrc, "xoDW").has_value());

    // Duplicate xoDW chunk is refused by findChunk
    std::string duplicate = *withChunk;
    const std::string chunkBytes = duplicate.substr(33, 12 + 7);
    duplicate.insert(33, chunkBytes);
    EXPECT_FALSE(xoj::png::findChunk(duplicate, "xoDW").has_value());
    // removeChunk strips both duplicates
    const auto strippedDup = xoj::png::removeChunk(duplicate, "xoDW");
    ASSERT_TRUE(strippedDup.has_value());
    EXPECT_EQ(*strippedDup, original);
}

TEST(PngChunk, trailingBytesAndNonPng) {
    const std::string original = makePng(4, 4);
    const auto withChunk = xoj::png::insertChunk(original, "xoDW", "abc");
    ASSERT_TRUE(withChunk.has_value());
    // Trailing bytes after IEND do not break findChunk; chunks after IEND are ignored
    const std::string withTrailing = *withChunk + "extra bytes after IEND";
    EXPECT_EQ(xoj::png::findChunk(withTrailing, "xoDW"), std::optional<std::string_view>("abc"));

    const std::string chunkAfterIend = original + withChunk->substr(33, 12 + 3);
    EXPECT_FALSE(xoj::png::findChunk(chunkAfterIend, "xoDW").has_value());

    EXPECT_FALSE(xoj::png::findChunk("not a png", "xoDW").has_value());
    EXPECT_FALSE(xoj::png::insertChunk("not a png", "xoDW", "abc").has_value());
    EXPECT_FALSE(xoj::png::removeChunk("not a png", "xoDW").has_value());
}

TEST(PngChunk, cutAndRandomBytesNeverCrash) {
    const std::string original = makePng(8, 8);
    const auto withChunk = xoj::png::insertChunk(original, "xoDW", "some drawing data");
    ASSERT_TRUE(withChunk.has_value());

    // Every strict prefix is cut off before IEND
    for (size_t len = 0; len < withChunk->size(); ++len) {
        const std::vector<char> exact(withChunk->begin(), withChunk->begin() + static_cast<std::ptrdiff_t>(len));
        const std::string_view view(exact.data(), exact.size());
        EXPECT_FALSE(xoj::png::findChunk(view, "xoDW").has_value()) << len;
        EXPECT_FALSE(xoj::png::insertChunk(view, "xoDW", "x").has_value()) << len;
        EXPECT_FALSE(xoj::png::removeChunk(view, "xoDW").has_value()) << len;
    }

    // Mutated and random inputs, including huge lengths (0xffffffff / 0x7fffffff)
    std::mt19937 rng(20270102);
    for (int i = 0; i < 2000; ++i) {
        std::string buf;
        if (i % 2 == 0) {
            buf = *withChunk;
            const int flips = 1 + static_cast<int>(rng() % 8);
            for (int f = 0; f < flips; ++f) {
                buf[rng() % buf.size()] = static_cast<char>(rng() & 0xffU);
            }
        } else {
            const size_t n = rng() % 128;
            buf.resize(n);
            for (char& c: buf) {
                c = static_cast<char>(rng() & 0xffU);
            }
        }
        const std::vector<char> exact(buf.begin(), buf.end());
        const std::string_view view(exact.data(), exact.size());
        (void)xoj::png::findChunk(view, "xoDW");
        (void)xoj::png::insertChunk(view, "xoDW", "x");
        (void)xoj::png::removeChunk(view, "xoDW");
    }
}
