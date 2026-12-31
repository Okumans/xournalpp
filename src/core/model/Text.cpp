#include "Text.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <functional>
#include <iterator>  // for next
#include <limits>
#include <memory>
#include <optional>
#include <ranges>
#include <string_view>
#include <utility>  // for move

#include <glib.h>  // for g_warning
#include <pango/pangocairo.h>

#include "model/AudioContent.h"  // for AudioContent
#include "model/Element.h"        // for ELEMENT_TEXT, Eleme...
#include "model/Font.h"           // for XojFont
#include "model/TextHighlightAttribute.h"  // for newHighlightAttribute
#include "model/TextLinkAttribute.h"       // for newLinkAttribute
#include "pdf/base/XojPdfPage.h"  // for XojPdfRectangle
#include "util/Length.h"          // for isUsableLength
#include "util/Range.h"           // for Range
#include "util/Rectangle.h"       // for Rectangle
#include "util/ShippedFonts.h"    // for fontMap
#include "util/Stacktrace.h"      // for Stacktrace
#include "util/StringUtils.h"
#include "util/matrix/RectangleMultiply.h"
#include "util/raii/GObjectSPtr.h"
#include "util/safe_casts.h"                      // for round_cast
#include "util/serializing/ObjectInputStream.h"   // for ObjectInputStream
#include "util/serializing/ObjectOutputStream.h"  // for ObjectOutputStream

using xoj::util::Rectangle;

namespace {

auto isValidFont(const XojFont& font) -> bool {
    return !font.getName().empty() && xoj::util::isUsableLength(font.getSize());
}

auto isUtf8Boundary(std::string_view text, size_t offset) -> bool {
    return offset == 0 || offset == text.size() || (static_cast<unsigned char>(text[offset]) & 0xc0U) != 0x80U;
}

auto parseSizeT(std::string_view text, size_t& value) -> bool {
    if (text.empty()) {
        return false;
    }

    const char* first = text.data();
    const char* last = first + text.size();
    auto [end, error] = std::from_chars(first, last, value);
    return error == std::errc{} && end == last;
}

/// The first characters of the records of a highlight and of linked words
constexpr char HIGHLIGHT_RECORD = 'h';
constexpr char LINK_RECORD = 'l';

/// A record of one property for a range: a letter and <start>-<end>:<value>
struct RangeRecord {
    size_t start = 0;
    size_t end = 0;
    std::string_view value;
};

/// Parses the record after its letter
auto parseRangeRecord(std::string_view record) -> std::optional<RangeRecord> {
    const size_t dash = record.find('-');
    const size_t colon = record.find(':');
    if (dash == std::string_view::npos || colon == std::string_view::npos || dash > colon) {
        return std::nullopt;
    }
    RangeRecord result;
    if (!parseSizeT(record.substr(0, dash), result.start) ||
        !parseSizeT(record.substr(dash + 1, colon - dash - 1), result.end)) {
        return std::nullopt;
    }
    result.value = record.substr(colon + 1);
    return result;
}

auto parseHighlight(std::string_view value) -> std::optional<Color> {
    size_t argb = 0;
    if (!parseSizeT(value, argb) || argb > std::numeric_limits<uint32_t>::max()) {
        return std::nullopt;
    }
    const Color color(static_cast<uint32_t>(argb));
    return color.alpha != 0 ? std::optional(color) : std::nullopt;
}

auto toBase64(const std::string& text) -> std::string {
    gchar* encoded = g_base64_encode(reinterpret_cast<const guchar*>(text.data()), text.size());
    std::string result = encoded ? encoded : "";
    g_free(encoded);
    return result;
}

/// Strict, unlike g_base64_decode: nothing for a text that is damaged, or is not UTF-8 inside
auto textFromBase64(std::string_view encoded) -> std::optional<std::string> {
    const auto digits = encoded.substr(0, encoded.find('='));
    if (encoded.empty() || encoded.size() % 4 != 0 || encoded.size() - digits.size() > 2 ||
        encoded.find_first_not_of('=', digits.size()) != std::string_view::npos ||
        !std::ranges::all_of(digits, [](char c) { return g_ascii_isalnum(c) || c == '+' || c == '/'; })) {
        return std::nullopt;
    }
    gsize length = 0;
    guchar* decoded = g_base64_decode(std::string(encoded).c_str(), &length);
    std::string text(reinterpret_cast<const char*>(decoded), length);
    g_free(decoded);
    return g_utf8_validate(text.data(), static_cast<gssize>(text.size()), nullptr) ? std::optional(std::move(text)) :
                                                                                     std::nullopt;
}

auto makeStyledFont(const XojFont& font, PangoWeight weight, PangoStyle style) -> XojFont {
    PangoFontDescription* description = pango_font_description_from_string(font.getName().c_str());
    pango_font_description_set_weight(description, weight);
    pango_font_description_set_style(description, style);

    gchar* descriptionString = pango_font_description_to_string(description);
    XojFont result(descriptionString ? descriptionString : "", font.getSize());
    g_free(descriptionString);
    pango_font_description_free(description);
    return result;
}

}  // namespace

Text::Text(): RectangularElement(ELEMENT_TEXT) {
    this->font.setName("Sans");
    this->font.setSize(12);
}

Text::~Text() = default;

Text::Text(const Text& other):
        RectangularElement(other),
        AudioContent(other),
        font(other.font),
        text(other.text),
        styleRuns(other.styleRuns),
        wrapWidth(other.wrapWidth),
        align(other.align),
        justify(other.justify) {
    copyCachedSize(other, [&] {
        this->naturalSize = other.naturalSize;
        this->effectiveBounds = other.effectiveBounds;
    });
}

auto Text::cloneText() const -> std::unique_ptr<Text> { return std::unique_ptr<Text>(new Text(*this)); }

auto Text::clone() const -> ElementPtr { return cloneText(); }

void Text::setColor(Color color) {
    Element::setColor(color);
    normalizeStyleRuns();
}

auto Text::getFont() -> XojFont& { return font; }
auto Text::getFont() const -> const XojFont& { return font; }

void Text::setFont(const XojFont& font) {
    this->font = font;
    normalizeStyleRuns();
    sizeCalculated = false;
}

auto Text::getFontSize() const -> double { return font.getSize(); }

auto Text::getFontName() const -> std::string { return font.getName(); }

auto Text::getText() const -> const std::string& { return this->text; }

void Text::setText(std::string text) {
    this->text = std::move(text);
    this->styleRuns.clear();
    sizeCalculated = false;
}

size_t Text::replaceWords(const std::string& search, const std::string& replacement) {
    std::vector<size_t> found;
    if (!search.empty()) {
        for (size_t at = this->text.find(search); at != std::string::npos;
             at = this->text.find(search, at + search.size())) {
            found.push_back(at);
        }
    }
    if (found.empty()) {
        return 0;
    }

    std::string words;
    std::vector<StyleRun> runs;
    size_t next = 0;  // the first run which does not end before what is copied now
    /// Adds a run for those parts of [start, end) of the old text which have one. They go to the end of the new text
    const auto copyRuns = [&](size_t start, size_t end) {
        while (next < this->styleRuns.size() && this->styleRuns[next].end <= start) {
            ++next;
        }
        for (size_t i = next; i < this->styleRuns.size() && this->styleRuns[i].start < end; ++i) {
            StyleRun run = this->styleRuns[i];
            run.start = words.size() + (std::max(run.start, start) - start);
            run.end = words.size() + (std::min(run.end, end) - start);
            runs.push_back(std::move(run));
        }
    };
    size_t copied = 0;
    for (const size_t at: found) {
        copyRuns(copied, at);
        words.append(this->text, copied, at - copied);
        copyRuns(at, at + 1);
        if (!runs.empty() && runs.back().start == words.size() && runs.back().end == words.size() + 1) {
            runs.back().end = words.size() + replacement.size();
        }
        words += replacement;
        copied = at + search.size();
    }
    copyRuns(copied, this->text.size());
    words.append(this->text, copied);

    this->text = std::move(words);
    setStyleRuns(std::move(runs));
    return found.size();
}

auto Text::getStyleRuns() const -> const std::vector<Text::StyleRun>& { return this->styleRuns; }

void Text::setStyleRuns(std::vector<StyleRun> runs) {
    this->styleRuns = std::move(runs);
    normalizeStyleRuns();
    sizeCalculated = false;
}

bool Text::StyleRun::sameStyle(const StyleRun& other) const {
    return font == other.font && color == other.color && attributes == other.attributes &&
           highlight == other.highlight && sameTarget(link, other.link);
}

bool Text::StyleRun::operator==(const StyleRun& other) const {
    return start == other.start && end == other.end && sameStyle(other);
}

auto Text::findRunAt(size_t offset) const -> const StyleRun* {
    offset = std::min(offset, this->text.size());
    const auto it = std::ranges::find_if(this->styleRuns, [&](const StyleRun& run) {
        return offset >= run.start && (offset < run.end || (offset == this->text.size() && run.end == offset));
    });
    return it == this->styleRuns.end() ? nullptr : &*it;
}

auto Text::isBaseStyle(const StyleRun& run) const -> bool {
    return run.font == this->font && (!run.color || *run.color == this->getColor()) && !run.attributes &&
           !run.highlight && !run.link;
}

auto Text::getFontAtByteOffset(size_t offset) const -> XojFont {
    const auto* run = findRunAt(offset);
    return run ? run->font : this->font;
}

auto Text::getColorAtByteOffset(size_t offset) const -> Color {
    const auto* run = findRunAt(offset);
    return run && run->color ? *run->color : this->getColor();
}

auto Text::getAttributesAtByteOffset(size_t offset) const -> uint32_t {
    const auto* run = findRunAt(offset);
    return run ? run->attributes : 0;
}

auto Text::getHighlightAtByteOffset(size_t offset) const -> std::optional<Color> {
    const auto* run = findRunAt(offset);
    return run ? run->highlight : std::nullopt;
}

auto Text::getLinkAtByteOffset(size_t offset) const -> LinkTargetPtr {
    const auto* run = findRunAt(offset);
    return run ? run->link : nullptr;
}

auto Text::getCommonLink(size_t start, size_t end) const -> std::optional<LinkTargetPtr> {
    std::vector<LinkTargetPtr> targets;
    size_t covered = start;
    for (const auto& run: this->styleRuns) {
        if (run.end <= start || run.start >= end) {
            continue;
        }
        if (run.start > covered) {
            targets.push_back(nullptr);  // unstyled text in between
        }
        targets.push_back(run.link);
        covered = run.end;
    }
    if (covered < end) {
        targets.push_back(nullptr);
    }
    return commonTarget(targets);
}

auto Text::getLinkRangeAt(size_t offset) const -> std::optional<std::pair<size_t, size_t>> {
    std::optional<std::pair<size_t, size_t>> found;
    LinkTargetPtr target;
    for (const auto& run: this->styleRuns) {
        if (found && found->second == run.start && run.link && sameTarget(target, run.link)) {
            found->second = run.end;
            continue;
        }
        if (found && offset < found->second) {
            break;
        }
        if (run.start > offset) {
            break;
        }
        // What ends before the offset is only the beginning of a link, or none
        found = run.link ? std::optional(std::pair(run.start, run.end)) : std::nullopt;
        target = run.link;
    }
    return found && offset <= found->second ? found : std::nullopt;
}

bool Text::hasLinkedWords() const {
    return std::ranges::any_of(this->styleRuns, [](const StyleRun& run) { return run.link != nullptr; });
}

bool Text::hasLinks() const { return Element::hasLinks() || hasLinkedWords(); }

void Text::keepLinks(const std::function<bool(const LinkTarget&)>& keep) {
    Element::keepLinks(keep);
    for (auto& run: this->styleRuns) {
        if (run.link && !keep(*run.link)) {
            run.link = nullptr;
        }
    }
    normalizeStyleRuns();
}

auto Text::withAttribute(uint32_t attributes, InlineAttribute attribute, bool enabled) -> uint32_t {
    if (enabled) {
        if (attribute == SUPERSCRIPT || attribute == SUBSCRIPT) {
            attributes &= ~(SUPERSCRIPT | SUBSCRIPT);
        }
        return attributes | attribute;
    }
    return attributes & ~attribute;
}

auto Text::scriptRise(uint32_t attributes, double fontSize) -> double {
    if (attributes & SUPERSCRIPT) {
        return fontSize * 0.4;
    }
    if (attributes & SUBSCRIPT) {
        return -fontSize * 0.2;
    }
    return 0;
}

void Text::setAttribute(size_t start, size_t end, InlineAttribute attribute, bool enabled) {
    transformStyleRange(start, end, [attribute, enabled](StyleRun& run) {
        run.attributes = withAttribute(run.attributes, attribute, enabled);
    });
}

void Text::setFontRange(size_t start, size_t end, const XojFont& font) {
    transformStyleRange(start, end, [&font](StyleRun& run) { run.font = font; });
}

void Text::setColorRange(size_t start, size_t end, Color color) {
    transformStyleRange(start, end, [color](StyleRun& run) { run.color = color; });
}

void Text::setHighlightRange(size_t start, size_t end, std::optional<Color> highlight) {
    transformStyleRange(start, end, [highlight](StyleRun& run) { run.highlight = highlight; });
}

void Text::setLinkRange(size_t start, size_t end, const LinkTargetPtr& target) {
    transformStyleRange(start, end, [&target](StyleRun& run) { run.link = target; });
}

void Text::setBold(size_t start, size_t end, bool bold) {
    transformStyleRange(start, end, [bold](StyleRun& run) { run.font = Text::withBold(run.font, bold); });
}

void Text::setItalic(size_t start, size_t end, bool italic) {
    transformStyleRange(start, end, [italic](StyleRun& run) { run.font = Text::withItalic(run.font, italic); });
}

void Text::setFontFamily(size_t start, size_t end, const std::string& family) {
    if (family.empty()) {
        return;
    }
    transformStyleRange(start, end, [&family](StyleRun& run) { run.font = Text::withFamily(run.font, family); });
}

void Text::setFontSize(size_t start, size_t end, double size) {
    if (!xoj::util::isUsableLength(size)) {
        return;
    }
    transformStyleRange(start, end, [size](StyleRun& run) { run.font = Text::withSize(run.font, size); });
}

void Text::adjustFontSize(size_t start, size_t end, double delta) {
    if (!std::isfinite(delta)) {
        return;
    }
    transformStyleRange(start, end, [delta](StyleRun& run) {
        run.font = Text::withSize(run.font, std::max(1.0, run.font.getSize() + delta));
    });
}

auto Text::isBold(const XojFont& font) -> bool {
    PangoFontDescription* description = pango_font_description_from_string(font.getName().c_str());
    const auto weight = pango_font_description_get_weight(description);
    pango_font_description_free(description);
    return weight >= PANGO_WEIGHT_SEMIBOLD;
}

auto Text::isItalic(const XojFont& font) -> bool {
    PangoFontDescription* description = pango_font_description_from_string(font.getName().c_str());
    const auto style = pango_font_description_get_style(description);
    pango_font_description_free(description);
    return style != PANGO_STYLE_NORMAL;
}

auto Text::withBold(const XojFont& font, bool bold) -> XojFont {
    PangoFontDescription* description = pango_font_description_from_string(font.getName().c_str());
    const auto style = pango_font_description_get_style(description);
    const auto weight = bold ? PANGO_WEIGHT_BOLD : PANGO_WEIGHT_NORMAL;
    pango_font_description_free(description);
    return makeStyledFont(font, weight, style);
}

auto Text::withItalic(const XojFont& font, bool italic) -> XojFont {
    PangoFontDescription* description = pango_font_description_from_string(font.getName().c_str());
    const auto weight = pango_font_description_get_weight(description);
    pango_font_description_free(description);
    return makeStyledFont(font, weight, italic ? PANGO_STYLE_ITALIC : PANGO_STYLE_NORMAL);
}

auto Text::withSize(const XojFont& font, double size) -> XojFont { return XojFont(font.getName(), size); }

auto Text::familyOf(const XojFont& font) -> std::string {
    PangoFontDescription* description = pango_font_description_from_string(font.getName().c_str());
    const char* family = pango_font_description_get_family(description);
    std::string result = family ? family : "";
    pango_font_description_free(description);
    return result;
}

auto Text::withFamily(const XojFont& font, const std::string& family) -> XojFont {
    if (family.empty()) {
        return font;
    }
    PangoFontDescription* description = pango_font_description_from_string(font.getName().c_str());
    pango_font_description_set_family(description, family.c_str());
    gchar* descriptionString = pango_font_description_to_string(description);
    XojFont result(descriptionString ? descriptionString : family, font.getSize());
    g_free(descriptionString);
    pango_font_description_free(description);
    return result;
}

auto Text::serializeStyleRuns(const LinkToText& write) const -> std::string {
    std::string result;

    for (const auto& run: this->styleRuns) {
        if (run.start >= run.end || run.end > this->text.size() || !isValidFont(run.font)) {
            continue;
        }
        StyleRun remaining = run;
        remaining.highlight.reset();
        remaining.link = nullptr;
        if (isBaseStyle(remaining)) {
            continue;  // Only highlighted or a link: the records below say it all
        }

        if (!result.empty()) {
            result += ';';
        }
        result += std::to_string(run.start);
        result += '-';
        result += std::to_string(run.end);
        result += ':';
        result += toBase64(run.font.getName());
        result += ':';

        char sizeBuffer[G_ASCII_DTOSTR_BUF_SIZE];
        g_ascii_formatd(sizeBuffer, G_ASCII_DTOSTR_BUF_SIZE, "%.17g", run.font.getSize());
        result += sizeBuffer;

        if (run.color || run.attributes) {
            result += ':';
            result += run.color ? std::to_string(static_cast<uint32_t>(*run.color)) : "-";
        }
        if (run.attributes) {
            result += ':';
            result += std::to_string(run.attributes);
        }
    }

    // One record for touching runs that have the same value, whatever their other styles
    const auto writeRecords = [&](char letter, const auto& isSame, const auto& valueOf) {
        for (auto first = this->styleRuns.begin(); first != this->styleRuns.end();) {
            auto last = first;
            auto next = std::next(first);
            for (; next != this->styleRuns.end() && next->start == last->end && isSame(*next, *first); ++next) {
                last = next;
            }
            if (const std::string value = valueOf(*first); !value.empty()) {
                result += result.empty() ? "" : ";";
                result += letter + std::to_string(first->start) + '-' + std::to_string(last->end) + ':' + value;
            }
            first = next;
        }
    };
    writeRecords(
            HIGHLIGHT_RECORD, [](const StyleRun& a, const StyleRun& b) { return a.highlight == b.highlight; },
            [](const StyleRun& run) {
                return run.highlight ? std::to_string(static_cast<uint32_t>(*run.highlight)) : std::string();
            });
    writeRecords(
            LINK_RECORD, [](const StyleRun& a, const StyleRun& b) { return sameTarget(a.link, b.link); },
            [&write](const StyleRun& run) { return run.link ? toBase64(write(*run.link)) : std::string(); });

    return result;
}

auto Text::deserializeStyleRuns(std::string_view serialized, const LinkFromText& read) -> bool {
    if (serialized.empty()) {
        setStyleRuns({});
        return true;
    }

    std::vector<StyleRun> runs;
    std::vector<StyleChange> highlights;
    std::vector<StyleChange> links;
    bool valid = true;

    size_t recordStart = 0;
    while (recordStart <= serialized.size()) {
        const size_t recordEnd = serialized.find(';', recordStart);
        const auto record = serialized.substr(
                recordStart, recordEnd == std::string_view::npos ? std::string_view::npos : recordEnd - recordStart);

        if (record.empty()) {
            valid = false;
        } else if (record.front() == HIGHLIGHT_RECORD || record.front() == LINK_RECORD) {
            const auto range = parseRangeRecord(record.substr(1));
            if (!range || range->start >= range->end || range->end > this->text.size() ||
                !isUtf8Boundary(this->text, range->start) || !isUtf8Boundary(this->text, range->end)) {
                valid = false;
            } else if (record.front() == HIGHLIGHT_RECORD) {
                if (const auto color = parseHighlight(range->value)) {
                    highlights.push_back({range->start, range->end, [color](StyleRun& run) { run.highlight = color; }});
                } else {
                    valid = false;
                }
            } else {
                const auto address = textFromBase64(range->value);
                if (LinkTargetPtr target = address ? read(*address) : nullptr) {
                    links.push_back(
                            {range->start, range->end, [t = std::move(target)](StyleRun& run) { run.link = t; }});
                } else {
                    valid = false;
                }
            }
        } else {
            const size_t dash = record.find('-');
            const size_t firstColon = record.find(':', dash == std::string_view::npos ? 0 : dash + 1);
            const size_t secondColon = record.find(':', firstColon == std::string_view::npos ? 0 : firstColon + 1);
            const size_t thirdColon = record.find(':', secondColon == std::string_view::npos ? 0 : secondColon + 1);

            const size_t fourthColon =
                    record.find(':', thirdColon == std::string_view::npos ? record.size() : thirdColon + 1);

            size_t start = 0;
            size_t end = 0;
            if (dash == std::string_view::npos || firstColon == std::string_view::npos ||
                secondColon == std::string_view::npos || !parseSizeT(record.substr(0, dash), start) ||
                !parseSizeT(record.substr(dash + 1, firstColon - dash - 1), end)) {
                valid = false;
            } else {
                const auto encodedName = record.substr(firstColon + 1, secondColon - firstColon - 1);
                const auto sizeText = record.substr(secondColon + 1, thirdColon == std::string_view::npos ?
                                                                             std::string_view::npos :
                                                                             thirdColon - secondColon - 1);
                std::string encodedNameString(encodedName);
                gsize decodedLength = 0;
                guchar* decodedName = g_base64_decode(encodedNameString.c_str(), &decodedLength);

                gchar* sizeEnd = nullptr;
                const std::string sizeString(sizeText);
                const double size = g_ascii_strtod(sizeString.c_str(), &sizeEnd);
                const bool goodSize =
                        sizeEnd == sizeString.c_str() + sizeString.size() && xoj::util::isUsableLength(size);
                std::optional<Color> color;
                bool goodColor = true;
                if (thirdColon != std::string_view::npos) {
                    uint32_t colorValue = 0;
                    const auto colorText = record.substr(thirdColon + 1, fourthColon == std::string_view::npos ?
                                                                                 std::string_view::npos :
                                                                                 fourthColon - thirdColon - 1);
                    const char* colorFirst = colorText.data();
                    const char* colorLast = colorFirst + colorText.size();
                    auto [colorEnd, colorError] = std::from_chars(colorFirst, colorLast, colorValue);
                    goodColor = (!colorText.empty() && colorError == std::errc{} && colorEnd == colorLast) ||
                                (fourthColon != std::string_view::npos && colorText == "-");
                    if (goodColor && colorText != "-") {
                        color = Color(colorValue);
                    }
                }
                size_t attributes = 0;
                const bool goodAttributes =
                        fourthColon == std::string_view::npos ||
                        (parseSizeT(record.substr(fourthColon + 1), attributes) && attributes <= 15 &&
                         (attributes & (SUPERSCRIPT | SUBSCRIPT)) != (SUPERSCRIPT | SUBSCRIPT));
                const bool goodRange = start < end && end <= this->text.size() && isUtf8Boundary(this->text, start) &&
                                       isUtf8Boundary(this->text, end);
                const bool goodName =
                        decodedName != nullptr && decodedLength > 0 &&
                        g_utf8_validate(reinterpret_cast<const char*>(decodedName), decodedLength, nullptr);
                if (!goodName || !goodSize || !goodColor || !goodAttributes || !goodRange) {
                    valid = false;
                } else {
                    std::string name(reinterpret_cast<const char*>(decodedName), decodedLength);
                    runs.push_back({start,
                                    end,
                                    XojFont(std::move(name), size),
                                    color,
                                    static_cast<uint32_t>(attributes),
                                    {},
                                    {}});
                }
                g_free(decodedName);
            }
        }

        if (recordEnd == std::string_view::npos) {
            break;
        }
        recordStart = recordEnd + 1;
    }

    setStyleRuns(std::move(runs));
    transformStyleRanges(std::move(highlights));
    transformStyleRanges(std::move(links));
    return valid;
}

auto Text::createPangoAttrList() const -> xoj::util::PangoAttrListSPtr {
    xoj::util::PangoAttrListSPtr attributes(pango_attr_list_new(), xoj::util::adopt);

    for (const auto& run: this->styleRuns) {
        if (!isValidFont(run.font) || run.start > std::numeric_limits<unsigned int>::max() ||
            run.end > std::numeric_limits<unsigned int>::max()) {
            continue;
        }

        PangoFontDescription* description = pango_font_description_from_string(run.font.getName().c_str());
        pango_font_description_set_absolute_size(description, run.font.getSize() * PANGO_SCALE);

        PangoAttribute* attribute = pango_attr_font_desc_new(description);
        pango_font_description_free(description);
        attribute->start_index = static_cast<unsigned int>(run.start);
        attribute->end_index = static_cast<unsigned int>(run.end);
        pango_attr_list_insert(attributes.get(), attribute);

        const auto addAttribute = [&](PangoAttribute* attr) {
            attr->start_index = static_cast<unsigned int>(run.start);
            attr->end_index = static_cast<unsigned int>(run.end);
            pango_attr_list_insert(attributes.get(), attr);
        };
        if (run.attributes & UNDERLINE) {
            addAttribute(pango_attr_underline_new(PANGO_UNDERLINE_SINGLE));
        }
        if (run.attributes & STRIKETHROUGH) {
            addAttribute(pango_attr_strikethrough_new(true));
        }
        if (run.attributes & (SUPERSCRIPT | SUBSCRIPT)) {
            addAttribute(pango_attr_scale_new(0.75));
            addAttribute(pango_attr_rise_new(
                    static_cast<int>(scriptRise(run.attributes, run.font.getSize()) * PANGO_SCALE)));
        }

        if (run.highlight) {
            addAttribute(xoj::text::newHighlightAttribute(*run.highlight));
        }

        if (run.link) {
            addAttribute(xoj::text::newLinkAttribute(run.link));
        }

        if (run.color) {
            const auto color = Util::argb_to_ColorU16(*run.color);
            auto* colorAttribute = pango_attr_foreground_new(color.red, color.green, color.blue);
            colorAttribute->start_index = static_cast<unsigned int>(run.start);
            colorAttribute->end_index = static_cast<unsigned int>(run.end);
            pango_attr_list_insert(attributes.get(), colorAttribute);
        }
    }

    return attributes;
}

void Text::normalizeStyleRuns() {
    std::ranges::sort(this->styleRuns, [](const StyleRun& lhs, const StyleRun& rhs) {
        return lhs.start < rhs.start || (lhs.start == rhs.start && lhs.end < rhs.end);
    });

    std::vector<StyleRun> normalized;
    normalized.reserve(this->styleRuns.size());

    for (auto run: this->styleRuns) {
        if (run.color && *run.color == this->getColor()) {
            run.color.reset();
        }
        if (run.highlight && run.highlight->alpha == 0) {
            run.highlight.reset();
        }

        if (run.start >= run.end || run.end > this->text.size() || !isUtf8Boundary(this->text, run.start) ||
            !isUtf8Boundary(this->text, run.end) || !isValidFont(run.font) || isBaseStyle(run)) {
            continue;
        }

        if (!normalized.empty() && run.start < normalized.back().end) {
            if (run.end <= normalized.back().end) {
                continue;
            }
            run.start = normalized.back().end;
        }

        if (!normalized.empty() && normalized.back().end == run.start && normalized.back().sameStyle(run)) {
            normalized.back().end = run.end;
        } else {
            normalized.push_back(std::move(run));
        }
    }

    this->styleRuns = std::move(normalized);
}

void Text::transformStyleRange(size_t start, size_t end, const std::function<void(StyleRun&)>& transform) {
    std::vector<StyleChange> changes;
    changes.push_back({start, end, transform});
    transformStyleRanges(std::move(changes));
}

void Text::transformStyleRanges(std::vector<StyleChange> changes) {
    std::ranges::stable_sort(changes, {}, &StyleChange::start);
    size_t covered = 0;
    std::erase_if(changes, [&](StyleChange& change) {
        change.start = std::max(std::min(change.start, this->text.size()), covered);
        change.end = std::min(change.end, this->text.size());
        if (change.start >= change.end || !isUtf8Boundary(this->text, change.start) ||
            !isUtf8Boundary(this->text, change.end)) {
            return true;
        }
        covered = change.end;
        return false;
    });
    if (changes.empty()) {
        return;
    }

    std::vector<size_t> boundaries{0, this->text.size()};
    for (const auto& change: changes) {
        boundaries.push_back(change.start);
        boundaries.push_back(change.end);
    }
    for (const auto& run: this->styleRuns) {
        boundaries.push_back(run.start);
        boundaries.push_back(run.end);
    }
    std::ranges::sort(boundaries);
    boundaries.erase(std::ranges::unique(boundaries).begin(), boundaries.end());

    std::vector<StyleRun> replacement;
    replacement.reserve(boundaries.size());
    // The runs and the changes are in order: go along with the segments
    auto run = this->styleRuns.cbegin();
    auto change = changes.cbegin();
    for (size_t i = 0; i + 1 < boundaries.size(); i++) {
        const size_t segmentStart = boundaries[i];
        const size_t segmentEnd = boundaries[i + 1];
        if (segmentStart == segmentEnd) {
            continue;
        }

        while (run != this->styleRuns.cend() && run->end <= segmentStart) {
            ++run;
        }
        const bool inRun = run != this->styleRuns.cend() && run->start <= segmentStart;
        StyleRun segment = inRun ? *run : StyleRun{.font = this->font};
        segment.start = segmentStart;
        segment.end = segmentEnd;
        while (change != changes.cend() && change->end <= segmentStart) {
            ++change;
        }
        if (change != changes.cend() && change->start <= segmentStart) {
            change->transform(segment);
        }
        if (!isBaseStyle(segment)) {
            replacement.push_back(std::move(segment));
        }
    }

    this->styleRuns = std::move(replacement);
    normalizeStyleRuns();
    sizeCalculated = false;
}

void Text::setWrap(double wrap) {
    this->wrapWidth = wrap;
    sizeCalculated = false;
}

void Text::setAlignment(TextAlignment a) {
    this->align = a;
    sizeCalculated = false;
}

Text::Boxes Text::computeBoxesForLayout(PangoLayout* layout, double wrapWidth) {
    PangoRectangle box;
    pango_layout_get_extents(layout, nullptr, &box);

    xoj::util::Point<double> offset{static_cast<double>(box.x) / PANGO_SCALE, static_cast<double>(box.y) / PANGO_SCALE};

    Boxes res;

    res.effectiveBounds.width = static_cast<double>(box.width) / PANGO_SCALE;
    res.effectiveBounds.height = static_cast<double>(box.height) / PANGO_SCALE;
    res.effectiveBounds.x = offset.x;
    res.effectiveBounds.y = offset.y;

    if (wrapWidth != NO_WRAP) {
        res.theoreticalSize.width = wrapWidth;
    } else {
        res.theoreticalSize.width = res.effectiveBounds.width + offset.x;
    }
    res.theoreticalSize.height = res.effectiveBounds.height + offset.y;

    return res;
}

void Text::calcSize() const {
    auto layout = createPangoLayout();
    pango_layout_set_text(layout.get(), this->text.c_str(), static_cast<int>(this->text.length()));
    auto attributes = createPangoAttrList();
    pango_layout_set_attributes(layout.get(), attributes.get());

    auto boxes = computeBoxesForLayout(layout.get(), this->wrapWidth);
    this->naturalSize = boxes.theoreticalSize;
    this->effectiveBounds = boxes.effectiveBounds;

    const auto& matrix = this->getTransformation();
    this->boundingBox = matrix * this->effectiveBounds;
    this->snappedBounds = matrix * xoj::util::Rectangle<double>{{0, 0}, this->naturalSize};

    this->sizeCalculated = true;
}


auto Text::createPangoLayout() const -> xoj::util::GObjectSPtr<PangoLayout> {
    xoj::util::GObjectSPtr<PangoContext> c(pango_font_map_create_context(xoj::fonts::fontMap()), xoj::util::adopt);
    pango_context_set_round_glyph_positions(c.get(), false);  // Avoid weird glyph positioning on small fonts
    xoj::util::GObjectSPtr<PangoLayout> layout(pango_layout_new(c.get()), xoj::util::adopt);

    pango_layout_set_width(layout.get(),
                           this->wrapWidth == NO_WRAP ? -1 : round_cast<int>(this->wrapWidth * PANGO_SCALE));

    pango_layout_set_justify(layout.get(), this->justify);
    pango_layout_set_alignment(layout.get(), this->align.toPango());

#if PANGO_VERSION_CHECK(1, 48, 5)  // see https://gitlab.gnome.org/GNOME/pango/-/issues/499
    pango_layout_set_line_spacing(layout.get(), 1.0);
#endif

    updatePangoFont(layout.get());

    return layout;
}

auto Text::createFilledPangoLayout() const -> xoj::util::GObjectSPtr<PangoLayout> {
    auto layout = createPangoLayout();
    pango_layout_set_text(layout.get(), this->text.c_str(), static_cast<int>(this->text.length()));
    pango_layout_set_attributes(layout.get(), createPangoAttrList().get());
    return layout;
}

void Text::updatePangoFont(PangoLayout* layout) const {
    PangoFontDescription* desc = pango_font_description_from_string(this->getFontName().c_str());
    pango_font_description_set_absolute_size(desc, this->getFontSize() * PANGO_SCALE);

    pango_layout_set_font_description(layout, desc);
    pango_font_description_free(desc);
}


void Text::serialize(ObjectOutputStream& out) const {
    out.writeObject("Text");

    this->RectangularElement::serialize(out);
    this->AudioContent::serialize(out);

    out.writeString(this->text);

    font.serialize(out);

    out.writeDouble(this->wrapWidth);
    out.writeInt(static_cast<int>(this->align));
    out.writeInt(this->justify);

    if (const auto styles = this->serializeStyleRuns(); !styles.empty()) {
        out.writeObject("TextStyles");
        out.writeString(styles);
        out.endObject();
    }

    if (this->getId() != 0) {
        out.writeObject("TextId");
        out.writeSizeT(static_cast<size_t>(this->getId()));
        out.endObject();
    }

    out.endObject();
}

auto Text::hasPlace() const -> bool {
    return RectangularElement::hasPlace() &&
           (this->wrapWidth == NO_WRAP || xoj::util::isUsableLength(this->wrapWidth)) &&
           xoj::util::isUsableLength(this->font.getSize());
}

void Text::readSerialized(ObjectInputStream& in) {
    in.readObject("Text");

    this->RectangularElement::readSerialized(in);
    this->AudioContent::readSerialized(in);

    this->text = in.readString();

    font.readSerialized(in);

    this->wrapWidth = in.readDouble();
    this->align = static_cast<TextAlignment::Value>(in.readInt());
    this->align.validate();
    this->justify = in.readInt() != 0;
    if (!hasPlace()) {  // Before anything lays it out
        throw InputStreamException("A text with a damaged size", __FILE__, __LINE__);
    }

    this->styleRuns.clear();
    if (in.nextObjectIs("TextStyles")) {
        in.readObject("TextStyles");
        const auto styles = in.readString();
        if (!this->deserializeStyleRuns(styles)) {
            g_warning("Text: ignoring one or more invalid inline text styles in serialized data");
        }
        in.endObject();
    }

    if (in.nextObjectIs("TextId")) {
        in.readObject("TextId");
        this->setId(static_cast<ShapeId>(in.readSizeT()));
        in.endObject();
    }

    in.endObject();
}

auto Text::findText(const std::string& search) const -> std::vector<XojPdfRectangle> {
    if (search.empty() || this->text.empty()) {
        return {};
    }
    if (!g_utf8_validate(this->text.data(), static_cast<gssize>(this->text.size()), nullptr) ||
        !g_utf8_validate(search.data(), static_cast<gssize>(search.size()), nullptr)) {
        return {};
    }

    gchar* rawPattern = g_utf8_casefold(search.data(), static_cast<gssize>(search.size()));
    std::string foldedPattern = rawPattern ? rawPattern : "";
    g_free(rawPattern);
    if (foldedPattern.empty()) {
        return {};
    }

    // Casefold each UTF-8 codepoint individually and record the original byte span [origStart, origEnd)
    // corresponding to each byte of foldedText. Length-changing foldings (e.g. Turkish 'İ', German 'ß')
    // then map back to valid UTF-8 character boundaries in `this->text`.
    std::string foldedText;
    foldedText.reserve(this->text.size());
    std::vector<std::pair<size_t, size_t>> foldedByteToOrigRange;
    foldedByteToOrigRange.reserve(this->text.size());

    const char* const base = this->text.data();
    const char* const endPtr = base + this->text.size();
    for (const char* cur = base; cur < endPtr;) {
        const char* next = g_utf8_next_char(cur);
        const size_t origStart = static_cast<size_t>(cur - base);
        const size_t origEnd = static_cast<size_t>(next - base);
        gchar* foldedChar = g_utf8_casefold(cur, static_cast<gssize>(origEnd - origStart));
        if (foldedChar) {
            const size_t foldedLen = std::strlen(foldedChar);
            foldedText.append(foldedChar, foldedLen);
            for (size_t i = 0; i < foldedLen; ++i) {
                foldedByteToOrigRange.emplace_back(origStart, origEnd);
            }
            g_free(foldedChar);
        }
        cur = next;
    }

    auto layout = this->createPangoLayout();
    pango_layout_set_text(layout.get(), this->text.c_str(), static_cast<int>(this->text.length()));
    auto attributes = createPangoAttrList();
    pango_layout_set_attributes(layout.get(), attributes.get());

    const auto& matrix = this->getTransformation();
    std::vector<XojPdfRectangle> list;

    for (size_t pos = foldedText.find(foldedPattern); pos != std::string::npos;
         pos = foldedText.find(foldedPattern, pos + 1)) {
        // Require the match to begin on an original character boundary to avoid duplicate/mid-char hits.
        if (pos > 0 && foldedByteToOrigRange[pos].first == foldedByteToOrigRange[pos - 1].first) {
            continue;
        }
        const size_t endPos = pos + foldedPattern.size();
        const size_t origStart = foldedByteToOrigRange[pos].first;
        const size_t origEnd = foldedByteToOrigRange[endPos - 1].second;

        Range localRange;
        for (size_t idx = origStart; idx < origEnd;) {
            PangoRectangle rect = {0};
            pango_layout_index_to_pos(layout.get(), static_cast<int>(idx), &rect);
            const double rx1 = static_cast<double>(rect.x) / PANGO_SCALE;
            const double ry1 = static_cast<double>(rect.y) / PANGO_SCALE;
            const double rx2 = static_cast<double>(rect.x + rect.width) / PANGO_SCALE;
            const double ry2 = static_cast<double>(rect.y + rect.height) / PANGO_SCALE;
            localRange.addPoint(rx1, ry1);
            localRange.addPoint(rx2, ry2);
            const char* next = g_utf8_next_char(base + idx);
            idx = static_cast<size_t>(next - base);
        }

        if (localRange.isValid()) {
            const auto transformed = matrix * xoj::util::Rectangle<double>(localRange);
            list.push_back(XojPdfRectangle{transformed.x, transformed.y, transformed.x + transformed.width,
                                           transformed.y + transformed.height});
        }
    }

    return list;
}
