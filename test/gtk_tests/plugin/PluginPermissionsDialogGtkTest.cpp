/*
 * Xournal++
 *
 * GTK integration tests for the plugin permission question dialog, saved answers, permission escalation on startup and
 * reload, first start with plugins already on, unknown permission warnings, and narrow (360 px) layout.
 *
 * @license GNU GPLv2 or later
 */

#include <algorithm>
#include <fstream>
#include <string>
#include <vector>

#include <adwaita.h>
#include <config-features.h>
#include <gtest/gtest.h>

#include "control/Control.h"
#include "control/settings/Settings.h"
#include "plugin/Plugin.h"
#include "plugin/PluginController.h"
#include "util/PathUtil.h"

#include "InstalledPluginFixture.h"
#include "PluginManagerDriver.h"
#include "ToastTexts.h"
#include "WaitFor.h"

#ifdef ENABLE_PLUGINS

namespace {

using xoj::test::toastTexts;
using xoj::test::waitFor;

std::string collectAllText(GtkWidget* root) {
    std::string out;
    if (!root || !gtk_widget_get_visible(root)) {
        return out;
    }
    if (GTK_IS_LABEL(root)) {
        if (const char* t = gtk_label_get_text(GTK_LABEL(root)); t && *t) {
            out += t;
            out += '\n';
        }
    }
    if (ADW_IS_PREFERENCES_ROW(root)) {
        if (const char* t = adw_preferences_row_get_title(ADW_PREFERENCES_ROW(root)); t && *t) {
            out += t;
            out += '\n';
        }
    }
    for (GtkWidget* c = gtk_widget_get_first_child(root); c; c = gtk_widget_get_next_sibling(c)) {
        out += collectAllText(c);
    }
    return out;
}

std::string dialogAllText(AdwMessageDialog* dlg) {
    std::string out;
    if (const char* h = adw_message_dialog_get_heading(dlg); h && *h) {
        out += h;
        out += '\n';
    }
    if (const char* b = adw_message_dialog_get_body(dlg); b && *b) {
        out += b;
        out += '\n';
    }
    if (GtkWidget* extra = adw_message_dialog_get_extra_child(dlg)) {
        out += collectAllText(extra);
    }
    return out;
}

class PluginPermissionsDialogTest: public InstalledPluginTest {
protected:
    PluginController& plugins() const { return *control->getPluginController(); }

    fs::path userPluginDir(const std::string& name) const { return Util::getConfigSubfolder("plugins") / name; }

    void addUserPlugin(const std::string& name, const std::string& script, const std::string& permsIni,
                       bool defaultEnabled = false, const std::string& description = "") {
        const fs::path folder = userPluginDir(name);
        fs::create_directories(folder);
        files.push_back(folder);
        std::ofstream ini(folder / "plugin.ini");
        ini << "[about]\n";
        if (!description.empty()) {
            ini << "description=" << description << "\n";
        }
        ini << "\n[default]\nenabled=" << (defaultEnabled ? "true" : "false") << "\n\n[plugin]\nmainfile=main.lua\n";
        if (!permsIni.empty()) {
            ini << permsIni << "\n";
        }
        std::ofstream(folder / "main.lua") << script;
    }

    void writePluginIni(const fs::path& folder, const std::string& permsIni, bool defaultEnabled = true) {
        std::ofstream ini(folder / "plugin.ini");
        ini << "[default]\nenabled=" << (defaultEnabled ? "true" : "false") << "\n\n[plugin]\nmainfile=main.lua\n";
        if (!permsIni.empty()) {
            ini << permsIni << "\n";
        }
    }

    AdwMessageDialog* singleQuestionDialog() const {
        auto dialogs = messageDialogs();
        EXPECT_EQ(dialogs.size(), 1U);
        return dialogs.empty() ? nullptr : ADW_MESSAGE_DIALOG(dialogs.front());
    }
};

TEST_F(PluginPermissionsDialogTest, cancelEscapeAndDefaultCancelKeepPluginOff) {
    addUserPlugin("TwoPerms", "function initUi() xoj.commands.add{id='c', label='C', run=function() end} end",
                  "permissions=files,processes", false, "Uses files and programs");
    start();

    auto manager = PluginManagerDriver(control.get());
    EXPECT_FALSE(manager.isOn("TwoPerms"));

    // 1. Toggle ON -> question dialog opens; verify plain-English lines, default=cancel, close=cancel, no red button
    manager.setOn("TwoPerms", true);
    AdwMessageDialog* dlg = singleQuestionDialog();
    ASSERT_TRUE(dlg);

    const std::string text = dialogAllText(dlg);
    EXPECT_NE(text.find("TwoPerms"), std::string::npos) << text;
    EXPECT_NE(text.find("Read and write your files"), std::string::npos) << text;
    EXPECT_NE(text.find("Run other programs"), std::string::npos) << text;
    EXPECT_EQ(text.find("Change the document by itself"), std::string::npos) << text;

    // Default response and close (Escape) response are both Cancel; Switch on is not destructive (no red button)
    EXPECT_STREQ(adw_message_dialog_get_default_response(dlg), "cancel");
    EXPECT_STREQ(adw_message_dialog_get_close_response(dlg), "cancel");
    EXPECT_NE(adw_message_dialog_get_response_appearance(dlg, "enable"), ADW_RESPONSE_DESTRUCTIVE);
    EXPECT_NE(adw_message_dialog_get_response_appearance(dlg, "cancel"), ADW_RESPONSE_DESTRUCTIVE);

    // The keyboard is on Cancel, not on one of the lines
    GtkWidget* focus = gtk_window_get_focus(GTK_WINDOW(dlg));
    ASSERT_TRUE(focus && GTK_IS_BUTTON(focus));
    EXPECT_STREQ(gtk_button_get_label(GTK_BUTTON(focus)), "Cancel");

    // Click Cancel -> stays off and not started
    adw_message_dialog_response(dlg, "cancel");
    pump();
    EXPECT_FALSE(manager.isOn("TwoPerms"));
    EXPECT_FALSE(plugins().isOn("TwoPerms"));
    EXPECT_FALSE(plugins().find("TwoPerms")->isStarted());

    // 2. Toggle ON again -> close via Escape (close response) -> stays off
    manager.setOn("TwoPerms", true);
    dlg = singleQuestionDialog();
    ASSERT_TRUE(dlg);
    gtk_window_close(GTK_WINDOW(dlg));
    pump();
    EXPECT_FALSE(manager.isOn("TwoPerms"));
    EXPECT_FALSE(plugins().isOn("TwoPerms"));
    EXPECT_FALSE(plugins().find("TwoPerms")->isStarted());

    // 3. Toggle ON again -> click "Switch on" -> turns on, starts, stores allowed permissions
    manager.setOn("TwoPerms", true);
    dlg = singleQuestionDialog();
    ASSERT_TRUE(dlg);
    adw_message_dialog_response(dlg, "enable");
    pump();
    EXPECT_TRUE(manager.isOn("TwoPerms"));
    EXPECT_TRUE(plugins().isOn("TwoPerms"));
    EXPECT_TRUE(plugins().find("TwoPerms")->isStarted());

    // Turning off and back on with same permissions asks nothing
    manager.setOn("TwoPerms", false);
    manager.setOn("TwoPerms", true);
    EXPECT_TRUE(messageDialogs().empty());
    EXPECT_TRUE(plugins().isOn("TwoPerms"));
}

TEST_F(PluginPermissionsDialogTest, missingListSaysSoHonestly) {
    addUserPlugin("LegacyPlug", "function initUi() end", "", false);
    start();

    auto manager = PluginManagerDriver(control.get());
    manager.setOn("LegacyPlug", true);
    AdwMessageDialog* dlg = singleQuestionDialog();
    ASSERT_TRUE(dlg);
    const std::string text = dialogAllText(dlg);
    EXPECT_NE(text.find("LegacyPlug"), std::string::npos) << text;
    EXPECT_NE(text.find("This plugin does not say what it needs. It can do everything you can do."), std::string::npos)
            << text;
    adw_message_dialog_response(dlg, "cancel");
    pump();
    EXPECT_FALSE(plugins().isOn("LegacyPlug"));
}

TEST_F(PluginPermissionsDialogTest, firstStartWithPluginsAlreadyOnRunsWithoutQuestionAndRecordsAllowed) {
    addUserPlugin("AlreadyOn", "function initUi() xoj.commands.add{id='ok', label='OK', run=function() end} end",
                  "permissions=files", true);
    start();
    // Ran without any question dialog
    EXPECT_TRUE(messageDialogs().empty());
    EXPECT_TRUE(plugins().isOn("AlreadyOn"));
    EXPECT_TRUE(plugins().find("AlreadyOn")->isStarted());
    EXPECT_TRUE(control->getCommands().find("AlreadyOn.ok") != nullptr);

    // Permissions were stored as allowed: save and restart with MORE permissions -> blocked!
    control->getSettings()->save();
    control->getSettings()->flush();
    std::string storedPerms;
    EXPECT_TRUE(control->getSettings()
                        ->getCustomElement("plugins")
                        .child("permissions")
                        .getString("AlreadyOn", storedPerms));
    EXPECT_EQ(storedPerms, "files");

    // Now simulate file changing to ask for more permissions before next start
    writePluginIni(userPluginDir("AlreadyOn"), "permissions=files,processes", true);
    ToolFixture::tearDown();
    start([](Settings& s) {
        s.getCustomElement("plugins").child("on").setBool("AlreadyOn", true);
        s.getCustomElement("plugins").child("permissions").setString("AlreadyOn", "files");
        s.customSettingsChanged(SettingsGroup::None);
    });
    pump();

    EXPECT_FALSE(plugins().isOn("AlreadyOn"));
    EXPECT_FALSE(plugins().find("AlreadyOn")->isStarted());
    EXPECT_EQ(control->getCommands().find("AlreadyOn.ok"), nullptr);

    // One short toast explaining why
    const auto toasts = toastTexts(window->getToastOverlay());
    ASSERT_EQ(toasts.size(), 1U);
    EXPECT_NE(toasts.front().find("AlreadyOn"), std::string::npos) << toasts.front();

    // Manager explains why and switching on asks again with the new permissions
    auto manager = PluginManagerDriver(control.get());
    EXPECT_FALSE(manager.isOn("AlreadyOn"));
    const std::string sub = adw_expander_row_get_subtitle(ADW_EXPANDER_ROW(manager.row("AlreadyOn")));
    EXPECT_FALSE(sub.empty());
    EXPECT_NE(sub.find("permission"), std::string::npos) << sub;

    manager.setOn("AlreadyOn", true);
    AdwMessageDialog* dlg = singleQuestionDialog();
    ASSERT_TRUE(dlg);
    const std::string text = dialogAllText(dlg);
    EXPECT_NE(text.find("Run other programs"), std::string::npos) << text;
    adw_message_dialog_response(dlg, "enable");
    pump();
    EXPECT_TRUE(plugins().isOn("AlreadyOn"));
    EXPECT_TRUE(plugins().find("AlreadyOn")->isStarted());
}

TEST_F(PluginPermissionsDialogTest, emptyPermissionsEscalatingToFilesIsBlockedOnRestart) {
    addUserPlugin("Minimal", "function initUi() end", "permissions=", true);
    start();
    ASSERT_TRUE(plugins().isOn("Minimal"));
    std::string storedPerms = "unset";
    ASSERT_TRUE(
            control->getSettings()->getCustomElement("plugins").child("permissions").getString("Minimal", storedPerms));
    EXPECT_EQ(storedPerms, "");

    writePluginIni(userPluginDir("Minimal"), "permissions=files", true);
    ToolFixture::tearDown();
    start([](Settings& s) {
        s.getCustomElement("plugins").child("on").setBool("Minimal", true);
        s.getCustomElement("plugins").child("permissions").setString("Minimal", "");
        s.customSettingsChanged(SettingsGroup::None);
    });
    pump();
    EXPECT_FALSE(plugins().isOn("Minimal"));
    EXPECT_FALSE(plugins().find("Minimal")->isStarted());
    const auto toasts = toastTexts(window->getToastOverlay());
    ASSERT_EQ(toasts.size(), 1U);
    EXPECT_NE(toasts.front().find("Minimal"), std::string::npos) << toasts.front();
}

TEST_F(PluginPermissionsDialogTest, multipleEscalatingPluginsOnStartupProduceOneShortToast) {
    addUserPlugin("EscOne", "function initUi() end", "permissions=files,processes", true);
    addUserPlugin("EscTwo", "function initUi() end", "permissions=files,edit", true);
    start([](Settings& s) {
        s.getCustomElement("plugins").child("on").setBool("EscOne", true);
        s.getCustomElement("plugins").child("on").setBool("EscTwo", true);
        s.getCustomElement("plugins").child("permissions").setString("EscOne", "files");
        s.getCustomElement("plugins").child("permissions").setString("EscTwo", "files");
        s.customSettingsChanged(SettingsGroup::None);
    });
    pump();

    EXPECT_FALSE(plugins().isOn("EscOne"));
    EXPECT_FALSE(plugins().isOn("EscTwo"));
    EXPECT_FALSE(plugins().find("EscOne")->isStarted());
    EXPECT_FALSE(plugins().find("EscTwo")->isStarted());
    const auto toasts = toastTexts(window->getToastOverlay());
    ASSERT_EQ(toasts.size(), 1U);
    EXPECT_NE(toasts.front().find("2"), std::string::npos) << toasts.front();
}

TEST_F(PluginPermissionsDialogTest, reloadAndSelfReloadObeyEscalationAndFewerPermissionsRules) {
    addUserPlugin("Reloader", R"LUA(
        function initUi()
            xoj.commands.add{ id = "self", label = "Self", run = function() xoj.plugin.reload() end }
        end
    )LUA",
                  "permissions=files,processes", true);
    start();
    ASSERT_TRUE(plugins().isOn("Reloader"));

    // 1. Fewer permissions on reload: no question, stays on
    writePluginIni(userPluginDir("Reloader"), "permissions=files", true);
    plugins().reload("Reloader");
    pump();
    EXPECT_TRUE(messageDialogs().empty());
    EXPECT_TRUE(plugins().isOn("Reloader"));
    EXPECT_TRUE(plugins().find("Reloader")->isStarted());

    // 2. More permissions on xoj.plugin.reload(): NOT started, switched off, toast + manager explain
    writePluginIni(userPluginDir("Reloader"), "permissions=files,edit", true);
    ASSERT_TRUE(control->getCommands().run("Reloader.self"));
    pump();
    ASSERT_TRUE(waitFor([&] { return !plugins().isOn("Reloader"); }));
    pump();
    EXPECT_FALSE(plugins().find("Reloader")->isStarted());
    const auto toasts = toastTexts(window->getToastOverlay());
    ASSERT_FALSE(toasts.empty());
    EXPECT_NE(toasts.back().find("Reloader"), std::string::npos) << toasts.back();
}

TEST_F(PluginPermissionsDialogTest, shippedPluginsAskNothingAndUnknownPermissionsWarnInManager) {
    char* tmp = g_dir_make_tmp("xoj-shipped-perms-XXXXXX", nullptr);
    const fs::path root = tmp;
    g_free(tmp);
    files.push_back(root);
    fs::create_directories(root / "ui");
    paths.addSearchDirectory(root / "ui");

    const fs::path shippedDir = fs::weakly_canonical(root) / "plugins" / "ShippedOne";
    fs::create_directories(shippedDir);
    std::ofstream(shippedDir / "plugin.ini")
            << "[default]\nenabled=false\n\n[plugin]\nmainfile=main.lua\npermissions=files,processes\n";
    std::ofstream(shippedDir / "main.lua") << "function initUi() end";

    addUserPlugin("WithUnknown", "function initUi() end", "permissions=files,teleport", true, "Has unknown perm");
    start();

    auto manager = PluginManagerDriver(control.get());
    // Shipped plugin asks nothing when switched on
    manager.setOn("ShippedOne", true);
    EXPECT_TRUE(messageDialogs().empty());
    EXPECT_TRUE(plugins().isOn("ShippedOne"));
    EXPECT_TRUE(plugins().find("ShippedOne")->isStarted());

    // Unknown permission shows warning in manager, plugin still loaded with known permission
    EXPECT_TRUE(plugins().find("WithUnknown")->isStarted());
    EXPECT_TRUE(plugins().find("WithUnknown")->hasPermission(xoj::plugin::Permission::FILES));
    GtkWidget* row = manager.row("WithUnknown");
    ASSERT_TRUE(row);
    GtkWidget* warnIcon = findWidget(row, [](GtkWidget* w) {
        return GTK_IS_IMAGE(w) &&
               g_strcmp0(gtk_buildable_get_buildable_id(GTK_BUILDABLE(w)), "imgPermissionWarning") == 0;
    });
    ASSERT_TRUE(warnIcon);
    EXPECT_TRUE(gtk_widget_get_visible(warnIcon));
}

TEST_F(PluginPermissionsDialogTest, managerAndQuestionDialogFit360PxWidth) {
    addUserPlugin("LongerPluginName", "function initUi() end", "permissions=files,processes,edit", false,
                  "A fairly long description that should wrap or ellipsize cleanly on a 360 pixel screen");
    start();

    auto manager = PluginManagerDriver(control.get());
    int minManagerW = 0;
    gtk_widget_measure(GTK_WIDGET(manager.getWindow()), GTK_ORIENTATION_HORIZONTAL, -1, &minManagerW, nullptr, nullptr,
                       nullptr);
    EXPECT_LE(minManagerW, 360);

    manager.setOn("LongerPluginName", true);
    AdwMessageDialog* dlg = singleQuestionDialog();
    ASSERT_TRUE(dlg);
    int minDlgW = 0;
    gtk_widget_measure(GTK_WIDGET(dlg), GTK_ORIENTATION_HORIZONTAL, -1, &minDlgW, nullptr, nullptr, nullptr);
    EXPECT_LE(minDlgW, 360);

    adw_message_dialog_response(dlg, "cancel");
    pump();
}

TEST_F(PluginPermissionsDialogTest, newlyCopiedDefaultEnabledPluginAfterFirstStartWaitsForApproval) {
    // First start of this version: PreExisting is already on and must continue working without a question
    addUserPlugin("PreExisting", "function initUi() xoj.commands.add{id='pre', label='Pre', run=function() end} end",
                  "permissions=files", true);
    start();
    ASSERT_TRUE(messageDialogs().empty());
    ASSERT_TRUE(plugins().isOn("PreExisting"));
    ASSERT_TRUE(plugins().find("PreExisting")->isStarted());

    // Persist the settings written by the first start so the second start reloads them verbatim
    control->getSettings()->save();
    control->getSettings()->flush();
    const fs::path settingsFile = Util::getConfigFile("settings.xml");
    const fs::path backupSettings = userPluginDir("settings-backup.xml");
    fs::copy_file(settingsFile, backupSettings, fs::copy_options::overwrite_existing);
    files.push_back(backupSettings);

    // Tear down and copy new plugins with [default] enabled=true into the user's plugins folder
    ToolFixture::tearDown();
    addUserPlugin("NewlyCopied", "function initUi() xoj.commands.add{id='new', label='New', run=function() end} end",
                  "permissions=files,edit", true);
    addUserPlugin("NewlyCopiedUnlisted",
                  "function initUi() xoj.commands.add{id='unlisted', label='Unlisted', run=function() end} end", "",
                  true);
    addUserPlugin("NewlyCopiedEmpty",
                  "function initUi() xoj.commands.add{id='empty', label='Empty', run=function() end} end",
                  "permissions=", true);

    start([&](Settings& s) {
        fs::copy_file(backupSettings, settingsFile, fs::copy_options::overwrite_existing);
        ASSERT_TRUE(s.load());
    });
    pump();

    // Pre-existing plugin and empty-permissions plugin run without asking
    EXPECT_TRUE(plugins().isOn("PreExisting"));
    EXPECT_TRUE(plugins().find("PreExisting")->isStarted());
    EXPECT_TRUE(control->getCommands().find("PreExisting.pre") != nullptr);

    EXPECT_TRUE(plugins().isOn("NewlyCopiedEmpty"));
    EXPECT_TRUE(plugins().find("NewlyCopiedEmpty")->isStarted());
    EXPECT_TRUE(control->getCommands().find("NewlyCopiedEmpty.empty") != nullptr);

    // Newly copied plugins that ask for permissions must NOT start without approval
    EXPECT_FALSE(plugins().isOn("NewlyCopied"));
    EXPECT_FALSE(plugins().find("NewlyCopied")->isStarted());
    EXPECT_EQ(control->getCommands().find("NewlyCopied.new"), nullptr);
    EXPECT_FALSE(plugins().getPermissionProblem("NewlyCopied").empty());

    EXPECT_FALSE(plugins().isOn("NewlyCopiedUnlisted"));
    EXPECT_FALSE(plugins().find("NewlyCopiedUnlisted")->isStarted());
    EXPECT_EQ(control->getCommands().find("NewlyCopiedUnlisted.unlisted"), nullptr);
    EXPECT_FALSE(plugins().getPermissionProblem("NewlyCopiedUnlisted").empty());

    // One short toast notifies the user
    const auto toasts = toastTexts(window->getToastOverlay());
    ASSERT_EQ(toasts.size(), 1U);
    EXPECT_NE(toasts.front().find("2"), std::string::npos) << toasts.front();

    // Manager shows the waiting-for-approval state and switching on opens the question dialog
    auto manager = PluginManagerDriver(control.get());
    EXPECT_FALSE(manager.isOn("NewlyCopied"));
    const std::string sub = adw_expander_row_get_subtitle(ADW_EXPANDER_ROW(manager.row("NewlyCopied")));
    EXPECT_NE(sub.find("approval"), std::string::npos) << sub;

    manager.setOn("NewlyCopied", true);
    AdwMessageDialog* dlg = singleQuestionDialog();
    ASSERT_TRUE(dlg);
    const std::string text = dialogAllText(dlg);
    EXPECT_NE(text.find("Read and write your files"), std::string::npos) << text;
    EXPECT_NE(text.find("Change the document by itself"), std::string::npos) << text;
    adw_message_dialog_response(dlg, "enable");
    pump();
    EXPECT_TRUE(plugins().isOn("NewlyCopied"));
    EXPECT_TRUE(plugins().find("NewlyCopied")->isStarted());
    EXPECT_TRUE(plugins().getPermissionProblem("NewlyCopied").empty());
    EXPECT_TRUE(control->getCommands().find("NewlyCopied.new") != nullptr);
}

TEST_F(PluginPermissionsDialogTest, directSetOnWithoutStoredApprovalRefusesToStart) {
    addUserPlugin("Unapproved", "function initUi() xoj.commands.add{id='u', label='U', run=function() end} end",
                  "permissions=files", false);
    addUserPlugin("UnapprovedEmpty", "function initUi() xoj.commands.add{id='e', label='E', run=function() end} end",
                  "permissions=", false);
    start();

    ASSERT_FALSE(plugins().isOn("Unapproved"));
    ASSERT_FALSE(plugins().isOn("UnapprovedEmpty"));

    // Bypassing the dialog via setOn must NOT start a user plugin with unapproved permissions
    plugins().setOn("Unapproved", true);
    pump();
    EXPECT_FALSE(plugins().isOn("Unapproved"));
    EXPECT_FALSE(plugins().find("Unapproved")->isStarted());
    EXPECT_EQ(control->getCommands().find("Unapproved.u"), nullptr);
    EXPECT_FALSE(plugins().getPermissionProblem("Unapproved").empty());
    const auto toasts = toastTexts(window->getToastOverlay());
    ASSERT_EQ(toasts.size(), 1U);
    EXPECT_NE(toasts.front().find("Unapproved"), std::string::npos) << toasts.front();

    // A plugin asking for no permissions needs no approval
    plugins().setOn("UnapprovedEmpty", true);
    pump();
    EXPECT_TRUE(plugins().isOn("UnapprovedEmpty"));
    EXPECT_TRUE(plugins().find("UnapprovedEmpty")->isStarted());

    // Explicit approval starts the plugin
    plugins().approveAndSetOn("Unapproved", xoj::plugin::PermissionSet::parse("files"));
    pump();
    EXPECT_TRUE(plugins().isOn("Unapproved"));
    EXPECT_TRUE(plugins().find("Unapproved")->isStarted());
    EXPECT_TRUE(plugins().getPermissionProblem("Unapproved").empty());
}

}  // namespace

#endif
