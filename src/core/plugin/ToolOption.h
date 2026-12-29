/*
 * Xournal++
 *
 * A setting of a plugin as an option of one of its tools, for the style bar
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include "config-features.h"  // for ENABLE_PLUGINS

#ifdef ENABLE_PLUGINS

#include <memory>  // for shared_ptr, weak_ptr
#include <string>  // for string

#include "control/stylebar/StyleOption.h"  // for StyleOption

class Plugin;
struct PluginFieldGroup;
namespace xoj::form {
struct FormField;
}

namespace xoj::plugin {

class ToolScript;

/// Does nothing once the tool or the group with the setting is gone
class ToolOption final: public xoj::stylebar::StyleOption {
public:
    /// @param field one of the group
    ToolOption(const ToolScript& tool, const std::shared_ptr<const PluginFieldGroup>& group,
               const xoj::form::FormField& field);
    ~ToolOption() override;

    bool isOf(const std::shared_ptr<const PluginFieldGroup>& other) const { return group.lock() == other; }

    const xoj::form::Field& getField() const override { return *field; }
    xoj::json::Value getValue() const override;
    std::string store(const xoj::json::Value& value, const xoj::form::PickedFile* picked) override;
    void tell(const std::string& refusal) override;

private:
    /// nullptr if it is over
    Plugin* getPlugin() const;

    std::weak_ptr<const ToolScript> tool;
    std::weak_ptr<const PluginFieldGroup> group;
    std::shared_ptr<const xoj::form::Field> field;
};

}  // namespace xoj::plugin

#endif
