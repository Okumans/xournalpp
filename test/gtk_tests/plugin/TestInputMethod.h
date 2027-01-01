/*
 * Xournal++
 *
 * An input method of the tests, which composes text as one of the user does
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <string>
#include <utility>

#include <gtk/gtk.h>

namespace xoj::test::im {

/// An input method of the test: while `composing`, letters are marked text, and Enter takes it into the field
struct TestInput {
    GtkIMContextSimple parent;
};
struct TestInputClass {
    GtkIMContextSimpleClass parent;
};
inline bool composing = false;
inline std::string imText;  ///< What is composed
inline int givenUp = 0;     ///< How often the marked text was thrown away

inline GType testInputType() {
    static const GType type = []() {
        const GType made = g_type_register_static_simple(
                GTK_TYPE_IM_CONTEXT_SIMPLE, "XojTestInput", sizeof(TestInputClass),
                +[](gpointer given, gpointer) {
                    auto* context = GTK_IM_CONTEXT_CLASS(given);
                    static gboolean (*usual)(GtkIMContext*, GdkEvent*) = nullptr;
                    usual = context->filter_keypress;
                    context->filter_keypress = +[](GtkIMContext* self, GdkEvent* event) -> gboolean {
                        const guint key = gdk_key_event_get_keyval(event);
                        const bool down = gdk_event_get_event_type(event) == GDK_KEY_PRESS;
                        if (down && composing && key >= GDK_KEY_a && key <= GDK_KEY_z) {
                            if (imText.empty()) {
                                g_signal_emit_by_name(self, "preedit-start");
                            }
                            imText += static_cast<char>(key);
                            g_signal_emit_by_name(self, "preedit-changed");
                            return true;
                        }
                        if (down && !imText.empty() && key == GDK_KEY_Return) {
                            const std::string taken = std::exchange(imText, {});
                            g_signal_emit_by_name(self, "preedit-changed");
                            g_signal_emit_by_name(self, "preedit-end");
                            g_signal_emit_by_name(self, "commit", taken.c_str());
                            return true;
                        }
                        return usual(self, event);
                    };
                    context->get_preedit_string =
                            +[](GtkIMContext*, char** text, PangoAttrList** attributes, int* cursor) {
                                if (text) {
                                    *text = g_strdup(imText.c_str());
                                }
                                if (attributes) {
                                    *attributes = pango_attr_list_new();
                                }
                                if (cursor) {
                                    *cursor = static_cast<int>(imText.size());
                                }
                            };
                    context->reset = +[](GtkIMContext* self) {
                        if (!imText.empty()) {
                            ++givenUp;
                            imText.clear();
                            g_signal_emit_by_name(self, "preedit-changed");
                        }
                    };
                },
                sizeof(TestInput), nullptr, GTypeFlags(0));
        g_io_extension_point_implement("gtk-im-module", made, "xoj-test", 0);
        return made;
    }();
    return type;
}

}  // namespace xoj::test::im
