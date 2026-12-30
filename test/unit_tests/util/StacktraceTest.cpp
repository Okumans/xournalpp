/*
 * Xournal++
 *
 * @license GNU GPLv2 or later
 */

#include "config-features.h"

// Not on Linux: the names come from the exported symbols there, which the test program does not have. Not on Windows
// for ARM: cpptrace finds no calls there, so the trace is empty.
#if defined(ENABLE_CPPTRACE) && defined(_WIN32) && defined(__x86_64__)

#include <sstream>

#include <gtest/gtest.h>

#include "util/Stacktrace.h"

namespace {
[[gnu::noinline]] std::string traceOfANamedFunction() {
    std::ostringstream out;
    Stacktrace::printStacktrace(out);
    return out.str();
}
}  // namespace

/// A program for Windows can export 65535 symbols at most, and Xournal++ has more: the names must not need that
TEST(Stacktrace, namesComeFromTheDebugInformationOnWindows) {
    const std::string trace = traceOfANamedFunction();
    EXPECT_NE(trace.find("traceOfANamedFunction"), std::string::npos) << trace;
}

#endif
