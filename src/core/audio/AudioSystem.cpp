#include "AudioSystem.h"

#include <exception>  // for exception
#include <utility>    // for move

namespace xoj::audio {

AudioSystem::AudioSystem(Initializer init): init(std::move(init)) {}

AudioSystem::~AudioSystem() {
    if (worker.joinable()) {
        worker.join();
    }
}

void AudioSystem::look() {
    try {
        handle = init();
    } catch (const std::exception& e) {
        error = e.what();
    } catch (...) {
        error = "unknown error";
    }
}

void AudioSystem::lookInBackground(std::function<void()> finished) {
    if (started) {
        return;
    }
    started = true;
#ifdef __linux__
    worker = std::thread([this, finished = std::move(finished)]() {
        look();
        finished();
    });
#else
    // PortAudio is ended on the main thread, and on Windows the COM library which it starts belongs to the thread
    // that initialized it
    look();
    finished();
#endif
}

bool AudioSystem::wait() {
    if (worker.joinable()) {
        worker.join();
    } else if (!started) {
        started = true;
        look();
    }
    return error.empty();
}

}  // namespace xoj::audio
