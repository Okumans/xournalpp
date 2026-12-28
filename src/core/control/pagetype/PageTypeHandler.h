/*
 * Xournal++
 *
 * Handles different page background types
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <functional>  // for function
#include <memory>
#include <string>       // for string
#include <string_view>  // for string_view
#include <vector>       // for vector

#include <glib.h>  // for GKeyFile

#include "model/PageType.h"     // for PageType
#include "util/Registration.h"  // for Registration

#include "filesystem.h"  // for path

class PageTypeInfo {
public:
    PageType page;
    std::string name;
};

class GladeSearchpath;

class PageTypeHandler {
public:
    PageTypeHandler(GladeSearchpath* gladeSearchPath);
    virtual ~PageTypeHandler();

public:
    const std::vector<std::unique_ptr<PageTypeInfo>>& getPageTypes();
    const std::vector<std::unique_ptr<PageTypeInfo>>& getSpecialPageTypes();
    const PageTypeInfo* getInfoOn(const PageType& pt) const;
    /// Is called when an entry came or went, until the result is destroyed
    [[nodiscard]] xoj::util::Registration listen(std::function<void()> changed);

private:
    bool parseIni(fs::path const& filepath);
    void loadFormat(GKeyFile* config, const char* group);
    /// A pattern was registered or removed while the program runs
    void patternChanged(std::string_view id);

private:
    std::vector<std::unique_ptr<PageTypeInfo>> types;
    std::vector<std::unique_ptr<PageTypeInfo>> specialTypes;

    using Listeners = std::vector<std::shared_ptr<const std::function<void()>>>;
    std::shared_ptr<Listeners> listeners = std::make_shared<Listeners>();
    xoj::util::Registration patternListening;  ///< last: nothing is told once the lists are gone
};
