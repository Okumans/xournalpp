/*
 * Xournal++
 *
 * A change in Preferences leaves the settings alone whose rows the user did not touch, also if a row cannot show them
 *
 * @license GNU GPLv2 or later
 */

#include <string>

#include <adwaita.h>
#include <gtest/gtest.h>

#include "../control/ToolFixture.h"
#include "control/settings/ButtonConfig.h"
#include "gui/dialog/SettingsDialog.h"

namespace {
GtkWidget* findRow(GtkWidget* w, const std::string& title) {
    if (ADW_IS_PREFERENCES_ROW(w)) {
        const char* t = adw_preferences_row_get_title(ADW_PREFERENCES_ROW(w));
        if (t && title == t) {
            return w;
        }
    }
    for (auto* c = gtk_widget_get_first_child(w); c; c = gtk_widget_get_next_sibling(c)) {
        if (auto* found = findRow(c, title)) {
            return found;
        }
    }
    return nullptr;
}

GtkWidget* firstSwitch(GtkWidget* w) {
    if (ADW_IS_SWITCH_ROW(w)) {
        return w;
    }
    for (auto* c = gtk_widget_get_first_child(w); c; c = gtk_widget_get_next_sibling(c)) {
        if (auto* found = firstSwitch(c)) {
            return found;
        }
    }
    return nullptr;
}

/// The tests have no audio controller, as with --disable-audio
class SettingsKeepValuesGtk: public ::testing::Test, public ToolFixture {
protected:
    void SetUp() override {
        if (!gtk_init_check() || gdk_display_get_default() == nullptr) {
            GTEST_SKIP() << "Requires a GTK display";
        }
        setUp();
    }
    void TearDown() override {
        if (control) {
            tearDown();
        }
    }

    /// Opens Preferences, changes one switch and whatever `edit` changes, and closes the window
    template <class Edit>
    void change(Edit edit) {
        auto* dialog = new SettingsDialog(&paths, control->getSettings(), control.get(), {});
        GtkWidget* window = GTK_WIDGET(dialog->getWindow());
        GtkWidget* row = firstSwitch(window);
        ASSERT_NE(row, nullptr);
        adw_switch_row_set_active(ADW_SWITCH_ROW(row), !adw_switch_row_get_active(ADW_SWITCH_ROW(row)));
        edit(window);
        gboolean handled = false;
        g_signal_emit_by_name(window, "close-request", &handled);
        delete dialog;
        pump();
    }
    void change() {
        change([](GtkWidget*) {});
    }
};

#ifdef ENABLE_AUDIO
TEST_F(SettingsKeepValuesGtk, theAudioSettingsSurviveWithoutAudio) {
    Settings* s = control->getSettings();
    s->setAudioSampleRate(96000);
    s->setAudioGain(2);
    s->setDefaultSeekTime(6);
    s->setAudioInputDevice(3);
    s->setAudioOutputDevice(4);

    change();

    EXPECT_EQ(s->getAudioSampleRate(), 96000);
    EXPECT_EQ(s->getAudioGain(), 2);
    EXPECT_EQ(s->getDefaultSeekTime(), 6U);
    EXPECT_EQ(s->getAudioInputDevice(), 3);
    EXPECT_EQ(s->getAudioOutputDevice(), 4);
}

TEST_F(SettingsKeepValuesGtk, aSampleRateWhichIsNotListedIsReplacedOnlyByAChoice) {
    Settings* s = control->getSettings();
    s->setAudioSampleRate(48000);
    change();
    EXPECT_EQ(s->getAudioSampleRate(), 48000);

    change([](GtkWidget* window) {
        GtkWidget* row = findRow(window, "Sample rate");
        ASSERT_NE(row, nullptr);
        adw_combo_row_set_selected(ADW_COMBO_ROW(row), 2);
    });
    EXPECT_EQ(s->getAudioSampleRate(), 96000);
}

TEST_F(SettingsKeepValuesGtk, aRecordingsFolderWhichIsAwayStaysSet) {
    Settings* s = control->getSettings();
    const fs::path folder = fs::path(g_get_tmp_dir()) / "unplugged-drive" / "recordings";
    s->setAudioFolder(folder);
    change();
    EXPECT_EQ(s->getAudioFolder(), folder);
}
#endif

TEST_F(SettingsKeepValuesGtk, aTouchDeviceWhichIsNotConnectedStaysSet) {
    Settings* s = control->getSettings();
    s->getButtonConfig(BUTTON_TOUCH)->device = "Unplugged Screen";
    change();
    EXPECT_EQ(s->getButtonConfig(BUTTON_TOUCH)->device, "Unplugged Screen");
}
}  // namespace
