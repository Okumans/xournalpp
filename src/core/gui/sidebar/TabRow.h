/*
 * Xournal++
 *
 * The row of buttons which open the tabs of the sidebar, with a menu for those which do not fit
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstddef>      // for size_t
#include <functional>   // for function
#include <string>       // for string
#include <string_view>  // for string_view
#include <vector>       // for vector

#include <gtk/gtk.h>  // for GtkBox, GtkWidget

#include "util/raii/GSourceURef.h"  // for GSourceURef

namespace xoj::sidebar {

/**
 * Which tabs are in the row. Those at the end leave it first, but the open one always stays, in the last place.
 *
 * @param widths of all tabs
 * @param menuWidth of the button which is there as soon as one does not fit
 * @param open the index of the open tab, or npos
 * @return their indices, in order. At least the open one, also if there is no room for it
 */
std::vector<size_t> tabsWhichFit(const std::vector<int>& widths, int spacing, int menuWidth, int available,
                                 size_t open);

/// The row is never wider than the sidebar: it asks for the room of the open tab and the menu only
class TabRow final {
public:
    /// @param box empty. It gets a layout of its own
    /// @param choose is called with the id when the user chooses a tab which is not the open one
    TabRow(GtkBox* box, std::function<void(const std::string&)> choose);
    ~TabRow();
    TabRow(const TabRow&) = delete;
    TabRow& operator=(const TabRow&) = delete;

    /// @param index its place in the row
    void insert(size_t index, std::string id, std::string name, std::string icon);
    void remove(std::string_view id);

    /// One which is not available is neither in the row nor in the menu
    void setAvailable(std::string_view id, bool available);
    /// Empty: none is open
    void setOpen(std::string_view id);

    void closeMenu();

    GtkWidget* getButton(std::string_view id) const;

private:
    struct Tab {
        std::string id;
        std::string name;
        std::string icon;
        GtkWidget* button;
    };

    static void measure(GtkWidget* box, GtkOrientation orientation, int forSize, int* minimum, int* natural,
                        int* minimumBaseline, int* naturalBaseline);
    static void allocate(GtkWidget* box, int width, int height, int baseline);
    void allocate(int width, int height);

    const Tab* findTab(std::string_view id) const;
    void clicked(const std::string& id);
    void makeMenu();
    void fillMenu();
    void afterAllocation();

    GtkBox* box;
    std::function<void(const std::string&)> choose;
    std::vector<Tab> tabs;
    std::string open;

    GtkWidget* menuButton = nullptr;
    GtkPopover* menu = nullptr;
    GtkListBox* menuList = nullptr;
    std::vector<std::string> inMenu;   ///< The ids of the tabs which did not fit at the last allocation
    std::vector<std::string> listed;   ///< The ids of the rows of `menuList`
    std::string toFocus;               ///< The id of the tab which was chosen in the menu
    xoj::util::GSourceURef allocated;  ///< Widgets must not change while they get their room
};

}  // namespace xoj::sidebar
