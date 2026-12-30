/*
 * Xournal++
 *
 * The tabs of the sidebar
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <functional>  // for function
#include <memory>      // for shared_ptr, unique_ptr
#include <optional>    // for optional
#include <string>      // for string
#include <vector>      // for vector

#include "control/commands/CommandRegistry.h"  // for CommandPlace
#include "util/ListenerList.h"                 // for ListenerList
#include "util/Registration.h"                 // for Registration
#include "util/raii/AliveFlag.h"               // for AliveFlag

class AbstractSidebarPage;

struct SidebarTab {
    std::string id;      ///< Unique
    std::string name;    ///< For the user
    std::string icon;    ///< The name of an icon, or the absolute path of an image
    CommandPlace place;  ///< As for commands: a tab which is added again gets its old place
    /// Makes the contents, for each window
    std::function<std::unique_ptr<AbstractSidebarPage>()> makePage;
    /// If the user leaves it open, it is open again after another document was opened, after a restart, and when it is
    /// added again. The others give way to the first tab then
    bool staysOpen = false;
};

/// Shows the tabs somewhere
class SidebarTabListener {
public:
    virtual void tabAdded(const SidebarTab& tab) = 0;
    /// The registry has let go of it already
    virtual void tabRemoved(const SidebarTab& tab) = 0;

protected:
    ~SidebarTabListener() = default;
};

/**
 * Knows the tabs also while there is no window. The built-in ones are added like all others, see BuiltInTabs.h.
 * A tab may come and go at any time, also while the listeners of a DocumentHandler, among them its page, are told.
 * A page which comes then hears of the next message, not of the one which is being told.
 */
class SidebarTabs final {
public:
    SidebarTabs() = default;
    SidebarTabs(const SidebarTabs&) = delete;
    SidebarTabs& operator=(const SidebarTabs&) = delete;

    /**
     * The tab is there until the result is destroyed, which may be after the registry is.
     * An id is taken once: std::nullopt if there is a tab with it already, or if it is empty.
     */
    [[nodiscard]] std::optional<xoj::util::Registration> add(SidebarTab tab);

    /// By their place, then in the order in which they were added
    const std::vector<std::shared_ptr<const SidebarTab>>& getTabs() const { return tabs; }

    /// The listener hears of changes until the result is destroyed. It is not told about the present tabs
    [[nodiscard]] xoj::util::Registration listen(SidebarTabListener& listener);

private:
    void remove(const std::shared_ptr<const SidebarTab>& tab);
    void notify(void (SidebarTabListener::*message)(const SidebarTab&), const SidebarTab& tab);

    std::vector<std::shared_ptr<const SidebarTab>> tabs;
    xoj::util::ListenerList<SidebarTabListener> listeners;
    xoj::util::AliveFlag aliveFlag;
};
