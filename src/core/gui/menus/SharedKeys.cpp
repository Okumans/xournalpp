#include "SharedKeys.h"

#include <algorithm>

#include "control/commands/CanvasShortcut.h"
#include "control/commands/CommandRegistry.h"
#include "gui/inputdevices/BareKeyShortcuts.h"
#include "util/i18n.h"

#include "MenuIndex.h"

namespace xoj::menu {
namespace {

std::string join(const std::vector<std::string>& parts, const char* separator) {
    std::string text;
    for (const std::string& part: parts) {
        text += (text.empty() ? "" : separator) + part;
    }
    return text;
}

/// The other actions with the accelerator
std::vector<std::string> usersOfAccelerator(const Command& command, GtkApplication* app,
                                            const std::vector<MenuCommand>& menu) {
    std::vector<std::string> users;
    char** actions = gtk_application_get_actions_for_accel(app, command.spec.accelerator.c_str());
    for (char** a = actions; a && *a; ++a) {
        if (command.action == *a) {
            continue;
        }
        const auto it = std::find_if(menu.begin(), menu.end(), [&](const auto& c) { return c.detailedAction == *a; });
        users.push_back(it == menu.end() ? *a : it->label);
    }
    g_strfreev(actions);
    return users;
}

/// The other commands and the built-in tools with the key of the canvas
std::vector<std::string> usersOfCanvasKey(const Command& command, const std::vector<const Command*>& all) {
    std::vector<std::string> users;
    const auto key = xoj::commands::parseShortcut(command.spec.canvasKey);
    if (!key) {
        return users;
    }
    for (const Command* other: all) {
        const auto otherKey = xoj::commands::parseShortcut(other->spec.canvasKey);
        if (other != &command && otherKey && otherKey->keyval == key->keyval &&
            otherKey->modifiers == key->modifiers) {
            users.push_back(other->spec.label);
        }
    }
    const auto caps = acceleratorToKeys(command.spec.canvasKey.c_str());
    for (const auto& binding: xoj::keys::bareKeyBindings()) {
        if (xoj::keys::keyCaps(binding.keyLabel) == caps) {
            users.emplace_back(binding.description);
        }
    }
    return users;
}

}  // namespace

std::vector<std::string> describeSharedKeys(const CommandRegistry& commands, const std::string& group,
                                            GtkApplication* app, GMenuModel* model) {
    const auto all = commands.getCommands();
    const auto menu = collectMenuCommands(model);
    std::vector<std::string> sentences;
    auto describe = [&](const Command& command, const std::string& accelerator, const std::vector<std::string>& users) {
        if (!users.empty()) {
            sentences.push_back(FS(_F("{1} is the key of \"{2}\" and of: {3}") %
                                   join(acceleratorToKeys(accelerator.c_str()), "+") % command.spec.label %
                                   join(users, ", ")));
        }
    };
    for (const Command* command: all) {
        if (command->spec.group.id == group) {
            if (!command->spec.accelerator.empty()) {
                describe(*command, command->spec.accelerator, usersOfAccelerator(*command, app, menu));
            }
            describe(*command, command->spec.canvasKey, usersOfCanvasKey(*command, all));
        }
    }
    return sentences;
}

}  // namespace xoj::menu
