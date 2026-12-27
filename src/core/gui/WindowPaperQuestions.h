/*
 * Xournal++
 *
 * The dialogs which ask for the picture or the PDF page behind a page
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstddef>     // for size_t
#include <functional>  // for function

#include "control/pages/PaperQuestions.h"  // for PaperQuestions

class Control;

class WindowPaperQuestions final: public PaperQuestions {
public:
    explicit WindowPaperQuestions(Control& control);

    void choosePicture(std::function<void(BackgroundImage)> callback) override;
    void choosePdfPage(std::function<void(size_t)> callback) override;

private:
    Control& control;
};
