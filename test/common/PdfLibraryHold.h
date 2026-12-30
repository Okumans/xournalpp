/*
 * Xournal++
 *
 * Keeps the PDF library busy, as a render of a slow page does
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <utility>

#include <cairo.h>
#include <gtest/gtest.h>

#include "pdf/base/XojPdfPage.h"
#include "util/raii/CairoWrappers.h"

namespace xoj::test {

/**
 * Another thread renders the page and stops in the middle of it: until release(), whoever asks the library for
 * something of this document waits. It lets go by itself after a few seconds, so that a test where the UI thread waits
 * for it fails instead of hanging. Then isHeld() is false.
 */
class PdfLibraryHold {
public:
    explicit PdfLibraryHold(XojPdfPageSPtr page) {
        this->renderer = std::thread([this, page = std::move(page)] { render(*page); });
        std::unique_lock lock(this->mutex);
        this->changed.wait(lock, [this] { return this->state != State::STARTING; });
        EXPECT_EQ(this->state, State::HELD) << "the page draws nothing";
    }
    ~PdfLibraryHold() { release(); }
    PdfLibraryHold(const PdfLibraryHold&) = delete;
    PdfLibraryHold& operator=(const PdfLibraryHold&) = delete;

    bool isHeld() {
        std::lock_guard lock(this->mutex);
        return this->state == State::HELD;
    }
    void release() {
        setState(State::RELEASED);
        if (this->renderer.joinable()) {
            this->renderer.join();
        }
    }

private:
    enum class State { STARTING, HELD, RELEASED };

    void setState(State s) {
        std::lock_guard lock(this->mutex);
        this->state = s;
        this->changed.notify_all();
    }

    void stop() {
        std::unique_lock lock(this->mutex);
        if (this->state == State::STARTING) {
            this->state = State::HELD;
            this->changed.notify_all();
            this->changed.wait_for(lock, std::chrono::seconds(3), [this] { return this->state == State::RELEASED; });
            this->state = State::RELEASED;
        }
    }

    void render(const XojPdfPage& page) {
        const xoj::util::CairoSurfaceSPtr image(cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 10, 10),
                                                xoj::util::adopt);
        const xoj::util::CairoSurfaceSPtr observer(
                cairo_surface_create_observer(image.get(), CAIRO_SURFACE_OBSERVER_NORMAL), xoj::util::adopt);
        const auto drawn = [](cairo_surface_t*, cairo_surface_t*, void* self) {
            static_cast<PdfLibraryHold*>(self)->stop();
        };
        for (auto* add: {cairo_surface_observer_add_paint_callback, cairo_surface_observer_add_mask_callback,
                         cairo_surface_observer_add_fill_callback, cairo_surface_observer_add_stroke_callback,
                         cairo_surface_observer_add_glyphs_callback}) {
            add(observer.get(), drawn, this);
        }
        const xoj::util::CairoSPtr cr(cairo_create(observer.get()), xoj::util::adopt);
        page.render(cr.get());
        setState(State::RELEASED);
    }

    std::mutex mutex;
    std::condition_variable changed;
    State state = State::STARTING;
    std::thread renderer;
};

}  // namespace xoj::test
