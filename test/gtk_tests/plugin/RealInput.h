/*
 * Xournal++
 *
 * Keys and clicks which come from the X server, as those of the user do. GTK 4 lets no test make an event of its own
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <string>
#include <type_traits>

#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "WaitFor.h"

#ifndef _WIN32
#include <dlfcn.h>

namespace xoj::test {

class RealInput final {
public:
    static constexpr unsigned long RETURN = 0xff0d;  ///< The number of X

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
                         get(x11, "XTranslateCoordinates", translate);
        if (!all) {
            return false;
        }
        display = displayOf(gdk);
        giveKeyboardTo(window);
        return true;
    }
    /// There is no window manager to do it
    void giveKeyboardTo(GtkWindow* window) {
        setInputFocus(display, idOf(gtk_native_get_surface(GTK_NATIVE(window))), 1, 0);
        send(200);
    }
    void moveTo(GtkWidget* widget) {
        GtkNative* native = gtk_widget_get_native(widget);
        const graphene_point_t middle{static_cast<float>(gtk_widget_get_width(widget)) / 2,
                                      static_cast<float>(gtk_widget_get_height(widget)) / 2};
        graphene_point_t at;
        ASSERT_TRUE(gtk_widget_compute_point(widget, GTK_WIDGET(native), &middle, &at));
        double dx = 0, dy = 0;
        gtk_native_get_surface_transform(native, &dx, &dy);
        int x = 0, y = 0;
        unsigned long child = 0;
        translate(display, idOf(gtk_native_get_surface(native)), rootOf(display), 0, 0, &x, &y, &child);
        fakeMotion(display, -1, x + static_cast<int>(at.x + dx), y + static_cast<int>(at.y + dy), 0);
        send(80);
    }
    void button(bool down) {
        fakeButton(display, 1, down, 0);
        send(80);
    }
    /// The server repeats it while it is down
    void key(unsigned long key, bool down) {
        fakeKey(display, codeOf(display, key), down, 0);
        send(40);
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

    template <class F>
    static bool get(void* library, const char* name, F& function) {
        function = library ? reinterpret_cast<F>(dlsym(library, name)) : nullptr;
        return function != nullptr;
    }
    void send(int wait) {
        sync(display, 0);
        runMainLoop(wait);
    }

    Display display = nullptr;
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
};

}  // namespace xoj::test
#endif
