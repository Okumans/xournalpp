/*
 * Xournal++
 *
 * What a document and an exported file hold, as text which can be compared
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <algorithm>
#include <cstddef>
#include <map>
#include <regex>
#include <shared_mutex>
#include <string>
#include <string_view>

#include <cairo.h>
#include <glib.h>
#include <gtest/gtest.h>
#include <zip.h>
#include <zlib.h>

#include "control/xojfile/SaveHandler.h"
#include "model/Document.h"
#include "pdf/base/XojPdfAction.h"
#include "pdf/base/XojPdfDocument.h"
#include "pdf/base/XojPdfPage.h"
#include "util/OutputStream.h"

#include "filesystem.h"

namespace xoj::test {

/// The document as it would be saved, without what a save adds by itself
inline std::string serialise(const Document& doc) {
    struct StringOutput: OutputStream {
        std::string data;
        void write(const char* d, size_t n) override { data.append(d, n); }
        void close() override {}
    } out;
    {
        std::shared_lock lock(doc);
        SaveHandler handler;
        handler.prepareSave(&doc, fs::path(g_get_tmp_dir()) / "xoj-serialised.xopp");
        handler.saveTo(&out);
    }
    for (const std::string tag: {"preview", "title"}) {
        const std::string open = "<" + tag + ">", close = "</" + tag + ">";
        if (const size_t i = out.data.find(open); i != std::string::npos) {
            const size_t j = out.data.find(close, i);
            out.data.erase(i, j - i + close.size() + 1);  // With the end of its line
        }
    }
    return out.data;
}

inline std::string sumOf(const unsigned char* data, size_t length) {
    gchar* sum = g_compute_checksum_for_data(G_CHECKSUM_MD5, data, length);
    std::string result = sum;
    g_free(sum);
    return result;
}
inline std::string sumOf(const std::string& data) {
    return sumOf(reinterpret_cast<const unsigned char*>(data.data()), data.size());
}

/// How the pages look, and their links: the bytes of two PDF files of the same pages differ by dates and ids
inline std::string contentOfPdf(const fs::path& file) {
    XojPdfDocument pdf;
    GError* error = nullptr;
    EXPECT_TRUE(pdf.load(file, "", &error)) << (error ? error->message : "");
    g_clear_error(&error);
    std::string out;
    for (size_t i = 0; i < pdf.getPageCount(); ++i) {
        const auto page = pdf.getPage(i);
        const int width = static_cast<int>(page->getWidth());
        const int height = static_cast<int>(page->getHeight());
        cairo_surface_t* surface = cairo_image_surface_create(CAIRO_FORMAT_RGB24, width, height);
        cairo_t* cr = cairo_create(surface);
        cairo_set_source_rgb(cr, 1, 1, 1);
        cairo_paint(cr);
        page->render(cr);
        cairo_destroy(cr);
        cairo_surface_flush(surface);
        out += "page " + std::to_string(i + 1) + " " + std::to_string(width) + "x" + std::to_string(height) + " " +
               sumOf(cairo_image_surface_get_data(surface),
                     static_cast<size_t>(cairo_image_surface_get_stride(surface)) * static_cast<size_t>(height)) +
               "\n";
        cairo_surface_destroy(surface);
        for (const auto& link: page->getLinks()) {
            const auto to = link.action->getDestination();
            out += "  link " + std::to_string(static_cast<int>(link.bounds.x1)) + "," +
                   std::to_string(static_cast<int>(link.bounds.y1)) + " to " +
                   (!to ? "nothing" : to->getURI().value_or("page " + std::to_string(to->getPdfPage() + 1))) + "\n";
        }
    }
    return out;
}

/// Cairo goes on counting from one SVG file of the program to the next: the ids are numbered in the order they come
inline std::string withOwnIds(const std::string& svg) {
    static const std::regex ids("(id=\"|#)([A-Za-z]+-[0-9][0-9-]*)");
    std::map<std::string, size_t> numbers;
    std::string out;
    auto from = svg.cbegin();
    for (std::sregex_iterator it(svg.cbegin(), svg.cend(), ids), end; it != end; ++it) {
        out.append(from, (*it)[2].first);
        out += "id" + std::to_string(numbers.emplace((*it)[2].str(), numbers.size()).first->second);
        from = (*it)[2].second;
    }
    return out.append(from, svg.cend());
}

/// The files in a folder with what they hold. A notebook is unpacked
inline std::string contentOfFolder(const fs::path& folder) {
    std::map<std::string, std::string> files;
    for (const auto& entry: fs::recursive_directory_iterator(folder)) {
        if (!entry.is_regular_file()) {
            continue;
        }
        const fs::path file = entry.path();
        std::string& content = files[fs::relative(file, folder).generic_string()];
        if (file.extension() == ".pdf") {
            content = contentOfPdf(file);
            continue;
        }
        int error = 0;
        if (zip_t* zip = zip_open(file.string().c_str(), ZIP_RDONLY, &error)) {
            for (zip_int64_t i = 0; i < zip_get_num_entries(zip, 0); ++i) {
                zip_stat_t stat;
                zip_stat_index(zip, static_cast<zip_uint64_t>(i), 0, &stat);
                std::string bytes(stat.size, '\0');
                zip_file_t* f = zip_fopen_index(zip, static_cast<zip_uint64_t>(i), 0);
                zip_fread(f, bytes.data(), bytes.size());
                zip_fclose(f);
                const bool isText = std::string_view(stat.name).ends_with(".xml");
                content += std::string(stat.name) + ": " + (isText ? bytes : sumOf(bytes)) + "\n";
            }
            zip_close(zip);
            continue;
        }
        // Reads a file which is not compressed as it is
        if (gzFile in = gzopen(file.string().c_str(), "rb")) {
            char buffer[4096];
            for (int n = gzread(in, buffer, sizeof(buffer)); n > 0; n = gzread(in, buffer, sizeof(buffer))) {
                content.append(buffer, static_cast<size_t>(n));
            }
            gzclose(in);
        }
        if (file.extension() == ".png") {
            content = sumOf(content);
        } else if (file.extension() == ".svg") {
            content = withOwnIds(content);
        }
    }
    std::string out;
    for (const auto& [name, content]: files) {
        out += "== " + name + "\n" + content + "\n";
    }
    return out;
}

/// Where two such texts begin to differ
inline std::string firstDifference(const std::string& expected, const std::string& got) {
    const auto at = static_cast<size_t>(std::mismatch(expected.begin(), expected.end(), got.begin(), got.end()).first -
                                        expected.begin());
    const size_t from = expected.rfind('\n', at ? at - 1 : 0);
    const size_t start = from == std::string::npos ? 0 : from;
    return "  expected " + expected.substr(start, 300) + "\n  got      " +
           got.substr(std::min(start, got.size()), 300) + "\n";
}

}  // namespace xoj::test
