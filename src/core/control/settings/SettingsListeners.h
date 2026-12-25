/*
 * Xournal++
 *
 * Who wants to know that settings have changed
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstdint>     // for uint32_t, uint64_t
#include <functional>  // for function
#include <map>         // for map
#include <memory>      // for shared_ptr, weak_ptr

/**
 * What a changed setting affects. Every setter which saves names it (Settings::changed()), and each part of the
 * application which draws or keeps a copy of such a value subscribes to it (Settings::onChange()).
 */
enum class SettingsGroup : uint32_t {
    None = 0,                ///< Nothing to update: the value is read when it is used, or whoever sets it shows it
    PageLook = 1U << 0,      ///< Colours, shadow and recolouring of the canvas
    SidebarLook = 1U << 1,   ///< How the page miniatures are drawn
    Cursor = 1U << 2,        ///< The pointer on the canvas
    ScrollSpace = 1U << 3,   ///< The empty space around the pages
    PagePairs = 1U << 4,     ///< Which pages are side by side
    ScrollWindow = 1U << 5,  ///< Scrollbars and the side of the sidebar
    WindowTitle = 1U << 6,
    Theme = 1U << 7,    ///< Light or dark, and the icons
    Toolbar = 1U << 8,  ///< What the toolbar items are made of
    Dpi = 1U << 9,
    Autosave = 1U << 10,
    Input = 1U << 11,  ///< Devices, buttons and touch
    PdfCache = 1U << 12,
};

constexpr SettingsGroup operator|(SettingsGroup a, SettingsGroup b) {
    return static_cast<SettingsGroup>(static_cast<uint32_t>(a) | static_cast<uint32_t>(b));
}
constexpr SettingsGroup operator&(SettingsGroup a, SettingsGroup b) {
    return static_cast<SettingsGroup>(static_cast<uint32_t>(a) & static_cast<uint32_t>(b));
}
/// Whether the two have a group in common
constexpr bool intersects(SettingsGroup a, SettingsGroup b) { return (a & b) != SettingsGroup::None; }

/// Ends the subscription when destroyed. It may outlive what it was subscribed to.
class SettingsSubscription {
public:
    SettingsSubscription() = default;
    SettingsSubscription(SettingsSubscription&& other) noexcept;
    SettingsSubscription& operator=(SettingsSubscription&& other) noexcept;
    ~SettingsSubscription();

    void reset();

private:
    friend class SettingsListeners;
    struct State;
    SettingsSubscription(std::weak_ptr<State> state, uint64_t id);

    std::weak_ptr<State> state;
    uint64_t id = 0;
};

/**
 * Collects the changed groups and tells the subscribers when asked to, each at most once per delivery.
 * For the UI thread only.
 */
class SettingsListeners {
public:
    using Callback = std::function<void(SettingsGroup)>;

    SettingsListeners();

    /// @param callback gets those of `groups` which changed
    [[nodiscard]] SettingsSubscription subscribe(SettingsGroup groups, Callback callback);

    void add(SettingsGroup groups);
    bool hasPending() const;
    /// Forgets what was added: for loading, which is no change
    void discard();
    /// A callback may change settings (they are delivered next time), subscribe and unsubscribe
    void deliver();

private:
    std::shared_ptr<SettingsSubscription::State> state;
    SettingsGroup pending = SettingsGroup::None;
};
