/*
 * Xournal++
 *
 * Holds on the objects of poppler which may be let go of at any time
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <functional>  // for function
#include <memory>      // for shared_ptr
#include <mutex>       // for mutex
#include <utility>     // for move

#include <glib-object.h>  // for g_object_unref

namespace xoj::popplerapi {

/**
 * The finalizers of poppler may touch what a render of the same PDF uses: they need its mutex, which a render has for
 * as long as it takes. So a thread of its own waits for it, and nobody who lets go of a PDF or a page of it does.
 */
void releaseLater(std::function<void()> release, std::shared_ptr<std::mutex> mutex);

/// Waits until all is released that was handed over before. A PDF file is open until then
void finishReleases();

/// Takes over a reference. To copy, compare or drop the result needs no mutex
template <class T>
std::shared_ptr<T> adoptObject(T* object, std::shared_ptr<std::mutex> mutex) {
    if (!object) {
        return nullptr;
    }
    return {object, [mutex = std::move(mutex)](T* o) { releaseLater([o] { g_object_unref(o); }, mutex); }};
}

}  // namespace xoj::popplerapi
