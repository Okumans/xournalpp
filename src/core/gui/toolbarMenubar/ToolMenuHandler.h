/*
 * Xournal++
 *
 * Part of the customizable toolbars
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstddef>   // for size_t
#include <functional>  // for function
#include <memory>    // for unique_ptr
#include <optional>  // for optional
#include <string>    // for string
#include <vector>    // for vector

#include <gio/gio.h>
#include <glib-object.h>  // for GObject, GConnectFlags
#include <glib.h>         // for gchar
#include <gtk/gtk.h>      // for GtkWidget, GtkWindow, GtkBuilder

#include "control/commands/CommandRegistry.h"      // for CommandListener
#include "control/commands/PlaceholderRegistry.h"  // for PlaceholderListener
#include "gui/IconNameHelper.h"                // for IconNameHelper
#include "model/PaperSize.h"
#include "util/raii/GObjectSPtr.h"

class AbstractToolItem;
class GladeGui;
class GladeSearchpath;
class ToolbarData;
class ToolbarModel;
class ToolButton;
class ToolHandler;
class ToolPageLayer;
class ToolPageSpinner;
class PageTypeMenu;
class SpinPageAdapter;
class ZoomControl;
class Control;
class PageBackgroundChangeController;
class ColorToolItem;
class CommandToolButton;
class PluginPlaceholderLabel;
class PageTypeSelectionPopover;
class PageType;
struct Palette;
class Recolor;

class ToolMenuHandler: private CommandListener, private PlaceholderListener {
public:
    ToolMenuHandler(Control* control, GladeGui* gui);
    virtual ~ToolMenuHandler();

    void populate(const GladeSearchpath* gladeSearchPath);

public:
    void freeDynamicToolbarItems();
    static void unloadToolbar(GtkWidget* toolbar);

    /**
     * @brief Load the toolbar.ini file
     * This file persists the customized toolbars and is loaded upon starting the application.
     *
     * @param d Data Object representing the selected toolbars (e.g Keyboard)
     * @param toolbar reference to the widget representing the toolbar
     * @param toolbarName toolbarName which should be read from the file
     * @param horizontal whether the toolbar is horizontal
     * @param withUnplacedCommands whether to add the buttons of commands which the layout has nowhere
     */
    void load(const ToolbarData* d, GtkWidget* toolbar, const char* toolbarName, bool horizontal,
              bool withUnplacedCommands);

    /**
     * @brief Update all ColorToolItems based on palette
     *
     * @param palette
     */
    void updateColorToolItems(const Palette& palette);

    /**
     * @brief Update all ColorToolItems based on recolor settings
     *
     * @param recolor
     */
    void updateColorToolItemsRecoloring(const std::optional<Recolor>& recolor);

    void initToolItems();
    /// `fn` is called when a button of a command or a text was added or removed: the toolbars have to be loaded again
    void setItemsChangedCallback(std::function<void()> fn) { itemsChanged = std::move(fn); }
    void setPageInfo(size_t currentPage, size_t pageCount, size_t pdfpage);


    ToolbarModel* getModel();

    const std::vector<std::unique_ptr<AbstractToolItem>>& getToolItems() const;

    Control* getControl();

    /// Audio turned out not to work. The toolbars must not be loaded while this runs
    void removeAudioItems();

    std::string iconName(const char* icon);

    void setDefaultNewPageType(const std::optional<PageType>& pt);
    void setDefaultNewPaperSize(const std::optional<PaperSize>& paperSize);

private:
    template <class tool_item, class... Args>
    tool_item& emplaceItem(Args&&... args);

    void commandAdded(const Command& command) override;
    void commandRemoved(const Command& command) override;
    void commandLabelChanged(const Command& command) override;
    void addCommandItem(const Command& command);
    void placeholderAdded(const Placeholder& placeholder) override;
    void placeholderRemoved(const Placeholder& placeholder) override;
    void placeholderChanged(const Placeholder& placeholder) override;
    void addPlaceholderItem(const Placeholder& placeholder);
    /// The buttons at the end of the toolbar
    void appendUnplacedCommands(const ToolbarData* d, GtkWidget* toolbar, bool horizontal);

    void initPenToolItem();
    void initEraserToolItem();

private:
    std::vector<std::unique_ptr<ColorToolItem>> toolbarColorItems;
    GtkWindow* parent = nullptr;

    std::vector<std::unique_ptr<AbstractToolItem>> toolItems;
    std::vector<CommandToolButton*> commandItems;  ///< Those of `toolItems` which belong to a command
    std::vector<PluginPlaceholderLabel*> placeholderItems;  ///< Those of `toolItems` which show a text
    std::function<void()> itemsChanged;

    ToolPageSpinner* toolPageSpinner = nullptr;

    Control* control = nullptr;
    ZoomControl* zoom = nullptr;
    GladeGui* gui = nullptr;
    ToolHandler* toolHandler = nullptr;

    std::unique_ptr<ToolbarModel> tbModel;

    PageTypeMenu* newPageType = nullptr;
    PageBackgroundChangeController* pageBackgroundChangeController = nullptr;
    IconNameHelper iconNameHelper;

    std::unique_ptr<PageTypeSelectionPopover> pageTypeSelectionPopup;

    xoj::util::GObjectSPtr<GSimpleAction> gAction;

    /// Last: they end before what the messages go to is destroyed
    xoj::util::Registration commandListening;
    xoj::util::Registration placeholderListening;
};
