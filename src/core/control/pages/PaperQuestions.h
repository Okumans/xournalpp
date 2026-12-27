/*
 * Xournal++
 *
 * What the user is asked for when a page gets a picture or a PDF page as its background
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstddef>     // for size_t
#include <functional>  // for function

class BackgroundImage;

/// The window shows dialogs. A test replaces it. The answers come later, or never if the user chooses nothing, and may
/// come after the one who asked is gone: he has to bind them to his AliveFlag
class PaperQuestions {
public:
    virtual ~PaperQuestions() = default;

    virtual void choosePicture(std::function<void(BackgroundImage)> callback) = 0;
    /// `callback` gets the number (0-based) of a page of the document's PDF, which has at least one
    virtual void choosePdfPage(std::function<void(size_t)> callback) = 0;
};
