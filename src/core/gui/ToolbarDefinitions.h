/*
 * Xournal++
 *
 * The definitions for the possibel toolbars
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */
#pragma once

#include <glib.h>  // for G_N_ELEMENTS

typedef struct {
    /**
     * The name in the glade.xml file
     */
    const char* guiName;

    /**
     * The name in the .ini file
     */
    const char* propName;

    /**
     * if horizontal (true) or vertical (false)
     */
    bool horizontal;

    /**
     * Whether the buttons of added commands (plugins) which the layout does not place go to its end
     */
    bool takesUnplacedCommands;
} ToolbarEntryDefintion;

/**
 * The only two toolbar slots: the tool strip inside the header bar and the floating color palette.
 * Any other `toolbar*` key of a toolbar.ini layout is ignored.
 */
const static ToolbarEntryDefintion TOOLBAR_DEFINITIONS[] = {
        {"tbTop1", "toolbarTop1", true, true},
        {"tbLeft1", "toolbarLeft1", false, false},
};

const static int TOOLBAR_DEFINITIONS_LEN = G_N_ELEMENTS(TOOLBAR_DEFINITIONS);
