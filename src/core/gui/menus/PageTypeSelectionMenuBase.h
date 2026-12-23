/*
 * Xournal++
 *
 * Handles page selection menus -- Base
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <limits>
#include <optional>
#include <string_view>

#include <gio/gio.h>  // for GSimpleAction
#include <glib.h>

#include "model/PageType.h"  // for PageType
#include "util/raii/GObjectSPtr.h"

class PageTypeHandler;
class PageTypeInfo;
class Settings;

class PageTypeSelectionMenuBase {
protected:
    PageTypeSelectionMenuBase(PageTypeHandler* typesHandler, const Settings* settings,
                              const std::string_view& actionName);
    ~PageTypeSelectionMenuBase() = default;

public:
    /**
     * @brief Set the selected page type in the menu. Does not trigger any signals but updates the radio buttons.
     */
    void setSelectedPT(const std::optional<PageType>& selected);

private:
    /**
     * @brief The user chose an entry. The state of the menu has not been touched.
     * @param target The action target of the entry
     * @param info The page type of the entry, nullptr for "Copy current page"
     */
    virtual void entryChosen(GVariant* target, const PageTypeInfo* info) = 0;

    static void changeSelectionCallback(GSimpleAction* ga, GVariant* parameter,
                                        PageTypeSelectionMenuBase* pageTypeMenu);

protected:
    std::optional<PageType> selectedPT;

    xoj::util::GObjectSPtr<GSimpleAction> typeSelectionAction;

    PageTypeHandler* types;

public:
    static constexpr size_t COPY_CURRENT_PLACEHOLDER = std::numeric_limits<size_t>::max();
};

/**
 * @brief A menu whose state is the user's choice. Choosing the selected entry again does nothing.
 */
class PageTypeChoiceMenu: public PageTypeSelectionMenuBase {
protected:
    using PageTypeSelectionMenuBase::PageTypeSelectionMenuBase;
    ~PageTypeChoiceMenu() = default;

private:
    void entryChosen(GVariant* target, const PageTypeInfo* info) final;

    /**
     * @brief The choice changed to this entry. selectedPT is up to date.
     */
    virtual void entrySelected(const PageTypeInfo* info) = 0;
};
