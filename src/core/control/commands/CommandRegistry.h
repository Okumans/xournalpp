/*
 * Xournal++
 *
 * Commands which are added while the program runs, beside the actions of the ActionDatabase
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <array>        // for array
#include <bitset>       // for bitset
#include <compare>      // for operator<=>
#include <cstddef>      // for size_t
#include <functional>   // for function
#include <memory>       // for shared_ptr
#include <optional>     // for optional
#include <set>          // for set
#include <string>       // for string
#include <string_view>  // for string_view
#include <vector>       // for vector

#include <gtk/gtk.h>  // for GtkApplicationWindow

#include "util/ListenerList.h"    // for ListenerList
#include "util/Registration.h"    // for Registration
#include "util/raii/AliveFlag.h"  // for AliveFlag

struct KeyEvent;

/// Who added a command. The commands of a group have a submenu of their own
struct CommandGroup {
    std::string id;
    std::string label;
};

/**
 * Where a command is among the others: of two commands with the same key, the first one gets it. A command which was
 * added while the program starts has the place it gets at every start, also when it is added again later.
 */
struct CommandPlace {
    static constexpr int BUILT_IN = -1;  ///< It is part of the program
    static constexpr int LOADING = 0;  ///< While the plugins are loaded at the start
    static constexpr int INIT_UI = 1;  ///< In their initUi()
    static constexpr int LATER = 2;

    int stage = LATER;
    size_t rank = 0;  ///< The order of the plugins, in the first two stages
    auto operator<=>(const CommandPlace&) const = default;
};

/// The context menus which have a section for commands
enum class CommandMenu : size_t { PAGES, LAYERS };
/// What a plugin calls them, in the order of the enum
inline constexpr std::array COMMAND_MENU_NAMES{"pages", "layers"};

class CommandMenus {
public:
    void add(CommandMenu menu) { menus.set(static_cast<size_t>(menu)); }
    bool contains(CommandMenu menu) const { return menus.test(static_cast<size_t>(menu)); }

private:
    std::bitset<COMMAND_MENU_NAMES.size()> menus;
};

struct CommandSpec {
    std::string id;  ///< Unique, for example "wordcount.refresh"
    CommandGroup group;
    std::string label;
    bool labelHasMnemonic = false;  ///< "_" in the label marks a mnemonic, as in the label of a menu item
    std::string menuPath;           ///< The submenus of the group which lead to it: "File/New"
    CommandMenus contextMenus;      ///< The context menus which have it too
    std::string description;        ///< The tooltip of the button. Empty: the label
    std::string icon;               ///< The name of an icon, or the absolute path of an image
    std::string toolbarName;        ///< What a toolbar layout calls the button. Empty: there is none
    std::string accelerator;        ///< Works in the whole window
    std::string canvasKey;          ///< Works only while the canvas has the keyboard, and no text is written
    std::optional<bool> checked;    ///< Set: the command is a switch. Running it flips this first
    bool enabled = true;
    std::function<void()> run;
    CommandPlace place;
};

/// A command as the registry has it
struct Command {
    CommandSpec spec;
    std::string action;  ///< With its prefix, for menus and buttons: "win.cmd.wordcount.refresh"
};

/// Shows the commands somewhere. They are drawn from their GAction, so `enabled` and `checked` need no message.
class CommandListener {
public:
    virtual void commandAdded(const Command& command) = 0;
    /// The registry has let go of it already
    virtual void commandRemoved(const Command& command) = 0;
    virtual void commandLabelChanged(const Command& command) = 0;

protected:
    ~CommandListener() = default;
};

/**
 * Every command is a GAction of the window. Menu, toolbar, command palette and shortcut sheet find the built-in actions
 * and these commands in the same way, by the name of the action.
 */
class CommandRegistry final {
public:
    /// @param prepareRun is called before each command
    explicit CommandRegistry(std::function<void()> prepareRun);
    ~CommandRegistry();
    CommandRegistry(const CommandRegistry&) = delete;
    CommandRegistry& operator=(const CommandRegistry&) = delete;

    /**
     * The command is there until the result is destroyed, which may be after the registry is.
     * An id is taken once: std::nullopt if there is a command with it already, or if it is empty.
     */
    [[nodiscard]] std::optional<xoj::util::Registration> add(CommandSpec spec);

    /// nullptr if there is none with this id. Valid until a command is added or removed
    const Command* find(std::string_view id) const;
    /// By their place, then in the order in which they were added
    std::vector<const Command*> getCommands() const;

    // These do nothing for an unknown id
    void setEnabled(std::string_view id, bool enabled);
    void setChecked(std::string_view id, bool checked);
    void setLabel(std::string_view id, std::string label);

    /// Runs a command, or the built-in action of this name if it needs no parameter.
    /// @return false if there is none or if it is disabled
    bool run(std::string_view id);

    /// Runs the command with this canvasKey. @return whether there is one: a disabled command keeps its key
    bool handleKey(const KeyEvent& event);

    /// Greys out all commands while a job blocks the application
    void setBlocked(bool blocked);
    /// The same for the commands of one group, also those which are added meanwhile
    void setGroupBlocked(const std::string& group, bool blocked);

    /// Gives the commands to the window, and their accelerators to its application
    void attachWindow(GtkApplicationWindow* window);
    void detachWindow();

    /// The listener hears of changes until the result is destroyed. It is not told about the present commands
    [[nodiscard]] xoj::util::Registration listen(CommandListener& listener);

private:
    struct Entry;

    Entry* findEntry(std::string_view id) const;
    std::string makeActionName(std::string_view id) const;
    void addToWindow(const Entry& entry);
    /// Gives the commands with this accelerator their order again, before the actions of the menu
    void orderAccelerator(const std::string& accelerator);
    void remove(const std::shared_ptr<Entry>& entry);
    void activate(std::shared_ptr<Entry> entry);
    void updateEnabled(const Entry& entry);
    /// Keeps the window, or nullptr, in `window`: it becomes nullptr by itself when the window is gone
    void setWindow(GtkApplicationWindow* win);
    void notify(void (CommandListener::*message)(const Command&), const Command& command);

    std::function<void()> prepareRun;
    std::vector<std::shared_ptr<Entry>> entries;
    std::vector<std::string> actionsBefore;  ///< Those which had accelerators when the window got the commands
    xoj::util::ListenerList<CommandListener> listeners;
    GtkApplicationWindow* window = nullptr;  ///< A weak pointer, see setWindow()
    bool blocked = false;
    std::set<std::string> blockedGroups;
    xoj::util::AliveFlag aliveFlag;
};
