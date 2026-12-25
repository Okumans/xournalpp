/*
 * Xournal++
 *
 * A recording which cannot open its file must not leave the input running. No sound device is involved.
 *
 * @license GNU GPLv2 or later
 */

#include <memory>

#include <gtest/gtest.h>

#include "audio/AudioInput.h"
#include "audio/AudioQueue.h"
#include "audio/AudioRecorder.h"
#include "audio/DeviceInfo.h"
#include "control/settings/Settings.h"

#include "SaveTestUtils.h"

namespace {
class FakeInput final: public AudioInput {
public:
    explicit FakeInput(AudioQueue<float>& queue): queue(queue) {}

    bool startRecording() override {
        if (active) {
            return false;
        }
        queue.setAudioAttributes(44100.0, 1);
        active = true;
        return true;
    }
    void stopRecording() override {
        active = false;
        queue.signalEndOfStream();
    }
    bool isRecording() const override { return active; }
    std::vector<DeviceInfo> getInputDevices() const override { return {}; }

    AudioQueue<float>& queue;
    bool active = false;
};
}  // namespace

TEST(AudioRecorder, inputStopsWhenTheFileCannotBeOpened) {
    xoj::test::TempDir dir("xoj-audio-recorder");
    const Settings settings{dir.path / "settings.xml"};
    AudioRecorder recorder(settings, [](AudioQueue<float>& queue) { return std::make_unique<FakeInput>(queue); });

    EXPECT_FALSE(recorder.start(dir.path / "no such folder" / "a.ogg"));
    EXPECT_FALSE(recorder.isRecording());

    // And the next attempt works
    EXPECT_TRUE(recorder.start(dir.path / "a.ogg"));
    EXPECT_TRUE(recorder.isRecording());
    recorder.stop();
    EXPECT_FALSE(recorder.isRecording());
}
