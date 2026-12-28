/*
 * Xournal++
 *
 * A JPEG of 4 x 2 pixels which may say that it is turned
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstdint>
#include <string>

#include <gdk-pixbuf/gdk-pixbuf.h>

#include "util/raii/GObjectSPtr.h"

namespace xoj::test {

/// Builds a tiny valid 4x2 JPEG and optionally injects an EXIF APP1 segment with Orientation = 6 (90° CW).
inline std::string makeTinyJpeg(bool withExifRotate90) {
    xoj::util::GObjectSPtr<GdkPixbuf> pb(gdk_pixbuf_new(GDK_COLORSPACE_RGB, FALSE, 8, 4, 2), xoj::util::adopt);
    gdk_pixbuf_fill(pb.get(), 0xff0000ffU);
    gchar* buf = nullptr;
    gsize len = 0;
    GError* err = nullptr;
    if (!gdk_pixbuf_save_to_buffer(pb.get(), &buf, &len, "jpeg", &err, nullptr)) {
        g_clear_error(&err);
        return {};
    }
    std::string jpg(buf, len);
    g_free(buf);
    if (!withExifRotate90 || jpg.size() < 2) {
        return jpg;
    }
    // Minimal little-endian EXIF APP1 segment with a single IFD0 tag 0x0112 (Orientation) = 6 (Rotate 90 CW)
    static constexpr uint8_t exifApp1[] = {
            0xFF, 0xE1, 0x00, 0x22,              // APP1 marker + length (34 bytes incl. length field)
            'E',  'x',  'i',  'f',  0x00, 0x00,  // Exif header
            'I',  'I',  0x2A, 0x00,              // Little-endian TIFF header
            0x08, 0x00, 0x00, 0x00,              // Offset to IFD0 = 8
            0x01, 0x00,                          // 1 directory entry
            0x12, 0x01,                          // Tag 0x0112 (Orientation)
            0x03, 0x00,                          // Type SHORT (3)
            0x01, 0x00, 0x00, 0x00,              // Count = 1
            0x06, 0x00, 0x00, 0x00,              // Value = 6 (Rotate 90 CW)
            0x00, 0x00, 0x00, 0x00               // Next IFD offset = 0
    };
    std::string out;
    out.reserve(jpg.size() + sizeof(exifApp1));
    out.append(jpg.data(), 2);
    out.append(reinterpret_cast<const char*>(exifApp1), sizeof(exifApp1));
    out.append(jpg.data() + 2, jpg.size() - 2);
    return out;
}

}  // namespace xoj::test
