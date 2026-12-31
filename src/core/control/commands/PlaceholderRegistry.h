/*
 * Xournal++
 *
 * Texts which are added while the program runs and which a toolbar layout can place
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <memory>    // for shared_ptr
#include <optional>  // for optional
#include <string>    // for string
#include <string_view>
#include <vector>  // for vector

#include "util/ListenerList.h"    // for ListenerList
#include "util/Registration.h"    // for Registration
#include "util/raii/AliveFlag.h"  // for AliveFlag

struct Placeholder {
    std::string id;           ///< What a toolbar layout calls it
    std::string description;  ///< What it is for
    std::string value;        ///< What it shows. Empty: nothing was set yet
};

class PlaceholderListener {
public:
    virtual void placeholderAdded(const Placeholder& placeholder) = 0;
    virtual void placeholderRemoved(const Placeholder& placeholder) = 0;
    virtual void placeholderChanged(const Placeholder& placeholder) = 0;

protected:
    ~PlaceholderListener() = default;
};

class PlaceholderRegistry final {
public:
    PlaceholderRegistry() = default;
    PlaceholderRegistry(const PlaceholderRegistry&) = delete;
    PlaceholderRegistry& operator=(const PlaceholderRegistry&) = delete;

    /// It is there until the result is destroyed. std::nullopt if the id is taken or empty
    [[nodiscard]] std::optional<xoj::util::Registration> add(std::string id, std::string description);

    /// Nothing for an unknown id
    void setValue(std::string_view id, std::string value);

    const std::vector<std::shared_ptr<Placeholder>>& getPlaceholders() const { return entries; }

    /// The listener hears of changes until the result is destroyed
    [[nodiscard]] xoj::util::Registration listen(PlaceholderListener& listener);

private:
    void notify(void (PlaceholderListener::*message)(const Placeholder&), const Placeholder& placeholder);

    std::vector<std::shared_ptr<Placeholder>> entries;
    xoj::util::ListenerList<PlaceholderListener> listeners;
    xoj::util::AliveFlag aliveFlag;
};
