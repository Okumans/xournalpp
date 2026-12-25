#include "AudioRecorder.h"

#include "audio/AudioQueue.h"         // for AudioQueue
#include "audio/DeviceInfo.h"         // for DeviceInfo
#include "audio/PortAudioProducer.h"  // for PortAudioProducer
#include "audio/VorbisConsumer.h"     // for VorbisConsumer

AudioRecorder::AudioRecorder(const Settings& settings):
        AudioRecorder(settings, [&settings](AudioQueue<float>& queue) {
            return std::make_unique<PortAudioProducer>(settings, queue);
        }) {}

AudioRecorder::AudioRecorder(const Settings& settings, const InputFactory& makeInput):
        audioQueue(std::make_unique<AudioQueue<float>>()),
        input(makeInput(*audioQueue)),
        vorbisConsumer(std::make_unique<VorbisConsumer>(settings, *audioQueue)) {}

AudioRecorder::~AudioRecorder() { this->stop(); }

auto AudioRecorder::start(fs::path const& file) -> bool {
    if (!this->input->startRecording()) {
        return false;
    }
    // Start the consumer for writing the data
    if (!this->vorbisConsumer->start(file)) {
        // Nobody would read what is captured, and nobody could end the capture
        stop();
        return false;
    }
    return true;
}

void AudioRecorder::stop() {
    this->input->stopRecording();
    this->vorbisConsumer->join();  // libsox must write all the data before we can continue
    this->audioQueue->reset();     // next recording requires empty queue
}

auto AudioRecorder::isRecording() const -> bool { return this->input->isRecording(); }

auto AudioRecorder::getInputDevices() const -> std::vector<DeviceInfo> { return this->input->getInputDevices(); }
