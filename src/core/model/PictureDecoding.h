/*
 * Xournal++
 *
 * A picture file which is unpacked beside the main thread: a large one takes half a second and more
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <condition_variable>  // for condition_variable
#include <functional>          // for function
#include <memory>              // for shared_ptr
#include <mutex>               // for mutex
#include <string>              // for string
#include <vector>              // for vector

#include <cairo.h>  // for cairo_surface_t

#include "util/Size.h"  // for Size

class Drawing;

class PictureDecoding final {
public:
    /**
     * Begins at once.
     * @param bytes of a PNG or JPEG file
     * @param size what its header says
     */
    static std::shared_ptr<PictureDecoding> start(std::shared_ptr<const std::string> bytes, xoj::util::Size<int> size);

    /// In pixels: of the unpacked picture, or what the header says as long as there is none
    xoj::util::Size<int> size() const;
    /// The unpacked picture, or nullptr as long as it is not there or if it cannot be read
    cairo_surface_t* pixels() const;
    /// Whether it turned out that it cannot be read
    bool isBroken() const;
    /// Holds the thread until it is done. @return as pixels()
    cairo_surface_t* wait() const;
    /// On the main thread, when it is done: at once if it is
    void whenDone(std::function<void()> then);

private:
    PictureDecoding(std::shared_ptr<const std::string> bytes, xoj::util::Size<int> size);
    void decode();  ///< On a thread of its own
    void tell();    ///< On the main thread

    const std::shared_ptr<const std::string> bytes;
    const xoj::util::Size<int> headerSize;

    mutable std::mutex mutex;
    mutable std::condition_variable finished;
    bool done = false;
    std::shared_ptr<const Drawing> unpacked;  ///< Keeps the picture unpacked, also for drawings of the same bytes
    std::vector<std::function<void()>> waiting;
};
