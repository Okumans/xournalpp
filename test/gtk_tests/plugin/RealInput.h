/*
 * Xournal++
 *
 * Keys and clicks which come from the X server, as those of the user do. GTK 4 lets no test make an event of its own
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cmath>
#include <functional>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "WaitFor.h"

#ifndef _WIN32
#include <dlfcn.h>

namespace xoj::test {

class RealInput final {
public:
    static constexpr unsigned long RETURN = 0xff0d;  ///< The number of X

    RealInput() = default;
    ~RealInput() {
        setTracked(focusedWindow, nullptr);
        setTracked(pointerWindow, nullptr);
    }
    RealInput(const RealInput&) = delete;
    RealInput& operator=(const RealInput&) = delete;

    /// @return whether there is an X server which takes them. Everywhere else a test has nothing to do
    bool open(GtkWindow* window) {
        GdkDisplay* gdk = gtk_widget_get_display(GTK_WIDGET(window));
        if (std::string(G_OBJECT_TYPE_NAME(gdk)) != "GdkX11Display") {
            return false;
        }
        // Not linked: only this test wants them, and only here
        void* program = dlopen(nullptr, RTLD_NOW);
        void* x11 = dlopen("libX11.so.6", RTLD_NOW);
        void* xtst = dlopen("libXtst.so.6", RTLD_NOW);
        const bool all = get(program, "gdk_x11_display_get_xdisplay", displayOf) &&
                         get(program, "gdk_x11_surface_get_xid", idOf) &&
                         get(xtst, "XTestFakeButtonEvent", fakeButton) &&
                         get(xtst, "XTestFakeMotionEvent", fakeMotion) && get(xtst, "XTestFakeKeyEvent", fakeKey) &&
                         get(x11, "XSync", sync) && get(x11, "XKeysymToKeycode", codeOf) &&
                         get(x11, "XSetInputFocus", setInputFocus) && get(x11, "XDefaultRootWindow", rootOf) &&
                         get(x11, "XTranslateCoordinates", translate) && get(x11, "XQueryPointer", queryPointer);
        if (!all) {
            return false;
        }
        display = displayOf(gdk);
        giveKeyboardTo(window);
        return true;
    }
    /// There is no window manager to do it
    void giveKeyboardTo(GtkWindow* window) {
        ASSERT_TRUE(waitFor(
                [&]() {
                    return gtk_widget_get_mapped(GTK_WIDGET(window)) &&
                           gtk_native_get_surface(GTK_NATIVE(window)) != nullptr &&
                           gtk_widget_get_width(GTK_WIDGET(window)) > 0;
                },
                5))
                << "window was not mapped before taking keyboard focus";
        // Ensure XMapWindow has reached the X server so XSetInputFocus does not fail on an unviewable window
        sync(display, 0);
        setInputFocus(display, idOf(gtk_native_get_surface(GTK_NATIVE(window))), 1, 0);
        send(
                [&]() {
                    return gtk_window_is_active(window) && (!focusedWindow || focusedWindow == GTK_WIDGET(window) ||
                                                            !gtk_window_is_active(GTK_WINDOW(focusedWindow)));
                },
                "window did not get keyboard focus");
        setTracked(focusedWindow, GTK_WIDGET(window));
    }
    void moveTo(GtkWidget* widget) {
        moveTo(widget, static_cast<double>(gtk_widget_get_width(widget)) / 2,
               static_cast<double>(gtk_widget_get_height(widget)) / 2);
    }
    void moveTo(GtkWidget* widget, double localX, double localY) {
        GtkNative* native = gtk_widget_get_native(widget);
        ASSERT_NE(native, nullptr);
        const graphene_point_t local{static_cast<float>(localX), static_cast<float>(localY)};
        graphene_point_t at;
        ASSERT_TRUE(gtk_widget_compute_point(widget, GTK_WIDGET(native), &local, &at));
        double dx = 0, dy = 0;
        gtk_native_get_surface_transform(native, &dx, &dy);
        int x = 0, y = 0;
        unsigned long child = 0;
        translate(display, idOf(gtk_native_get_surface(native)), rootOf(display), 0, 0, &x, &y, &child);
        const int tx = x + static_cast<int>(at.x + dx);
        const int ty = y + static_cast<int>(at.y + dy);
        unsigned long rootRet = 0, childRet = 0;
        int rx = 0, ry = 0, wx = 0, wy = 0;
        unsigned mask = 0;
        const bool alreadyThere =
                queryPointer(display, rootOf(display), &rootRet, &childRet, &rx, &ry, &wx, &wy, &mask) && rx == tx &&
                ry == ty;
        const double targetX = at.x + dx;
        const double targetY = at.y + dy;
        EventWait wait(GTK_WIDGET(native), [targetX, targetY](GdkEvent* event) {
            const GdkEventType type = gdk_event_get_event_type(event);
            if (type != GDK_MOTION_NOTIFY && type != GDK_ENTER_NOTIFY) {
                return false;
            }
            double ex = 0, ey = 0;
            return gdk_event_get_position(event, &ex, &ey) && std::abs(ex - targetX) <= 1.5 &&
                   std::abs(ey - targetY) <= 1.5;
        });
        if (alreadyThere) {
            // Move away slightly so the X server emits a fresh MotionNotify at the target coordinates
            fakeMotion(display, -1, tx > 5 ? tx - 5 : tx + 5, ty, 0);
        }
        fakeMotion(display, -1, tx, ty, 0);
        send([&]() { return wait.received; }, "pointer motion did not arrive");
        setTracked(pointerWindow, GTK_WIDGET(native));
    }
    void button(bool down) { button(1, down); }
    void button(unsigned btn, bool down) {
        GtkWidget* target = pointerWindow ? pointerWindow : focusedWindow;
        ASSERT_NE(target, nullptr) << "no window for pointer button event";
        const GdkEventType want = down ? GDK_BUTTON_PRESS : GDK_BUTTON_RELEASE;
        EventWait wait(target, [want, btn](GdkEvent* event) {
            return gdk_event_get_event_type(event) == want && gdk_button_event_get_button(event) == btn;
        });
        fakeButton(display, btn, down, 0);
        send([&]() { return wait.received; }, down ? "button press did not arrive" : "button release did not arrive");
    }
    /// Mouse wheel notch: down = button 5, up = button 4
    void wheel(bool down) {
        GtkWidget* target = pointerWindow ? pointerWindow : focusedWindow;
        ASSERT_NE(target, nullptr) << "no window for wheel event";
        const unsigned btn = down ? 5 : 4;
        EventWait wait(target, [](GdkEvent* event) { return gdk_event_get_event_type(event) == GDK_SCROLL; });
        fakeButton(display, btn, true, 0);
        fakeButton(display, btn, false, 0);
        send([&]() { return wait.received; }, "wheel scroll did not arrive");
    }
    /// The server repeats it while it is down
    void key(unsigned long key, bool down) {
        ASSERT_NE(focusedWindow, nullptr) << "no window has keyboard focus";
        const unsigned char code = codeOf(display, key);
        const GdkEventType want = down ? GDK_KEY_PRESS : GDK_KEY_RELEASE;
        EventWait wait(focusedWindow, [want, code](GdkEvent* event) {
            return gdk_event_get_event_type(event) == want && gdk_key_event_get_keycode(event) == code;
        });
        fakeKey(display, code, down, 0);
        send([&]() { return wait.received; }, down ? "key press did not arrive" : "key release did not arrive");
    }
    void tap(unsigned long which) {
        key(which, true);
        key(which, false);
        runMainLoop(400);  // GTK clicks a button 250 ms after the key
    }
    void hold(unsigned long which, int milliseconds) {
        key(which, true);
        runMainLoop(milliseconds);
        key(which, false);
        runMainLoop(400);
    }

private:
    using Display = void*;

    /// Attaches a non-consuming capture controller to `window` (and any mapped popovers inside it) while waiting
    struct EventWait {
        struct Attached {
            GtkWidget* widget = nullptr;
            GtkEventController* controller = nullptr;
        };
        std::vector<Attached> attached;
        std::function<bool(GdkEvent*)> matches;
        bool received = false;

        EventWait(GtkWidget* window, std::function<bool(GdkEvent*)> match): matches(std::move(match)) {
            if (!window) {
                return;
            }
            std::vector<GtkWidget*> targets;
            targets.push_back(window);
            collectPopovers(window, targets);
            attached.reserve(targets.size());
            for (GtkWidget* w: targets) {
                auto& entry = attached.emplace_back();
                entry.widget = w;
                g_object_add_weak_pointer(G_OBJECT(w), reinterpret_cast<gpointer*>(&entry.widget));
                entry.controller = gtk_event_controller_legacy_new();
                gtk_event_controller_set_propagation_phase(entry.controller, GTK_PHASE_CAPTURE);
                g_signal_connect(entry.controller, "event",
                                 G_CALLBACK(+[](GtkEventControllerLegacy*, GdkEvent* event, gpointer d) -> gboolean {
                                     auto* self = static_cast<EventWait*>(d);
                                     if (self->matches(event)) {
                                         self->received = true;
                                     }
                                     return FALSE;
                                 }),
                                 this);
                gtk_widget_add_controller(w, entry.controller);
            }
        }
        ~EventWait() {
            for (auto& entry: attached) {
                if (entry.widget) {
                    g_signal_handlers_disconnect_by_data(entry.controller, this);
                    gtk_widget_remove_controller(entry.widget, entry.controller);
                    g_object_remove_weak_pointer(G_OBJECT(entry.widget), reinterpret_cast<gpointer*>(&entry.widget));
                }
            }
        }
        EventWait(const EventWait&) = delete;
        EventWait& operator=(const EventWait&) = delete;

        static void collectPopovers(GtkWidget* root, std::vector<GtkWidget*>& out) {
            for (GtkWidget* c = gtk_widget_get_first_child(root); c; c = gtk_widget_get_next_sibling(c)) {
                if (GTK_IS_POPOVER(c)) {
                    out.push_back(c);
                }
                collectPopovers(c, out);
            }
        }
    };

    static void setTracked(GtkWidget*& slot, GtkWidget* next) {
        if (slot) {
            g_object_remove_weak_pointer(G_OBJECT(slot), reinterpret_cast<gpointer*>(&slot));
        }
        slot = next;
        if (slot) {
            g_object_add_weak_pointer(G_OBJECT(slot), reinterpret_cast<gpointer*>(&slot));
        }
    }

    template <class F>
    static bool get(void* library, const char* name, F& function) {
        function = library ? reinterpret_cast<F>(dlsym(library, name)) : nullptr;
        return function != nullptr;
    }
    void send(const std::function<bool()>& arrived, const char* what) {
        sync(display, 0);
        EXPECT_TRUE(waitFor(arrived, 5)) << what;
        // Drain callbacks posted asynchronously by the event handler (e.g. BlockView::activate)
        waitFor([]() { return true; }, 1);
    }

    Display display = nullptr;
    GtkWidget* focusedWindow = nullptr;
    GtkWidget* pointerWindow = nullptr;
    Display (*displayOf)(GdkDisplay*) = nullptr;
    unsigned long (*idOf)(GdkSurface*) = nullptr;
    int (*fakeButton)(Display, unsigned, int, unsigned long) = nullptr;
    int (*fakeMotion)(Display, int, int, int, unsigned long) = nullptr;
    int (*fakeKey)(Display, unsigned, int, unsigned long) = nullptr;
    int (*sync)(Display, int) = nullptr;
    unsigned char (*codeOf)(Display, unsigned long) = nullptr;
    int (*setInputFocus)(Display, unsigned long, int, unsigned long) = nullptr;
    unsigned long (*rootOf)(Display) = nullptr;
    int (*translate)(Display, unsigned long, unsigned long, int, int, int*, int*, unsigned long*) = nullptr;
    int (*queryPointer)(Display, unsigned long, unsigned long*, unsigned long*, int*, int*, int*, int*,
                        unsigned*) = nullptr;
};

}  // namespace xoj::test
#endif
