#include "PluginData.h"

#include <algorithm>  // for any_of, find
#include <utility>    // for move

#include <glib.h>  // for g_ascii_isalnum

namespace xoj {

static constexpr std::string_view PREFIX = "plugin.";

PluginData::PluginData(std::string_view plugin): attribute(PREFIX) {
    static constexpr char HEX[] = "0123456789abcdef";
    for (const char c: plugin) {
        if (g_ascii_isalnum(c) || c == '.' || c == '-') {
            attribute += c;
        } else if (c == '_') {
            attribute += "__";
        } else {
            const auto byte = static_cast<unsigned char>(c);
            attribute += {'_', HEX[byte >> 4], HEX[byte & 0xF]};
        }
    }
}

auto PluginData::find(const Extras& extras) const -> const std::string* {
    const auto& list = extras.get();
    const auto it = std::ranges::find(list, attribute, &Extras::List::value_type::first);
    return it == list.end() ? nullptr : &it->second;
}

auto PluginData::with(const Extras& extras, std::optional<std::string> text) const -> Extras {
    Extras::List list = extras.get();
    const auto it = std::ranges::find(list, attribute, &Extras::List::value_type::first);
    if (!text) {
        if (it != list.end()) {
            list.erase(it);
        }
    } else if (it != list.end()) {
        it->second = *std::move(text);
    } else {
        list.emplace_back(attribute, *std::move(text));
    }
    return Extras(std::move(list));
}

bool hasPluginData(const Extras& extras) {
    return std::ranges::any_of(extras.get(), [](const auto& e) { return e.first.starts_with(PREFIX); });
}

}  // namespace xoj
