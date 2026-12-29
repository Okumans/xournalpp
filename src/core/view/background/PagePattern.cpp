#include "PagePattern.h"

#include <algorithm>     // for find_if, any_of
#include <mutex>         // for unique_lock
#include <shared_mutex>  // for shared_mutex, shared_lock
#include <type_traits>   // for is_constructible_v

#include <glib.h>  // for g_warning, g_utf8_validate, g_unichar_iscntrl

#include "model/BackgroundConfig.h"  // for BackgroundConfig
#include "model/Extras.h"            // for Extras
#include "model/PageType.h"          // for PageType
#include "util/StringUtils.h"        // for SV_FMT
#include "util/i18n.h"               // for _, N_

#include "DottedBackgroundView.h"     // for DottedBackgroundView
#include "GraphBackgroundView.h"      // for GraphBackgroundView
#include "IsoDottedBackgroundView.h"  // for IsoDottedBackgroundView
#include "IsoGraphBackgroundView.h"   // for IsoGraphBackgroundView
#include "LinedBackgroundView.h"      // for LinedBackgroundView
#include "PlainBackgroundView.h"      // for PlainBackgroundView
#include "RuledBackgroundView.h"      // for RuledBackgroundView
#include "StavesBackgroundView.h"     // for StavesBackgroundView

namespace xoj::view {
namespace {

constexpr bool XOURNAL_KNOWS = true;

/// A pattern of the application, drawn by one of the background views. `View::snapGrid`, if there is one, says where
/// it has drawn its lines
template <class View>
class ViewPattern final: public PagePattern {
public:
    ViewPattern(const char* id, const char* name, bool xournal = false):
            patternId(id), menuName(name), xournal(xournal) {}

    std::string_view id() const override { return patternId; }
    std::string name() const override { return _(menuName); }
    bool knownToXournal() const override { return xournal; }
    bool isBlank() const override { return std::is_same_v<View, PlainBackgroundView>; }

    void draw(cairo_t* cr, const PatternArea& area, const BackgroundConfig& config) const override {
        if constexpr (std::is_constructible_v<View, double, double, Color, const BackgroundConfig&>) {
            View view(area.width, area.height, area.background, config);
            if (area.lineWidthFactor != 1.0) {
                view.multiplyLineWidth(area.lineWidthFactor);
            }
            view.draw(cr);
        } else {
            View(area.width, area.height, area.background).draw(cr);
        }
    }

    SnapGrid snapGrid(double pageWidth, double pageHeight, const BackgroundConfig& config) const override {
        if constexpr (requires(const View& view) { view.snapGrid(); }) {
            return View(pageWidth, pageHeight, Colors::white, config).snapGrid();
        } else {
            return {};
        }
    }

private:
    const char* patternId;
    const char* menuName;  ///< untranslated
    bool xournal;
};

using Patterns = std::vector<std::shared_ptr<const PagePattern>>;

/// A new pattern of the application is one row
Patterns builtins() {
    return {std::make_shared<ViewPattern<PlainBackgroundView>>("plain", N_("Plain"), XOURNAL_KNOWS),
            std::make_shared<ViewPattern<RuledBackgroundView>>("ruled", N_("Ruled"), XOURNAL_KNOWS),
            std::make_shared<ViewPattern<LinedBackgroundView>>("lined", N_("Ruled with vertical line"), XOURNAL_KNOWS),
            std::make_shared<ViewPattern<StavesBackgroundView>>("staves", N_("Staves")),
            std::make_shared<ViewPattern<GraphBackgroundView>>("graph", N_("Graph"), XOURNAL_KNOWS),
            std::make_shared<ViewPattern<DottedBackgroundView>>("dotted", N_("Dotted")),
            std::make_shared<ViewPattern<IsoDottedBackgroundView>>("isodotted", N_("Isometric Dotted")),
            std::make_shared<ViewPattern<IsoGraphBackgroundView>>("isograph", N_("Isometric Graph"))};
}

struct Table {
    std::shared_mutex mutex;
    Patterns patterns = builtins();
    const size_t builtinCount = patterns.size();
    std::vector<std::shared_ptr<const std::function<void(std::string_view)>>> listeners;
};

Table& table() {
    static Table patterns;
    return patterns;
}

auto withId(const Patterns& patterns, std::string_view id) {
    return std::ranges::find_if(patterns, [id](const auto& p) { return p->id() == id; });
}

bool isStyleName(std::string_view id) {
    return !id.empty() && id.front() != ':' && id.size() <= xoj::Extras::MAX_VALUE_BYTES &&
           g_utf8_validate(id.data(), static_cast<gssize>(id.size()), nullptr) &&
           std::ranges::none_of(id, [](char c) { return g_ascii_iscntrl(c); });
}

void tellListeners(std::string_view id) {
    auto& t = table();
    decltype(t.listeners) listeners;
    {
        std::shared_lock lock(t.mutex);
        listeners = t.listeners;
    }
    for (const auto& changed: listeners) {
        (*changed)(id);
    }
}

}  // namespace

std::vector<std::shared_ptr<const PagePattern>> pagePatterns() {
    auto& t = table();
    std::shared_lock lock(t.mutex);
    return t.patterns;
}

std::shared_ptr<const PagePattern> findPagePattern(std::string_view id) {
    auto& t = table();
    std::shared_lock lock(t.mutex);
    const auto it = withId(t.patterns, id);
    return it == t.patterns.end() ? nullptr : *it;
}

bool isBuiltinPagePattern(std::string_view id) {
    auto& t = table();
    std::shared_lock lock(t.mutex);
    const auto it = withId(t.patterns, id);
    return it != t.patterns.end() && static_cast<size_t>(it - t.patterns.begin()) < t.builtinCount;
}

std::optional<xoj::util::Registration> registerPagePattern(std::shared_ptr<const PagePattern> pattern) {
    if (!pattern || !isStyleName(pattern->id())) {
        return std::nullopt;
    }
    const std::string id(pattern->id());
    auto& t = table();
    {
        std::unique_lock lock(t.mutex);
        if (withId(t.patterns, id) != t.patterns.end()) {
            return std::nullopt;
        }
        t.patterns.push_back(pattern);
    }
    tellListeners(id);
    return xoj::util::Registration([id] {
        auto& table_ = table();
        // Declared before the lock, so that it goes after it: its destructor may ask for patterns itself
        std::shared_ptr<const PagePattern> removed;
        {
            std::unique_lock lock(table_.mutex);
            // No other pattern can have taken the id meanwhile
            if (const auto it = withId(table_.patterns, id); it != table_.patterns.end()) {
                removed = *it;
                table_.patterns.erase(it);
            }
        }
        tellListeners(id);
    });
}

xoj::util::Registration listenPagePatterns(std::function<void(std::string_view id)> changed) {
    auto listener = std::make_shared<const std::function<void(std::string_view)>>(std::move(changed));
    auto& t = table();
    {
        std::unique_lock lock(t.mutex);
        t.listeners.push_back(listener);
    }
    return xoj::util::Registration([listener] {
        auto& table_ = table();
        // The registration holds the listener, so it goes after the lock, with what it has captured
        std::unique_lock lock(table_.mutex);
        std::erase(table_.listeners, listener);
    });
}

std::optional<std::string> findPageStyle(std::string_view name) {
    if (name == ":copy") {
        return PageType::PLAIN;
    }
    if (name == PageType::PDF || name == PageType::IMAGE || findPagePattern(name)) {
        return std::string(name);
    }
    return std::nullopt;
}

std::string pageStyleNamed(std::string_view name) {
    if (auto style = findPageStyle(name)) {
        return *style;
    }
    g_warning("Unknown page type \"" SV_FMT "\". Replacing with plain.", SV_ARG(name));
    return PageType::PLAIN;
}

std::string shownPageStyle(const PageType& type) {
    return type.isSpecial() || findPagePattern(type.id) ? type.id : PageType::PLAIN;
}

}  // namespace xoj::view
