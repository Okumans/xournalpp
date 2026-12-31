/*
 * Xournal++
 *
 * Whether upstream Xournal++ 1.3.8 opens our XML. It skips tags and attributes it does not know, but it refuses the
 * whole file if one of the numbers is missing which it asks every element for (LoadHandlerHelper::getAttribDouble and
 * getAttrib in LoadHandler::parse... of the tag v1.3.8).
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <map>
#include <string>
#include <vector>

#include "XoppXml.h"

namespace xoj::test {

/// "image: left": the tags which 1.3.8 reads and the attributes it cannot do without, for those which lack them
inline std::vector<std::string> refusedBy138(const std::string& xml) {
    static const std::map<std::string, std::vector<std::string>> REQUIRED = {
            {"page", {"width", "height"}},
            {"background", {"type"}},
            {"stroke", {"tool", "color", "width"}},
            {"text", {"font", "size", "x", "y", "color"}},
            {"image", {"left", "top", "right", "bottom"}},
            {"teximage", {"left", "top", "right", "bottom", "text"}}};
    std::vector<std::string> refused;
    for (const Tag& tag: tagsOf(xml)) {
        const auto it = REQUIRED.find(tag.name);
        if (it == REQUIRED.end()) {
            continue;  // shape, link and label: skipped by 1.3.8
        }
        for (const auto& name: it->second) {
            if (tag.attributes.contains(name)) {
                continue;
            }
            // THE ONE EXCEPTION, present state: an element with a box which is turned, mirrored or stretched unevenly
            // (a text only) has `matrix` instead of its place, and 1.3.8 refuses the file. The branch fix/notes-jan1
            // (T331) repairs it: then remove this `if` and KNOWN_REFUSAL below
            if (tag.attributes.contains("matrix")) {
                refused.push_back(tag.name + " with matrix");
                break;
            }
            refused.push_back(tag.name + ": " + name);
        }
    }
    return refused;
}

/// Whether a line of refusedBy138() is the exception of today
inline bool isKnownRefusal(const std::string& line) { return line.ends_with(" with matrix"); }

}  // namespace xoj::test
