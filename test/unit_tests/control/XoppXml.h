/*
 * Xournal++
 *
 * Looking at the XML of a saved file
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <map>
#include <set>
#include <string>
#include <vector>

#include <glib.h>
#include <zip.h>

#include "util/GzInputStream.h"
#include "util/StringUtils.h"

#include "filesystem.h"

namespace xoj::test {

/// The XML of a .xopp (ZIP or gzip) or .xoj file
inline std::string readXml(const fs::path& file) {
    std::string xml;
    std::vector<char> buffer(1 << 16);
    int error = 0;
    if (zip_t* zip = zip_open(char_cast(file.u8string().c_str()), ZIP_RDONLY, &error)) {
        zip_file_t* entry = zip_fopen(zip, "content.xml", 0);
        for (zip_int64_t n = 0; entry && (n = zip_fread(entry, buffer.data(), buffer.size())) > 0;) {
            xml.append(buffer.data(), static_cast<size_t>(n));
        }
        zip_fclose(entry);
        zip_close(zip);
    } else {
        xoj::util::GzInputStream in(file);
        for (int n = 0; (n = in.read(buffer.data(), static_cast<unsigned int>(buffer.size()))) > 0;) {
            xml.append(buffer.data(), static_cast<size_t>(n));
        }
    }
    return xml;
}

struct Tag {
    std::string name;
    std::map<std::string, std::string> attributes;  ///< of a name given twice, the first
    std::vector<std::string> repeated;              ///< names given more than once
};

/// The tags which stand for something of the document, with the names of their attributes
inline std::vector<Tag> tagsOf(const std::string& xml) {
    static const std::set<std::string> DOCUMENT_TAGS = {"xournal", "page",  "background", "layer", "stroke", "text",
                                                        "image",   "shape", "teximage",   "link",  "label"};
    std::vector<Tag> tags;
    GMarkupParser parser = {};
    parser.start_element = [](GMarkupParseContext*, const gchar* name, const gchar** attributes, const gchar** values,
                              gpointer data, GError**) {
        if (DOCUMENT_TAGS.contains(name)) {
            Tag tag{name, {}, {}};
            for (size_t i = 0; attributes[i]; ++i) {
                if (!tag.attributes.emplace(attributes[i], values[i]).second) {
                    tag.repeated.emplace_back(attributes[i]);
                }
            }
            static_cast<std::vector<Tag>*>(data)->push_back(std::move(tag));
        }
    };
    GMarkupParseContext* context = g_markup_parse_context_new(&parser, GMarkupParseFlags(0), &tags, nullptr);
    g_markup_parse_context_parse(context, xml.data(), static_cast<gssize>(xml.size()), nullptr);
    g_markup_parse_context_free(context);
    return tags;
}

}  // namespace xoj::test
