#include "AudioController.h"

#include <array>   // for array
#include <cstdio>  // for snprintf
#include <ctime>   // for tm, localtime, time
#include <string>  // for string, allocator
#include <utility>  // for move

#include <glib.h>  // for g_get_monotonic_time
#include <portaudiocpp/PortAudioCpp.hxx>  // for AutoSystem

#include "audio/AudioPlayer.h"                   // for AudioPlayer
#include "audio/AudioRecorder.h"                 // for AudioRecorder
#include "audio/DeviceInfo.h"                    // for DeviceInfo
#include "control/Control.h"                     // for Control
#include "control/actions/ActionDatabase.h"      // for ActionDatabase
#include "control/settings/Settings.h"           // for Settings
#include "gui/MainWindow.h"                      // for MainWindow
#include "gui/toolbarMenubar/ToolMenuHandler.h"  // for ToolMenuHandler
#include "util/XojMsgBox.h"                      // for XojMsgBox
#include "util/i18n.h"                           // for _
#include "util/safe_casts.h"                     // for as_signed

using std::string;
using std::vector;

namespace {
std::shared_ptr<void> initPortAudio() { return std::make_shared<portaudio::AutoSystem>(); }
}  // namespace

AudioController::AudioController(const Settings& settings, Control& control,
                                 std::function<void(const std::string&)> onUnavailable,
                                 xoj::audio::AudioSystem::Initializer init):
        settings(settings),
        control(control),
        onUnavailable(std::move(onUnavailable)),
        system(init ? std::move(init) : initPortAudio) {}

AudioController::~AudioController() = default;

void AudioController::lookForDevices() {
    system.lookInBackground([this, token = alive.token()]() {
        token.post([this]() {
            if (!system.wait()) {
                reportUnavailable();
            }
        });
    });
}

bool AudioController::isAvailable() {
    if (!system.wait()) {
        // Later: whoever asks may still be using this object
        alive.post([this]() { reportUnavailable(); });
        return false;
    }
    if (!audioRecorder) {
        audioRecorder = std::make_unique<AudioRecorder>(settings);
        audioPlayer = std::make_unique<AudioPlayer>(control, settings);
    }
    return true;
}

void AudioController::reportUnavailable() {
    if (std::exchange(reported, true)) {
        return;
    }
    // Destroys this object: nothing of it may be used afterwards
    auto tell = onUnavailable;
    tell(system.getError());
}


auto AudioController::startRecording() -> bool {
    if (!this->isAvailable()) {
        return false;
    }
    if (!this->isRecording()) {
        if (getAudioFolder().empty()) {
            return false;
        }

        this->timestamp = static_cast<size_t>(g_get_monotonic_time() / 1000);

        std::array<char, 50> buffer{};
        time_t secs = time(nullptr);
        tm* t = localtime(&secs);
        // This prints the date and time in ISO format.
        snprintf(buffer.data(), buffer.size(), "%04d-%02d-%02d_%02d-%02d-%02d", t->tm_year + 1900, t->tm_mon + 1,
                 t->tm_mday, t->tm_hour, t->tm_min, t->tm_sec);
        string data(buffer.data());
        data += ".ogg";

        audioFilename = data;

        g_message("Start recording");

        bool isRecording = this->audioRecorder->start(getAudioFolder() / data);

        if (!isRecording) {
            audioFilename = "";
            this->timestamp = 0;
        }

        return isRecording;
    }
    return false;
}

auto AudioController::stopRecording() -> bool {
    if (this->isRecording()) {
        audioFilename = "";
        this->timestamp = 0;

        g_message("Stop recording");

        this->audioRecorder->stop();
    }
    return true;
}

// These two are asked often, e.g. for every stroke: they never wait for the sound devices

auto AudioController::isRecording() -> bool { return this->audioRecorder && this->audioRecorder->isRecording(); }

auto AudioController::isPlaying() -> bool { return this->audioPlayer && this->audioPlayer->isPlaying(); }

auto AudioController::startPlayback(fs::path const& file, unsigned int timestamp) -> bool {
    if (!this->isAvailable()) {
        return false;
    }
    this->audioPlayer->stop();
    bool status = this->audioPlayer->start(file, timestamp);
    if (status) {
        auto* actionDB = this->control.getActionDatabase();
        actionDB->enableAction(Action::AUDIO_PAUSE_PLAYBACK, true);
        actionDB->enableAction(Action::AUDIO_STOP_PLAYBACK, true);
        actionDB->enableAction(Action::AUDIO_SEEK_FORWARDS, true);
        actionDB->enableAction(Action::AUDIO_SEEK_BACKWARDS, true);
    }
    return status;
}

// Without a player nothing was ever played, and there is nothing to pause, to seek or to stop

void AudioController::pausePlayback() {
    this->control.getActionDatabase()->setActionState(Action::AUDIO_PAUSE_PLAYBACK, true);

    if (this->audioPlayer) {
        this->audioPlayer->pause();
    }
}

void AudioController::seekForwards() {
    if (this->audioPlayer) {
        this->audioPlayer->seek(as_signed(this->settings.getDefaultSeekTime()));
    }
}

void AudioController::seekBackwards() {
    if (this->audioPlayer) {
        this->audioPlayer->seek(-1 * as_signed(this->settings.getDefaultSeekTime()));
    }
}

void AudioController::continuePlayback() {
    this->control.getActionDatabase()->setActionState(Action::AUDIO_PAUSE_PLAYBACK, false);

    if (this->audioPlayer) {
        this->audioPlayer->play();
    }
}

void AudioController::stopPlayback() {
    if (this->audioPlayer) {
        this->audioPlayer->stop();
    }
}

auto AudioController::getAudioFilename() const -> fs::path const& { return this->audioFilename; }

auto AudioController::getAudioFolder() const -> fs::path {
    auto const& af = this->settings.getAudioFolder();

    if (!fs::is_directory(af)) {
        string msg = _("Audio folder not set or invalid! Recording won't work!\nPlease set the "
                       "recording folder under \"Preferences > Audio recording\"");
        XojMsgBox::showErrorToUser(this->control.getGtkWindow(), msg);
        return fs::path{};
    }
    return af;
}

auto AudioController::getStartTime() const -> size_t { return this->timestamp; }

auto AudioController::getOutputDevices() -> vector<DeviceInfo> {
    return this->isAvailable() ? this->audioPlayer->getOutputDevices() : vector<DeviceInfo>{};
}

auto AudioController::getInputDevices() -> vector<DeviceInfo> {
    return this->isAvailable() ? this->audioRecorder->getInputDevices() : vector<DeviceInfo>{};
}
