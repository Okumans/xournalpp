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
            refused.push_back(tag.name + ": " + name);
        }
    }
    return refused;
}

}  // namespace xoj::test
