/*
 * Xournal++
 *
 * Plugins with panels in the sidebar of a window, which the test reads and uses as the user does
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <algorithm>
#include <functional>
#include <string>
#include <utility>
#include <vector>

#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "control/commands/CommandRegistry.h"
#include "gui/MainWindow.h"
#include "gui/sidebar/Sidebar.h"
#include "gui/sidebar/SidebarTabs.h"
#include "plugin/PluginController.h"
#include "undo/UndoRedoHandler.h"
#include "util/raii/GObjectSPtr.h"

#include "InstalledPluginFixture.h"
#include "PluginManagerDriver.h"
#include "WaitFor.h"

#ifdef ENABLE_PLUGINS

class PanelTest: public InstalledPluginTest {
protected:
    /// One plugin, "calltest", with the sidebar out and its panel "p" open
    void startWith(const std::string& script, const std::string& ini = "") {
        addPlugin("calltest", script, "api=2\npermissions=files\n" + ini);
        startWindow();
        openPanel();
    }
    void startWindow() {
        start();
        gtk_window_set_default_size(gtkWindow(), 1000, 700);
        control->setShowSidebar(true);
        xoj::test::runMainLoop();
        pump();
        makeSureFramesCome();
    }
    /**
     * On X11 under cage a window may get one to four frames and then none, not even when one is asked for: nothing in
     * it gets a size then. Hiding and showing it starts them again.
     */
    void makeSureFramesCome() const {
        GtkWidget* window = GTK_WIDGET(gtkWindow());
        for (int tries = 0; tries < 3 && !framesCome(); ++tries) {
            gtk_widget_set_visible(window, false);
            xoj::test::runMainLoop(100);
            gtk_window_present(gtkWindow());
            xoj::test::runMainLoop(200);
            pump();
        }
        EXPECT_TRUE(framesCome()) << "the window is not drawn";
    }
    bool framesCome() const {
        GdkFrameClock* clock = gtk_widget_get_frame_clock(GTK_WIDGET(gtkWindow()));
        if (!clock) {
            return false;
        }
        const gint64 before = gdk_frame_clock_get_frame_counter(clock);
        gdk_frame_clock_begin_updating(clock);
        const bool come =
                xoj::test::waitFor([&]() { return gdk_frame_clock_get_frame_counter(clock) >= before + 10; }, 1);
        gdk_frame_clock_end_updating(clock);
        return come;
    }
    void openPanel(const std::string& id = "calltest.p") {
        control->getSidebar()->selectTab(id);
        xoj::test::runMainLoop();
        pump();
    }
    void TearDown() override {
        destroyMessageDialogs();
        InstalledPluginTest::TearDown();
    }

    PluginController& plugins() const { return *control->getPluginController(); }
    /// Runs the command of the script
    void run(const std::string& name) {
        EXPECT_TRUE(control->getCommands().run("calltest." + name)) << name;
        settle();
    }
    /**
     * On a busy computer one step of the main loop may take the whole time: what is waiting then is done too, and new
     * rows get their places, which GTK gives them with the next frame. Before that they all lie at the top.
     */
    void settle() const {
        xoj::test::runMainLoop(60);
        pump();
        if (GdkFrameClock* clock = gtk_widget_get_frame_clock(GTK_WIDGET(gtkWindow()))) {
            const gint64 before = gdk_frame_clock_get_frame_counter(clock);
            gdk_frame_clock_request_phase(clock, GDK_FRAME_CLOCK_PHASE_LAYOUT);
            xoj::test::waitFor([&]() { return gdk_frame_clock_get_frame_counter(clock) > before; }, 2);
        }
    }

    /// As the user does it: opens the palette, types the name of the command, presses Return
    void runFromPalette(const std::string& name) {
        control->getWindow()->openCommandPalette();
        xoj::test::runMainLoop(200);
        GtkWidget* entry = findWidget(GTK_WIDGET(gtkWindow()),
                                      [](GtkWidget* w) { return GTK_IS_SEARCH_ENTRY(w) && gtk_widget_get_mapped(w); });
        ASSERT_TRUE(entry);
        gtk_editable_set_text(GTK_EDITABLE(entry), name.c_str());
        settle();
        g_signal_emit_by_name(entry, "activate");
        xoj::test::runMainLoop(600);
        pump();
    }

    /// The list which is on screen, or nullptr
    GtkWidget* list() const {
        return findWidget(GTK_WIDGET(gtkWindow()),
                          [](GtkWidget* w) { return GTK_IS_LIST_VIEW(w) && gtk_widget_get_mapped(w); });
    }
    /// The parts of a row which are visible, from the start of the line
    static std::vector<GtkWidget*> partsOf(GtkWidget* row) {
        std::vector<GtkWidget*> parts;
        findWidget(row, [&](GtkWidget* w) {
            if ((GTK_IS_LABEL(w) || GTK_IS_CHECK_BUTTON(w) || GTK_IS_IMAGE(w)) && gtk_widget_get_mapped(w)) {
                parts.push_back(w);
            }
            return false;
        });
        return parts;
    }
    static std::string textOf(GtkWidget* row) {
        std::string text;
        for (GtkWidget* w: partsOf(row)) {
            text += text.empty() ? "" : "|";
            if (GTK_IS_CHECK_BUTTON(w)) {
                text += gtk_check_button_get_active(GTK_CHECK_BUTTON(w)) ? "[x]" : "[ ]";
            } else {
                text += GTK_IS_LABEL(w) ? gtk_label_get_text(GTK_LABEL(w)) : "(icon)";
            }
        }
        return text;
    }
    /// Those which GTK has widgets for: all of a short list
    std::vector<GtkWidget*> rowWidgets() const {
        std::vector<std::pair<float, GtkWidget*>> found;
        GtkWidget* view = list();
        for (GtkWidget* w = view ? gtk_widget_get_first_child(view) : nullptr; w; w = gtk_widget_get_next_sibling(w)) {
            graphene_rect_t bounds;
            if (gtk_widget_get_mapped(w) && gtk_widget_compute_bounds(w, view, &bounds) && !partsOf(w).empty()) {
                found.emplace_back(bounds.origin.y, w);
            }
        }
        // Never by the address of the widget
        std::stable_sort(found.begin(), found.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
        std::vector<GtkWidget*> widgets;
        for (const auto& [y, w]: found) {
            widgets.push_back(w);
        }
        return widgets;
    }
    Lines rows() const {
        Lines texts;
        for (GtkWidget* w: rowWidgets()) {
            texts.push_back(textOf(w));
        }
        return texts;
    }
    /// nullptr if it is not there
    GtkWidget* row(const std::string& text) const {
        for (GtkWidget* w: rowWidgets()) {
            if (textOf(w).find(text) != std::string::npos) {
                return w;
            }
        }
        return nullptr;
    }
    size_t rowCount() const {
        return list() ? g_list_model_get_n_items(G_LIST_MODEL(gtk_list_view_get_model(GTK_LIST_VIEW(list())))) : 0;
    }
    std::string marked() const {
        for (GtkWidget* w: rowWidgets()) {
            if (gtk_widget_get_state_flags(w) & GTK_STATE_FLAG_SELECTED) {
                return textOf(w);
            }
        }
        return {};
    }
    std::string withKeyboard() const {
        GtkWidget* focus = gtk_window_get_focus(gtkWindow());
        return focus && list() && gtk_widget_get_parent(focus) == list() ? textOf(focus) : "";
    }

    /// Of ours: they come before those of GTK
    GtkEventController* controller(GType type) const {
        GtkEventController* found = nullptr;
        GListModel* all = gtk_widget_observe_controllers(list());
        for (guint i = 0; i < g_list_model_get_n_items(all); ++i) {
            auto* c = static_cast<GtkEventController*>(g_list_model_get_item(all, i));
            if (G_TYPE_CHECK_INSTANCE_TYPE(c, type) &&
                gtk_event_controller_get_propagation_phase(c) == GTK_PHASE_CAPTURE) {
                found = c;
            }
            g_object_unref(c);
        }
        g_object_unref(all);
        EXPECT_TRUE(found);
        return found;
    }
    /// The button goes down and up over this widget
    void clickAt(GtkWidget* widget, int presses = 1) const {
        ASSERT_TRUE(widget);
        const graphene_point_t middle{static_cast<float>(gtk_widget_get_width(widget)) / 2,
                                      static_cast<float>(gtk_widget_get_height(widget)) / 2};
        graphene_point_t p;
        ASSERT_TRUE(gtk_widget_compute_point(widget, list(), &middle, &p));
        GtkEventController* click = controller(GTK_TYPE_GESTURE_CLICK);
        g_signal_emit_by_name(click, "pressed", presses, double(p.x), double(p.y));
        g_signal_emit_by_name(click, "released", presses, double(p.x), double(p.y));
    }
    void click(const std::string& text) const {
        clickAt(row(text));
        settle();
    }
    GtkWidget* box(const std::string& text) const {
        GtkWidget* found = row(text);
        return found ? findWidget(found, [](GtkWidget* w) { return GTK_IS_CHECK_BUTTON(w); }) : nullptr;
    }
    void clickBox(const std::string& text) const {
        ASSERT_TRUE(box(text));
        gtk_widget_activate(box(text));
        settle();
    }
    /// The keyboard goes onto the row
    void focus(const std::string& text) const {
        ASSERT_TRUE(row(text)) << text;
        gtk_widget_grab_focus(row(text));
        settle();
    }
    /**
     * A key goes down, or repeats itself, on the widget with the keyboard. It takes the way it takes in GTK: from the
     * window to the widget, and back up to the sidebar.
     * @return whether someone has used it up
     */
    /// @param code the place of the key on the keyboard, 0 if a test does not care
    bool keyDown(guint keyval, GdkModifierType state = GdkModifierType(0), guint code = 0) const {
        gboolean handled = false;
        const auto way = wayToKeyboard();
        for (auto w = way.begin(); w != way.end() && !handled; ++w) {
            for (const auto& c: keyControllers(w->get(), GTK_PHASE_CAPTURE)) {
                if (!handled) {
                    g_signal_emit_by_name(c.get(), "key-pressed", keyval, code, state, &handled);
                }
            }
        }
        for (auto w = way.rbegin(); w != way.rend() && !handled; ++w) {
            // Those of the window have keys for the page
            if (GTK_IS_WINDOW(w->get())) {
                break;
            }
            for (const auto& c: keyControllers(w->get(), GTK_PHASE_BUBBLE)) {
                if (!handled) {
                    g_signal_emit_by_name(c.get(), "key-pressed", keyval, code, state, &handled);
                }
            }
        }
        if (!handled && state == 0 && !way.empty() && GTK_IS_BUTTON(way.back().get()) &&
            (keyval == GDK_KEY_Return || keyval == GDK_KEY_space)) {
            handled = gtk_widget_activate(way.back().get());
        }
        settle();
        return handled;
    }
    void keyUp(guint keyval, guint code = 0) const {
        for (const auto& w: wayToKeyboard()) {
            for (const auto& c: keyControllers(w.get(), GTK_PHASE_CAPTURE)) {
                g_signal_emit_by_name(c.get(), "key-released", keyval, code, GdkModifierType(0));
            }
        }
        settle();
    }
    /// Down and up. @return whether someone has used it up
    bool key(guint keyval, GdkModifierType state = GdkModifierType(0), guint code = 0) const {
        const bool handled = keyDown(keyval, state, code);
        keyUp(keyval, code);
        return handled;
    }

    GtkWidget* label(const std::string& text) const {
        return findWidget(GTK_WIDGET(gtkWindow()), [&](GtkWidget* w) {
            return GTK_IS_LABEL(w) && gtk_widget_get_mapped(w) && gtk_label_get_text(GTK_LABEL(w)) == text;
        });
    }
    /// A button below the list
    GtkWidget* button(const std::string& tooltip) const {
        return findWidget(GTK_WIDGET(gtkWindow()), [&](GtkWidget* w) {
            const char* text = GTK_IS_BUTTON(w) && gtk_widget_get_mapped(w) ? gtk_widget_get_tooltip_text(w) : nullptr;
            return text && text == tooltip;
        });
    }
    void clickButton(const std::string& tooltip) const {
        ASSERT_TRUE(button(tooltip)) << tooltip;
        g_signal_emit_by_name(button(tooltip), "clicked");
        settle();
    }
    /// Where the row is on screen
    float yOf(const std::string& text) const {
        graphene_rect_t bounds{};
        GtkWidget* w = row(text);
        EXPECT_TRUE(w && gtk_widget_compute_bounds(w, gtk_widget_get_ancestor(w, GTK_TYPE_SCROLLED_WINDOW), &bounds))
                << text;
        return bounds.origin.y;
    }
    void undo() {
        control->getUndoRedoHandler()->undo();
        settle();
    }

private:
    /// From the window to the widget with the keyboard. Only the window if that is outside of the sidebar: the page
    /// wants to see real events
    std::vector<xoj::util::WidgetSPtr> wayToKeyboard() const {
        std::vector<xoj::util::WidgetSPtr> way;
        GtkWidget* focus = gtk_window_get_focus(gtkWindow());
        if (focus && !gtk_widget_is_ancestor(focus, window->get("sidebarContents"))) {
            focus = nullptr;
        }
        for (GtkWidget* w = focus ? focus : GTK_WIDGET(gtkWindow()); w; w = gtk_widget_get_parent(w)) {
            way.emplace(way.begin(), w, xoj::util::ref);
        }
        return way;
    }
    static std::vector<xoj::util::GObjectSPtr<GtkEventController>> keyControllers(GtkWidget* widget,
                                                                                  GtkPropagationPhase phase) {
        std::vector<xoj::util::GObjectSPtr<GtkEventController>> found;
        const xoj::util::GObjectSPtr<GListModel> all(gtk_widget_observe_controllers(widget), xoj::util::adopt);
        for (guint i = 0; i < g_list_model_get_n_items(all.get()); ++i) {
            xoj::util::GObjectSPtr<GtkEventController> c(
                    static_cast<GtkEventController*>(g_list_model_get_item(all.get(), i)), xoj::util::adopt);
            if (GTK_IS_EVENT_CONTROLLER_KEY(c.get()) && gtk_event_controller_get_propagation_phase(c.get()) == phase) {
                found.push_back(std::move(c));
            }
        }
        return found;
    }
};

#endif
