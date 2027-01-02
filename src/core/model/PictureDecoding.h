/*
 * Xournal++
 *
 * A picture file which is unpacked beside the main thread: a large one takes half a second and more
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <atomic>      // for atomic
#include <cstddef>     // for size_t
#include <functional>  // for function
#include <memory>      // for shared_ptr
#include <string>      // for string

#include <cairo.h>  // for cairo_surface_t

#include "util/Size.h"  // for Size

class Drawing;

/// How many pixels are held unpacked for one owner, such as a plugin
using PictureAllowance = std::atomic<size_t>;

/**
 * Who holds this wants the picture. The thread which unpacks it holds only what it works on: with nobody else left,
 * nothing is unpacked, and nothing is kept.
 */
class PictureDecoding final {
public:
    /**
     * Begins at once.
     * @param bytes of a PNG or JPEG file
     * @param size what its header says
     * @param allowance counts costOf() the picture as long as this object lives
     */
    static std::shared_ptr<PictureDecoding> start(std::shared_ptr<const std::string> bytes, xoj::util::Size<int> size,
                                                  std::shared_ptr<PictureAllowance> allowance);
    ~PictureDecoding();

    /// How much of an allowance it takes: its pixels, or for a file which is larger than these (a few pixels and a lot
    /// else) as many as would take the memory of the file
    static size_t costOf(const std::string& bytes, xoj::util::Size<int> size);

    /// In pixels: of the unpacked picture, or what the header says as long as there is none
    xoj::util::Size<int> size() const;
    /// The unpacked picture, or nullptr as long as it is not there or if it cannot be read
    cairo_surface_t* pixels() const;
    /// Whether it turned out that it cannot be read
    bool isBroken() const;
    /// Holds the thread until it is done. A picture which nobody has begun is unpacked by this one: it does not wait
    /// for those before it. @return as pixels()
    cairo_surface_t* wait() const;
    /// On the main thread, when it is done: at once if it is
    void whenDone(std::function<void(bool readable)> then);
    /// It is unpacked also if nobody holds this object then: somebody has to be told how it went
    void unpackInAnyCase();

private:
    struct State;
    PictureDecoding(std::shared_ptr<State> state, xoj::util::Size<int> size, size_t cost,
                    std::shared_ptr<PictureAllowance> allowance);

    const std::shared_ptr<State> state;  ///< Also held by the thread
    const xoj::util::Size<int> headerSize;
    const size_t cost;
    const std::shared_ptr<PictureAllowance> allowance;
};
