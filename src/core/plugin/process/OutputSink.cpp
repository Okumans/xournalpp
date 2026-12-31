#include "OutputSink.h"

namespace {
/// How many of the bytes end with a whole character, if they are UTF-8 at all
size_t wholeCharacters(std::string_view text) {
    for (size_t back = 1; back <= 3 && back <= text.size(); ++back) {
        const auto byte = static_cast<unsigned char>(text[text.size() - back]);
        if ((byte & 0xC0) == 0x80) {
            continue;  // Not the first byte of a character
        }
        const size_t length = byte >= 0xF0 && byte <= 0xF4 ? 4 :
                              byte >= 0xE0 && byte < 0xF0  ? 3 :
                              byte >= 0xC2 && byte < 0xE0  ? 2 :
                                                             1;
        return length > back ? text.size() - back : text.size();
    }
    return text.size();
}
}  // namespace

Cutter::Cut LineCutter::cut(std::string_view waiting, bool ended) {
    if (waiting.empty()) {
        return {};
    }
    if (afterReturn) {
        afterReturn = false;
        if (waiting.front() == '\n') {
            return {1, std::nullopt};
        }
    }
    while (scanned < waiting.size() && waiting[scanned] != '\n' && waiting[scanned] != '\r') {
        ++scanned;
    }
    const bool found = scanned < waiting.size();
    const size_t length = scanned;
    if (dropping) {
        dropping = !found;
        afterReturn = found && waiting[length] == '\r';
        scanned = 0;
        return {found ? length + 1 : length, std::nullopt};
    }
    if (length > MAX_LINE) {
        dropping = true;
        scanned = 0;
        // Without the character which the limit would cut in two: it goes with the rest
        const size_t whole = wholeCharacters(waiting.substr(0, MAX_LINE));
        return {MAX_LINE, Piece{std::string(waiting.substr(0, whole)), true}};
    }
    if (!found && !ended) {
        return {};
    }
    afterReturn = found && waiting[length] == '\r';
    scanned = 0;
    return {found ? length + 1 : length, Piece{std::string(waiting.substr(0, length)), false}};
}

Cutter::Cut TextCutter::cut(std::string_view waiting, bool ended) {
    std::string_view piece = waiting.substr(0, MAX_PIECE);
    if (!ended || piece.size() < waiting.size()) {
        piece = piece.substr(0, wholeCharacters(piece));
    }
    if (piece.empty()) {
        return {};
    }
    return {piece.size(), Piece{std::string(piece), false}};
}

void CutOutput::take(std::string_view bytes) {
    if (discarding) {
        return;
    }
    if (from > ENOUGH / 2 || from == data.size()) {
        data.erase(0, from);
        from = 0;
    }
    data.append(bytes);
    arrived();
}

void CutOutput::end() {
    if (!ended) {
        ended = true;
        arrived();
    }
}

void CutOutput::discard() {
    discarding = true;
    ready.reset();
    data = {};
    from = 0;
}

void CutOutput::prepare() {
    while (!ready) {
        Cutter::Cut cut = cutter->cut(std::string_view(data).substr(from), ended);
        from += cut.taken;
        ready = std::move(cut.piece);
        if (!ready && cut.taken == 0) {
            return;
        }
    }
}

bool CutOutput::wantsMore() {
    if (data.size() - from < ENOUGH) {
        return true;
    }
    prepare();  // A long line: it needs more until it has its end
    return !ready;
}

bool CutOutput::hasPiece() {
    prepare();
    return ready.has_value();
}

std::optional<Piece> CutOutput::next() {
    prepare();
    std::optional<Piece> piece = std::move(ready);
    ready.reset();
    return piece;
}
