/*
 * Xournal++
 *
 * Class to record audio and store it as MP3-file
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <functional>  // for function
#include <memory>      // for make_unique, unique_ptr
#include <vector>  // for vector

#include "filesystem.h"  // for path

template <typename T>
class AudioQueue;
class AudioInput;
class DeviceInfo;
class Settings;
class VorbisConsumer;

class AudioRecorder final {
public:
    using InputFactory = std::function<std::unique_ptr<AudioInput>(AudioQueue<float>&)>;

    /// Records from the sound device of the settings
    explicit AudioRecorder(const Settings& settings);
    AudioRecorder(const Settings& settings, const InputFactory& makeInput);
    AudioRecorder(AudioRecorder const&) = delete;
    AudioRecorder(AudioRecorder&&) = delete;
    auto operator=(AudioRecorder const&) -> AudioRecorder& = delete;
    auto operator=(AudioRecorder&&) -> AudioRecorder& = delete;
    ~AudioRecorder();

    bool start(fs::path const& file);
    void stop();
    [[nodiscard]] bool isRecording() const;
    std::vector<DeviceInfo> getInputDevices() const;

private:
    std::unique_ptr<AudioQueue<float>> audioQueue;
    std::unique_ptr<AudioInput> input;
    std::unique_ptr<VorbisConsumer> vorbisConsumer;
};
