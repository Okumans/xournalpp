/*
 * Xournal++
 *
 * Handles page selection menu
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <gio/gio.h>  // for GMenu, GSimpleAction

#include "gui/menus/PageTypeSelectionMenuBase.h"
#include "util/Registration.h"
#include "util/raii/GObjectSPtr.h"

#include "AbstractSubmenu.h"

class PageTypeHandler;
class Settings;
class PageBackgroundChangeController;

/**
 * The state of this menu is the background type of the current page (see setSelectedPT()): choosing an entry only asks
 * for a change of the page.
 */
class PageTypeSubmenu final: public Submenu, public PageTypeSelectionMenuBase {
public:
    PageTypeSubmenu(PageTypeHandler* typesHandler, PageBackgroundChangeController* controller, const Settings* settings,
                    GtkApplicationWindow* win);
    ~PageTypeSubmenu() = default;

    void setDisabled(bool disabled) override;
    void addToMenubar(Menubar& menubar) override;

private:
    void entryChosen(GVariant* target, const PageTypeInfo* info) override;
    /// The sections of the patterns and of the special types, as the list of page types is now
    void fillSections();

    PageBackgroundChangeController* controller;

    xoj::util::GObjectSPtr<GMenu> generatedPageTypesSection;
    xoj::util::GObjectSPtr<GMenu> specialPageTypesSection;
    xoj::util::GObjectSPtr<GMenu> applyToAllPagesSection;
    xoj::util::GObjectSPtr<GSimpleAction> applyToAllPagesAction;
    xoj::util::Registration typesListening;
};
