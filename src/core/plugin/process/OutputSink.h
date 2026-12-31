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
#include <functional>   // for function
#include <memory>       // for unique_ptr
#include <optional>     // for optional
#include <string>       // for string
#include <string_view>  // for string_view
#include <utility>      // for move

/// A part of the output which is handed on
struct Piece {
    std::string text;
    bool cut = false;  ///< A line which was too long: only its beginning
};

/// Takes the bytes of one stream of a program, on the main thread
class OutputSink {
public:
    virtual ~OutputSink() = default;
    virtual void take(std::string_view bytes) = 0;
    /// No more comes: what is unfinished is finished
    virtual void end() {}
    /// Nobody wants to hear of what comes from now on. It is still read, so that the program is not held up
    virtual void discard() = 0;
    /// false: reading stops, so that the program waits, until this is true again
    virtual bool wantsMore() { return true; }
    /// The next part to hand on, of those which hand on parts
    virtual std::optional<Piece> next() { return std::nullopt; }
    /// All which was collected, of those which collect
    virtual std::optional<std::string> release() { return std::nullopt; }
    virtual bool isTruncated() const { return false; }
};

/// Keeps the first MAX bytes, and throws the rest away, so that the program is not held up
class CollectedOutput final: public OutputSink {
public:
    static constexpr size_t MAX = 4 * 1024 * 1024;

    void take(std::string_view bytes) override {
        if (discarding) {
            return;
        }
        const size_t kept = std::min(bytes.size(), MAX - data.size());
        data.append(bytes.substr(0, kept));
        truncated = truncated || kept < bytes.size();
    }
    void discard() override { discarding = true; }
    std::optional<std::string> release() override { return std::move(data); }
    bool isTruncated() const override { return truncated; }

private:
    std::string data;
    bool truncated = false;
    bool discarding = false;
};

/// Says where the output is cut into parts. It remembers what it has seen of the bytes which wait
class Cutter {
public:
    struct Cut {
        size_t taken = 0;  ///< How many of the waiting bytes are done with, from the first one on
        std::optional<Piece> piece;
    };
    virtual ~Cutter() = default;
    /// Called with what waits; `ended` if no more comes. Nothing taken and no piece: more bytes are needed
    virtual Cut cut(std::string_view waiting, bool ended) = 0;
};

/// Lines, which end with \n, \r\n or \r. What is left at the end is a line as well
class LineCutter final: public Cutter {
public:
    static constexpr size_t MAX_LINE = 4 * 1024 * 1024;
    Cut cut(std::string_view waiting, bool ended) override;

private:
    size_t scanned = 0;        ///< Of the waiting bytes, which hold no end of a line
    bool afterReturn = false;  ///< A \n which comes next belongs to the \r before it
    bool dropping = false;     ///< The rest of a line which was too long
};

/// The text as it arrives, in pieces of at most MAX_PIECE bytes which do not cut a character of UTF-8
class TextCutter final: public Cutter {
public:
    static constexpr size_t MAX_PIECE = 64 * 1024;
    Cut cut(std::string_view waiting, bool ended) override;
};

/// Keeps what waits to be handed on in parts
class CutOutput final: public OutputSink {
public:
    /// With so much waiting, reading stops
    static constexpr size_t ENOUGH = 128 * 1024;

    /// `arrived` is called when there may be a new part. It is called while reading: it must not hand on anything
    /// itself
    CutOutput(std::unique_ptr<Cutter> cutter, std::function<void()> arrived):
            cutter(std::move(cutter)), arrived(std::move(arrived)) {}

    void take(std::string_view bytes) override;
    void end() override;
    void discard() override;
    bool wantsMore() override;
    std::optional<Piece> next() override;
    /// Whether next() has one
    bool hasPiece();

private:
    /// Cuts the next part off, unless one is ready
    void prepare();

    std::unique_ptr<Cutter> cutter;
    std::function<void()> arrived;
    std::string data;
    size_t from = 0;  ///< Where what waits begins
    std::optional<Piece> ready;
    bool ended = false;
    bool discarding = false;
};
