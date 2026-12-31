/*
 * Xournal++
 *
 * Audio Recording / Playing controller
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include "config-features.h"  // for ENABLE_AUDIO
#ifdef ENABLE_AUDIO

#include <cstddef>     // for size_t
#include <functional>  // for function
#include <memory>      // for unique_ptr
#include <string>      // for string
#include <vector>      // for vector

#include "audio/AudioSystem.h"    // for AudioSystem
#include "util/raii/AliveFlag.h"  // for AliveFlag

#include "filesystem.h"  // for path

class AudioPlayer;
class AudioRecorder;
class Control;
class DeviceInfo;
class Settings;

class AudioController final {
public:
    // Todo convert Pointers to reference (changes to control.cpp are necessary)
    /**
     * Does not look at the sound devices yet: that takes long. It is done by lookForDevices() or at the first use.
     *
     * @param onUnavailable called once, from the main loop, if audio turns out not to work
     * @param init see xoj::audio::AudioSystem; PortAudio if empty
     */
    AudioController(const Settings& settings, Control& control,
                    std::function<void(const std::string& error)> onUnavailable,
                    xoj::audio::AudioSystem::Initializer init = {});
    ~AudioController();

    /// Looks for the sound devices in the background, if nobody has done it yet
    void lookForDevices();
    /// Waits for the look for the sound devices. @return whether audio works
    bool isAvailable();

    bool startRecording();
    bool stopRecording();
    bool isRecording();

    bool isPlaying();
    bool startPlayback(fs::path const& file, unsigned int timestamp);
    void pausePlayback();
    void continuePlayback();
    void stopPlayback();
    void seekForwards();
    void seekBackwards();

    fs::path const& getAudioFilename() const;
    fs::path getAudioFolder() const;
    size_t getStartTime() const;
    std::vector<DeviceInfo> getOutputDevices();
    std::vector<DeviceInfo> getInputDevices();

private:
    /// Tells once that audio does not work
    void reportUnavailable();

    const Settings& settings;
    Control& control;
    std::function<void(const std::string&)> onUnavailable;
    bool reported = false;

    /// Before the recorder and the player, whose streams end before the audio system does
    xoj::audio::AudioSystem system;
    /// Made by isAvailable(): they use the audio system
    std::unique_ptr<AudioRecorder> audioRecorder;
    std::unique_ptr<AudioPlayer> audioPlayer;

    fs::path audioFilename;
    size_t timestamp = 0;

    /// Last: what the worker posts finds this object gone once it is being destroyed
    xoj::util::AliveFlag alive;
};
#else
class AudioController final {};
#endif
