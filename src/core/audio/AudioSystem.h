/*
 * Xournal++
 *
 * The audio system of the computer, looked at when it is first needed
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <functional>  // for function
#include <memory>      // for shared_ptr
#include <string>      // for string
#include <thread>      // for thread

namespace xoj::audio {

/**
 * Initializing the audio system asks every sound device what it can do, which takes long. This does it once, in a
 * thread of its own on Linux, when somebody asks for it first.
 *
 * All methods are for the main thread. Until wait() has returned, only the worker touches the audio library.
 */
class AudioSystem final {
public:
    /// Initializes the audio library and returns what ends it again. Throws if audio does not work.
    using Initializer = std::function<std::shared_ptr<void>()>;

    explicit AudioSystem(Initializer init);
    /// Waits for a look which runs, then ends the audio system
    ~AudioSystem();
    AudioSystem(const AudioSystem&) = delete;
    AudioSystem& operator=(const AudioSystem&) = delete;

    /**
     * Starts the look, if it has not been started. `finished` is called when it is over, from any thread; wait() then
     * returns at once.
     */
    void lookInBackground(std::function<void()> finished);
    /// Waits for the look, after doing it if nobody has asked before. @return whether audio works
    bool wait();
    /// What the library said when it did not work; only after wait()
    const std::string& getError() const { return error; }

private:
    void look();

    Initializer init;
    bool started = false;
    std::thread worker;
    std::shared_ptr<void> handle;
    std::string error;
};

}  // namespace xoj::audio
