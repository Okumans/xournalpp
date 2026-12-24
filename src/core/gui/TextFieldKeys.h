/*
 * Xournal++
 *
 * Which keys belong to a text field of the window while it has the keyboard
 *
 * @license GNU GPLv2 or later
 */
#pragma once

#include <gtk/gtk.h>

namespace xoj::keys {

/**
 * True if, while a text field has the keyboard, the accelerator (key, mods) is the field's and must not run its action:
 * it types a character, or it is bound to an action that edits (ActionDatabase::isTextEditingAction).
 */
bool textFieldKeepsAccelerator(GtkApplication* app, guint key, GdkModifierType mods);

/**
 * GTK runs application accelerators before the focused widget gets the key. This gives the field the keys it keeps
 * (see textFieldKeepsAccelerator): they reach the field and nothing else, whether or not the field has a use for them
 * at that moment (e.g. an undo with nothing left to undo). Every other accelerator keeps working from the field.
 */
void giveTextFieldsTheirKeys(GtkWindow* window);

}  // namespace xoj::keys
