/*
 * Xournal++
 *
 * The formats by the kinds of elements
 *
 * @license GNU GPLv2 or later
 */

#include "ElementFormat.h"

#include <algorithm>     // for find_if, any_of
#include <cinttypes>     // for PRIx32, PRIx64
#include <cstdint>       // for uint32_t, uint64_t
#include <cstdio>        // for snprintf
#include <mutex>         // for unique_lock
#include <shared_mutex>  // for shared_mutex, shared_lock
#include <vector>        // for vector

#include "control/xml/XmlNode.h"      // for XmlNode
#include "control/xojfile/XmlAttrs.h"  // for xml_attrs
#include "model/LinkTarget.h"          // for toLinkAddress
#include "model/Text.h"                // for Text
#include "model/kinds/BuiltInKinds.h"  // for strokeKind, ...
#include "util/Assert.h"               // for xoj_assert_message

#include "format/BuiltInFormats.h"

namespace xoj::xojfile {

namespace {
struct Entry {
    const xoj::kinds::ElementKind* kind;
    const ElementFormat* format;
};

/// A new format is one line here (or one call of registerFormat())
struct Table {
    std::shared_mutex mutex;
    std::vector<Entry> entries{{&xoj::kinds::strokeKind(), &strokeFormat()},
                               {&xoj::kinds::shapeKind(), &shapeFormat()},
                               {&xoj::kinds::textKind(), &textFormat()},
                               {&xoj::kinds::formulaKind(), &formulaFormat()},
                               {&xoj::kinds::imageKind(), &imageFormat()},
                               {&xoj::kinds::linkKind(), &linkFormat()}};
};
Table& table() {
    static Table formats;
    return formats;
}
}  // namespace

xoj::util::Registration registerFormat(const xoj::kinds::ElementKind& kind, const ElementFormat& format) {
    auto& t = table();
    std::unique_lock lock(t.mutex);
    const bool taken = std::ranges::any_of(t.entries, [&](const Entry& e) {
        return e.kind == &kind || (e.format != &format && e.format->clipboardName() == format.clipboardName());
    });
    if (taken) {
        xoj_assert_message(false, "registerFormat: the kind has a format, or the name is taken");
        return {};
    }
    t.entries.push_back({&kind, &format});
    return xoj::util::Registration([kind = &kind] {
        auto& t = table();
        std::unique_lock lock(t.mutex);
        std::erase_if(t.entries, [&](const Entry& e) { return e.kind == kind; });
    });
}

const ElementFormat* findFormat(const xoj::kinds::ElementKind& kind) {
    auto& t = table();
    std::shared_lock lock(t.mutex);
    const auto it = std::ranges::find(t.entries, &kind, &Entry::kind);
    return it == t.entries.end() ? nullptr : it->format;
}

const ElementFormat* findClipboardFormat(std::string_view name) {
    auto& t = table();
    std::shared_lock lock(t.mutex);
    const auto it =
            std::ranges::find_if(t.entries, [&](const Entry& e) { return e.format->clipboardName() == name; });
    return it == t.entries.end() ? nullptr : it->format;
}

std::string colorString(Color color, unsigned char alpha) {
    char str[10];
    std::snprintf(str, sizeof(str), "#%08" PRIx32, uint32_t(color) << 8U | alpha);
    return str;
}

std::string stylesOf(const Text& text, const SaveContext& context) {
    return text.serializeStyleRuns([&](const LinkTarget& target) {
        return context.file().elementLinks ? toLinkAddress(target, context.pages()) : std::string();
    });
}

void writeReferencedId(XmlNode& node, ShapeId id, const SaveContext& context) {
    if (id != 0 && context.isReferenced(id)) {
        char str[17];
        std::snprintf(str, sizeof(str), "%016" PRIx64, static_cast<uint64_t>(id));
        node.setAttrib(xoj::xml_attrs::ID_STR, str);
    }
}

}  // namespace xoj::xojfile
