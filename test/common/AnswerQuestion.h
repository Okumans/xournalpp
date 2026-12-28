/*
 * Xournal++
 *
 * Answering a question of the program from a test
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <memory>

#include <adwaita.h>
#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "util/Util.h"
#include "util/raii/GObjectSPtr.h"

#include "WaitFor.h"

namespace xoj::test {

/**
 * Answers a question of XojMsgBox and returns after the program got the answer.
 *
 * XojMsgBox hands on the answer in an idle callback, which drawing can hold up for longer than any fixed time. The
 * callback of this function comes after that one.
 */
inline void answerQuestion(GtkWindow* question, const char* response) {
    ASSERT_NE(question, nullptr);
    const xoj::util::GObjectSPtr<GtkWindow> ref(question, xoj::util::ref);
    adw_message_dialog_response(ADW_MESSAGE_DIALOG(question), response);
    const auto handedOn = std::make_shared<bool>(false);
    Util::execInUiThread([handedOn] { *handedOn = true; });
    ASSERT_TRUE(waitFor([&] { return *handedOn; }));
}

}  // namespace xoj::test
