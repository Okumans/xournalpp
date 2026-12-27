/*
 * Xournal++
 *
 * What plugins keep on the document, its pages, layers and elements
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstddef>      // for size_t
#include <optional>     // for optional
#include <string>       // for string
#include <string_view>  // for string_view

#include "Extras.h"  // for Extras

namespace xoj {

/**
 * One text (JSON) for each plugin, among the Extras of the thing: an attribute of its tag in the file. So it goes
 * wherever they go, whether the plugin is there or not, and nothing but the plugin looks into it.
 *
 * The names in the file cannot be changed any more: `plugin.` and the id of the plugin, in which letters and digits of
 * ASCII, "." and "-" stay, "_" is "__", and every other byte "_" and two hexadecimal digits.
 */
class PluginData {
public:
    static constexpr size_t MAX_VALUE_BYTES = Extras::MAX_VALUE_BYTES;
    /// The values of one plugin in a document together
    static constexpr size_t MAX_BYTES_PER_DOCUMENT = 1024 * 1024;

    /// The data of the plugin with this id
    explicit PluginData(std::string_view plugin);

    /// Its data can be read again from a file
    bool canBeWritten() const { return attribute.size() <= Extras::MAX_NAME_BYTES; }
    const std::string& getAttribute() const { return attribute; }

    /// nullptr if there is none
    const std::string* find(const Extras& extras) const;
    /// The same extras with this text, or without any
    Extras with(const Extras& extras, std::optional<std::string> text) const;

private:
    std::string attribute;
};

/// Whether there is data of any plugin
bool hasPluginData(const Extras& extras);

}  // namespace xoj
