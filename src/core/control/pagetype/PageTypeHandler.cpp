#include "PageTypeHandler.h"

#include <algorithm>
#include <utility>

#include "gui/GladeSearchpath.h"
#include "util/PathUtil.h"
#include "util/XojMsgBox.h"
#include "util/i18n.h"
#include "view/background/PagePattern.h"

static void addPageTypeInfo(std::string name, PageType page, std::vector<std::unique_ptr<PageTypeInfo>>& types) {
    auto pt = std::make_unique<PageTypeInfo>();
    pt->name = std::move(name);
    pt->page = std::move(page);

    types.emplace_back(std::move(pt));
}

PageTypeHandler::PageTypeHandler(GladeSearchpath* gladeSearchPath) {
    auto file = gladeSearchPath->findFile("", "pagetemplates.ini");

    if (!parseIni(file) || this->types.size() < 5) {

        std::string msg = FS(_F("Could not load pagetemplates.ini file"));
        XojMsgBox::showErrorToUser(nullptr, msg);

        // On failure the application's own patterns, as they are
        for (const auto& pattern: xoj::view::pagePatterns()) {
            if (xoj::view::isBuiltinPagePattern(pattern->id())) {
                addPageTypeInfo(pattern->name(), PageType(std::string(pattern->id())), types);
            }
        }
    }

    // The file cannot know of a registered pattern: it gets an entry of its own
    for (const auto& pattern: xoj::view::pagePatterns()) {
        const bool listed = std::ranges::any_of(types, [&](const auto& t) { return t->page.id == pattern->id(); });
        if (!listed && !xoj::view::isBuiltinPagePattern(pattern->id())) {
            addPageTypeInfo(pattern->name(), PageType(std::string(pattern->id())), types);
        }
    }

    // Special types
    addPageTypeInfo(_("With PDF background"), PageType(PageType::PDF), specialTypes);
    addPageTypeInfo(_("Image"), PageType(PageType::IMAGE), specialTypes);

    this->patternListening = xoj::view::listenPagePatterns([this](std::string_view id) { this->patternChanged(id); });
}

void PageTypeHandler::patternChanged(std::string_view id) {
    const auto isOfIt = [id](const auto& t) { return t->page.id == id; };
    if (const auto pattern = xoj::view::findPagePattern(id)) {
        if (std::ranges::any_of(types, isOfIt)) {
            return;
        }
        addPageTypeInfo(pattern->name(), PageType(std::string(id)), types);
    } else if (std::erase_if(types, isOfIt) == 0) {
        return;
    }
    // A listener may remove itself
    for (const auto& changed: Listeners(*listeners)) {
        (*changed)();
    }
}

auto PageTypeHandler::listen(std::function<void()> changed) -> xoj::util::Registration {
    auto listener = std::make_shared<const std::function<void()>>(std::move(changed));
    listeners->push_back(listener);
    return xoj::util::Registration([all = std::weak_ptr(listeners), listener] {
        if (const auto list = all.lock()) {
            std::erase(*list, listener);
        }
    });
}

PageTypeHandler::~PageTypeHandler() = default;

auto PageTypeHandler::parseIni(fs::path const& filepath) -> bool {
    GKeyFile* config = g_key_file_new();
    g_key_file_set_list_separator(config, ',');
    if (!g_key_file_load_from_file(config, Util::toGFilename(filepath).c_str(), G_KEY_FILE_NONE, nullptr)) {
        g_key_file_free(config);
        return false;
    }

    gsize length = 0;
    gchar** groups = g_key_file_get_groups(config, &length);

    for (gsize i = 0; i < length; i++) { loadFormat(config, groups[i]); }

    g_strfreev(groups);
    g_key_file_free(config);
    return true;
}

void PageTypeHandler::loadFormat(GKeyFile* config, const char* group) {
    std::string strName;
    gchar* name = g_key_file_get_locale_string(config, group, "name", nullptr, nullptr);
    if (name != nullptr) {
        strName = name;
        g_free(name);
    }

    std::string strFormat;
    gchar* format = g_key_file_get_string(config, group, "format", nullptr);
    if (format != nullptr) {
        strFormat = format;
        g_free(format);
    }

    std::string strConfig;
    gchar* cconfig = g_key_file_get_string(config, group, "config", nullptr);
    if (cconfig != nullptr) {
        strConfig = cconfig;
        g_free(cconfig);
    }

    addPageTypeInfo(strName, PageType(xoj::view::pageStyleNamed(strFormat), strConfig), types);
}

auto PageTypeHandler::getPageTypes() -> const std::vector<std::unique_ptr<PageTypeInfo>>& { return this->types; }
auto PageTypeHandler::getSpecialPageTypes() -> const std::vector<std::unique_ptr<PageTypeInfo>>& {
    return this->specialTypes;
}

auto PageTypeHandler::getInfoOn(const PageType& pt) const -> const PageTypeInfo* {
    const auto& vector = pt.isSpecial() ? specialTypes : types;
    auto it = std::find_if(vector.begin(), vector.end(), [&](const auto& info) { return info->page == pt; });
    return it == vector.end() ? nullptr : it->get();
}
