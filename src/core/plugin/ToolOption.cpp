#include "ToolOption.h"

#ifdef ENABLE_PLUGINS

#include <optional>  // for optional

#include "gui/form/Field.h"  // for Field, PickedFile
#include "gui/form/Form.h"   // for FormField

#include "Plugin.h"      // for Plugin, PluginFieldGroup
#include "ScriptTool.h"  // for ToolScript

namespace xoj::plugin {

ToolOption::ToolOption(const ToolScript& tool, const std::shared_ptr<const PluginFieldGroup>& group,
                       const xoj::form::FormField& field):
        tool(tool.weak_from_this()), group(group), field(field.field) {}

ToolOption::~ToolOption() = default;

Plugin* ToolOption::getPlugin() const {
    const auto script = tool.lock();
    return script && !script->isRemoved() && !group.expired() ? &script->getPlugin() : nullptr;
}

xoj::json::Value ToolOption::getValue() const {
    const Plugin* plugin = getPlugin();
    return plugin ? plugin->getFieldValue(*field) : field->getDefault();
}

std::string ToolOption::store(const xoj::json::Value& value, const xoj::form::PickedFile* picked) {
    // Held: `check` is a function of the script
    const auto script = tool.lock();
    const auto fields = group.lock();
    Plugin* plugin = getPlugin();
    if (!plugin) {
        return {};
    }
    std::string refusal = plugin->findRefusal(*fields, *field, value);
    return refusal.empty() ? plugin->storeFieldValue(*field, value, picked) : refusal;
}

void ToolOption::tell(const std::string& refusal) {
    if (Plugin* plugin = getPlugin()) {
        plugin->showToast(plugin->describeRefusal(*field, refusal));
    }
}

}  // namespace xoj::plugin

#endif
