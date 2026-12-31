/*
 * Xournal++
 *
 * What becomes of the bytes which a program writes
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <algorithm>    // for min
#include <cstddef>      // for size_t
#include <string>       // for string
#include <string_view>  // for string_view
#include <utility>      // for move

/// Takes the bytes of one stream of a program, on the main thread
class OutputSink {
public:
    virtual ~OutputSink() = default;
    virtual void take(std::string_view bytes) = 0;
};

/// Keeps the first MAX bytes, and throws the rest away, so that the program is not held up
class CollectedOutput final: public OutputSink {
public:
    static constexpr size_t MAX = 4 * 1024 * 1024;

    void take(std::string_view bytes) override {
        const size_t kept = std::min(bytes.size(), MAX - data.size());
        data.append(bytes.substr(0, kept));
        truncated = truncated || kept < bytes.size();
    }

    std::string release() { return std::move(data); }
    bool isTruncated() const { return truncated; }

private:
    std::string data;
    bool truncated = false;
};
