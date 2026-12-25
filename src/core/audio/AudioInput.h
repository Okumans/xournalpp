/*
 * Xournal++
 *
 * Where a recording comes from. An interface, so that the recorder can be tested without a sound device.
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <vector>  // for vector

class DeviceInfo;

class AudioInput {
public:
    virtual ~AudioInput() = default;

    /// Starts to fill the queue. False if nothing was started.
    virtual bool startRecording() = 0;
    /// Stops the capture and ends the stream of the queue
    virtual void stopRecording() = 0;
    virtual bool isRecording() const = 0;
    virtual std::vector<DeviceInfo> getInputDevices() const = 0;
};
