#include "CommandMenuItems.h"

#include <string>  // for string

#include "control/commands/CommandRegistry.h"  // for Command, CommandSpec
#include "util/raii/GVariantSPtr.h"            // for GVariantSPtr

#include "MenuIndex.h"  // for escapeMnemonic, CANVAS_KEY_ATTRIBUTE

namespace xoj::menu {

xoj::util::GObjectSPtr<GMenuItem> makeItem(const Command& command) {
    const CommandSpec& spec = command.spec;
    const std::string label = spec.labelHasMnemonic ? spec.label : escapeMnemonic(spec.label);
    xoj::util::GObjectSPtr<GMenuItem> item(g_menu_item_new(label.c_str(), command.action.c_str()), xoj::util::adopt);
    if (!spec.canvasKey.empty()) {
        g_menu_item_set_attribute(item.get(), CANVAS_KEY_ATTRIBUTE, "s", spec.canvasKey.c_str());
    }
    return item;
}

bool replaceItem(GMenu* menu, const Command& command) {
    GMenuModel* model = G_MENU_MODEL(menu);
    for (int i = 0; i < g_menu_model_get_n_items(model); ++i) {
        bool hasItems = false;
        for (const char* link: {G_MENU_LINK_SUBMENU, G_MENU_LINK_SECTION}) {
            const xoj::util::GObjectSPtr<GMenuModel> child(g_menu_model_get_item_link(model, i, link),
                                                           xoj::util::adopt);
            hasItems = hasItems || child;
            if (child && replaceItem(G_MENU(child.get()), command)) {
                return true;
            }
        }
        if (hasItems) {
            continue;
        }
        const xoj::util::GVariantSPtr action(
                g_menu_model_get_item_attribute_value(model, i, G_MENU_ATTRIBUTE_ACTION, G_VARIANT_TYPE_STRING),
                xoj::util::adopt);
        if (action && command.action == g_variant_get_string(action.get(), nullptr)) {
            g_menu_remove(menu, i);
            g_menu_insert_item(menu, i, makeItem(command).get());
            return true;
        }
    }
    return false;
}

}  // namespace xoj::menu
