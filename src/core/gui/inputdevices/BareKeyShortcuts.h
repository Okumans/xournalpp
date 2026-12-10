#pragma once

#include <vector>

#include <gdk/gdk.h>

class Control;

namespace xoj::keys {

struct BareKeyBinding {
    const char* keyLabel;
    const char* description;
    const char* group;
};

std::vector<BareKeyBinding> bareKeyBindings();
bool handleBareKey(Control* control, guint keyval, GdkModifierType state);

}  // namespace xoj::keys
