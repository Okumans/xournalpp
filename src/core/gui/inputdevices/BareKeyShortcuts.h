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
/// Handles a bare tool/color/size key. Normally only while the canvas has focus; with fromChrome the caller has
/// already checked that focus sits on a toolbar or header widget (never a text field).
bool handleBareKey(Control* control, guint keyval, GdkModifierType state, bool fromChrome = false);

}  // namespace xoj::keys
