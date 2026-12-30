/*
 * Xournal++
 *
 * Tests: a plugin whose tool has options, and what a user does with them in the style bar
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <functional>
#include <string>
#include <vector>

#include "control/Control.h"
#include "control/settings/Settings.h"
#include "control/toolstyle/ToolController.h"
#include "gui/stylebar/StyleBar.h"
#include "plugin/Plugin.h"
#include "plugin/PluginController.h"
#include "plugin/PluginSettings.h"

#include "ChooserDriver.h"
#include "FormDriver.h"
#include "InstalledPluginFixture.h"
#include "LuaApiFixture.h"
#include "ToastTexts.h"
#include "WaitFor.h"

#ifdef ENABLE_PLUGINS

using xoj::test::waitFor;

/// The tool "calltest.t" with these options
inline std::string toolWith(const std::string& options, const std::string& more = "") {
    return "function add() tool = xoj.tools.add{ id = 't', label = 'T', press = function() end, options = {" + options +
           "}" + more + " } end\nadd()\n" + R"LUA(
xoj.events.on("settingsChanged", function(c) report("[" .. c.origin .. "] " .. table.concat(c.names, ";")) end)
)LUA";
}

class ToolOptionsFixture: public InstalledPluginTest {
protected:
    void SetUp() override {
        if (!gtk_init_check() || gdk_display_get_default() == nullptr) {
            GTEST_SKIP() << "Requires a GTK display";
        }
    }
    void TearDown() override {
        if (!control) {
            return;
        }
        if (GtkWindow* w = fileChooser()) {
            gtk_window_destroy(w);
        }
        pump();
        forgetStored();
        InstalledPluginTest::TearDown();
    }
    void startWith(const std::string& script) {
        install(script);
        forgetStored();
        const Plugin* plugin = plugins().find("calltest");
        ASSERT_TRUE(plugin && plugin->isValid()) << (plugin ? plugin->getLoadProblem() : "");
        gtk_window_present(gtkWindow());
        chooseTool();
    }
    void forgetStored() {
        for (const char* data: {"pluginSettings", "pluginPickedFiles"}) {
            control->getSettings()->getCustomElement(data).clear();
        }
    }
    void chooseTool() {
        ASSERT_TRUE(control->getToolController().selectTool("calltest.t"));
        pump();
    }
    /// Runs the main loop for this long
    static void settle(int ms) {
        const gint64 end = g_get_monotonic_time() + ms * G_TIME_SPAN_MILLISECOND;
        waitFor([end]() { return g_get_monotonic_time() >= end; });
    }
    PluginController& plugins() const { return *control->getPluginController(); }
    std::string stored(const std::string& id) const {
        return xoj::plugin::PluginSettings(*control->getSettings(), "calltest").get(id).value_or("");
    }
    void call(const std::string& function) {
        EXPECT_TRUE(const_cast<Plugin*>(plugins().find("calltest"))->call(function));
        pump();
    }
    xoj::stylebar::StyleBar& bar() const { return *window->getStyleBar(); }
    GtkWidget* row() const {
        GtkWidget* w = bar().moreButton();
        while (w && std::string("styleBarRow") != gtk_widget_get_name(w)) {
            w = gtk_widget_get_parent(w);
        }
        return w;
    }
    /// What the bar has for the option, or nullptr. `inMenu`: its other one, in "⋯"
    GtkWidget* option(const std::string& id, bool inMenu = false) const {
        const std::string name = (inMenu ? "styleBarMenuGroup-option-" : "styleBarGroup-option-") + id;
        return findWidget(row(), [&](GtkWidget* w) { return name == gtk_widget_get_name(w); });
    }
    /// All options, from the start
    Lines options() const {
        const std::string prefix = "styleBarGroup-option-";
        Lines ids;
        findWidget(row(), [&](GtkWidget* w) {
            const std::string name = gtk_widget_get_name(w);
            if (name.starts_with(prefix) && gtk_widget_get_visible(w)) {
                ids.push_back(name.substr(prefix.size()));
            }
            return false;
        });
        return ids;
    }
    GtkPopover* popover(const std::string& id) const {
        GtkWidget* button = findWidget(option(id), [](GtkWidget* w) { return GTK_IS_MENU_BUTTON(w); });
        return button ? gtk_menu_button_get_popover(GTK_MENU_BUTTON(button)) : nullptr;
    }
    /// The texts of an option in the row, without its popover
    std::string text(const std::string& id) const {
        std::string all;
        const std::function<void(GtkWidget*)> visit = [&](GtkWidget* w) {
            if (GTK_IS_POPOVER(w)) {
                return;
            }
            if (GTK_IS_LABEL(w)) {
                all += (all.empty() ? "" : "|") + std::string(gtk_label_get_text(GTK_LABEL(w)));
            }
            for (GtkWidget* c = gtk_widget_get_first_child(w); c; c = gtk_widget_get_next_sibling(c)) {
                visit(c);
            }
        };
        visit(option(id));
        return all;
    }
    GtkPopover* open(const std::string& id) const {
        GtkPopover* p = popover(id);
        gtk_popover_popup(p);
        pump();
        EXPECT_TRUE(gtk_widget_get_visible(GTK_WIDGET(p)));
        return p;
    }
    static bool isOpen(GtkPopover* p) { return gtk_widget_get_visible(GTK_WIDGET(p)); }
    static GtkEditable* entry(GtkPopover* p) {
        return GTK_EDITABLE(findWidget(GTK_WIDGET(p), [](GtkWidget* w) { return GTK_IS_ENTRY(w); }));
    }
    bool hasFocus(GtkEditable* line) const {
        GtkWidget* focus = gtk_window_get_focus(gtkWindow());
        return focus && gtk_widget_is_ancestor(focus, GTK_WIDGET(line));
    }
    static void enter(GtkPopover* p, const std::string& text) {
        gtk_editable_set_text(entry(p), text.c_str());
        g_signal_emit_by_name(entry(p), "activate");
        pump();
    }
    static void escape(GtkPopover* p) {
        GListModel* controllers = gtk_widget_observe_controllers(GTK_WIDGET(p));
        for (guint i = 0; i < g_list_model_get_n_items(controllers); ++i) {
            auto* c = static_cast<GtkEventController*>(g_list_model_get_item(controllers, i));
            if (GTK_IS_EVENT_CONTROLLER_KEY(c) && gtk_event_controller_get_propagation_phase(c) == GTK_PHASE_CAPTURE) {
                gboolean handled = false;
                g_signal_emit_by_name(c, "key-pressed", GDK_KEY_Escape, 0, GdkModifierType(0), &handled);
                EXPECT_FALSE(handled);
            }
            g_object_unref(c);
        }
        g_object_unref(controllers);
        gtk_popover_popdown(p);
        pump();
    }
    static std::string message(GtkPopover* p) {
        GtkWidget* label = findWidget(GTK_WIDGET(p), [](GtkWidget* w) {
            return GTK_IS_LABEL(w) && gtk_widget_has_css_class(w, "error") && gtk_widget_get_visible(w);
        });
        return label ? gtk_label_get_text(GTK_LABEL(label)) : "";
    }
    static void press(GtkWidget* root, const std::string& name) {
        GtkWidget* button = findWidget(root, [&](GtkWidget* w) {
            if (!GTK_IS_BUTTON(w)) {
                return false;
            }
            const char* icon = gtk_button_get_icon_name(GTK_BUTTON(w));
            GtkWidget* child = gtk_button_get_child(GTK_BUTTON(w));
            const char* label = GTK_IS_LABEL(child) ? gtk_label_get_text(GTK_LABEL(child)) : nullptr;
            return (icon && name == icon) || (label && name == label);
        });
        ASSERT_TRUE(button) << name;
        g_signal_emit_by_name(button, "clicked");
        pump();
    }
    GtkToggleButton* toggle(const std::string& id, bool inMenu = false) const {
        return GTK_TOGGLE_BUTTON(findWidget(option(id, inMenu), [](GtkWidget* w) { return GTK_IS_TOGGLE_BUTTON(w); }));
    }
    std::string toast() const {
        const auto texts = xoj::test::toastTexts(window->getToastOverlay());
        return texts.empty() ? "" : texts.back();
    }
    bool chooserOpens(const std::string& id) {
        GtkPopover* p = open(id);
        press(GTK_WIDGET(p), "Choose…");
        EXPECT_FALSE(isOpen(p));
        return waitFor([]() { return fileChooser() != nullptr; });
    }
};

#endif
