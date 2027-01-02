#include "model/DrawingText.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <initializer_list>
#include <map>
#include <set>
#include <utility>
#include <vector>

#include <glib.h>
#include <pango/pango.h>
#include <zlib.h>

#include "util/Json.h"
#include "util/PngChunk.h"

namespace xoj::drawing {

namespace {

using xoj::json::Array;
using xoj::json::Member;
using xoj::json::Object;
using xoj::json::Value;

constexpr size_t MAX_ZLIB_OVERHEAD = 65536;
constexpr size_t ZLIB_CHUNK = 16384;

bool isValidUtf8(std::string_view s) { return g_utf8_validate(s.data(), static_cast<gssize>(s.size()), nullptr); }

bool isWithin(double v) { return std::abs(v) <= Drawing::MAX_COORDINATE; }

std::string formatDouble7(double value) {
    if (value == 0.0) {
        return "0";
    }
    char buffer[G_ASCII_DTOSTR_BUF_SIZE];
    g_ascii_formatd(buffer, sizeof(buffer), "%.7g", value);
    std::string text = buffer;
    if (text == "-0") {
        return "0";
    }
    if (const size_t e = text.find('e'); e != std::string::npos) {
        const size_t digit = e + 2;
        while (digit + 1 < text.size() && text[digit] == '0') {
            text.erase(digit, 1);
        }
    }
    return text;
}

Value jsonNumber(double value) {
    const std::string text = formatDouble7(value);
    const double rounded = g_ascii_strtod(text.c_str(), nullptr);
    if (rounded == 0.0) {
        return Value{int64_t{0}};
    }
    if (text.find('.') == std::string::npos && text.find('e') == std::string::npos && std::abs(rounded) <= 9e15) {
        return Value{static_cast<int64_t>(rounded)};
    }
    return Value{rounded};
}

std::string formatColor(Color c) {
    static constexpr char HEX[] = "0123456789abcdef";
    std::string out(9, '#');
    out[1] = HEX[(c.red >> 4) & 0xFU];
    out[2] = HEX[c.red & 0xFU];
    out[3] = HEX[(c.green >> 4) & 0xFU];
    out[4] = HEX[c.green & 0xFU];
    out[5] = HEX[(c.blue >> 4) & 0xFU];
    out[6] = HEX[c.blue & 0xFU];
    out[7] = HEX[(c.alpha >> 4) & 0xFU];
    out[8] = HEX[c.alpha & 0xFU];
    return out;
}

std::optional<Color> parseColor(std::string_view s) {
    if (s.size() != 9 || s[0] != '#') {
        return std::nullopt;
    }
    const auto byteAt = [&](size_t pos) -> int {
        const int hi = g_ascii_xdigit_value(s[pos]);
        const int lo = g_ascii_xdigit_value(s[pos + 1]);
        return (hi < 0 || lo < 0) ? -1 : (hi << 4) | lo;
    };
    const int r = byteAt(1);
    const int g = byteAt(3);
    const int b = byteAt(5);
    const int a = byteAt(7);
    if (r < 0 || g < 0 || b < 0 || a < 0) {
        return std::nullopt;
    }
    return Color{static_cast<uint8_t>(r), static_cast<uint8_t>(g), static_cast<uint8_t>(b), static_cast<uint8_t>(a)};
}

std::string encodeBase64(std::string_view raw) {
    gchar* encoded = g_base64_encode(reinterpret_cast<const guchar*>(raw.data()), raw.size());
    std::string out = encoded ? encoded : "";
    g_free(encoded);
    return out;
}

/// Strict RFC 4648 base64 decoder with a decoded-size limit checked before allocation
bool decodeBase64Strict(std::string_view encoded, size_t maxBytes, std::string& out) {
    static constexpr std::array<int8_t, 128> TABLE = []() {
        std::array<int8_t, 128> t{};
        t.fill(-1);
        for (int c = 'A'; c <= 'Z'; ++c) {
            t[static_cast<size_t>(c)] = static_cast<int8_t>(c - 'A');
        }
        for (int c = 'a'; c <= 'z'; ++c) {
            t[static_cast<size_t>(c)] = static_cast<int8_t>(c - 'a' + 26);
        }
        for (int c = '0'; c <= '9'; ++c) {
            t[static_cast<size_t>(c)] = static_cast<int8_t>(c - '0' + 52);
        }
        t[static_cast<size_t>('+')] = 62;
        t[static_cast<size_t>('/')] = 63;
        return t;
    }();
    if (encoded.empty() || encoded.size() % 4 != 0) {
        return false;
    }
    size_t pad = 0;
    if (encoded.back() == '=') {
        ++pad;
        if (encoded[encoded.size() - 2] == '=') {
            ++pad;
        }
    }
    const size_t decodedLen = (encoded.size() / 4) * 3 - pad;
    if (decodedLen == 0 || decodedLen > maxBytes) {
        return false;
    }
    auto val = [&](char ch) -> int {
        const auto u = static_cast<unsigned char>(ch);
        return u < 128 ? TABLE[u] : -1;
    };
    out.clear();
    out.reserve(decodedLen);
    const size_t fullGroups = (pad == 0) ? (encoded.size() / 4) : (encoded.size() / 4 - 1);
    for (size_t g = 0; g < fullGroups; ++g) {
        const size_t i = g * 4;
        const int a = val(encoded[i]);
        const int b = val(encoded[i + 1]);
        const int c = val(encoded[i + 2]);
        const int d = val(encoded[i + 3]);
        if (a < 0 || b < 0 || c < 0 || d < 0) {
            return false;
        }
        const uint32_t triple = (static_cast<uint32_t>(a) << 18) | (static_cast<uint32_t>(b) << 12) |
                                (static_cast<uint32_t>(c) << 6) | static_cast<uint32_t>(d);
        out.push_back(static_cast<char>((triple >> 16) & 0xffU));
        out.push_back(static_cast<char>((triple >> 8) & 0xffU));
        out.push_back(static_cast<char>(triple & 0xffU));
    }
    if (pad > 0) {
        const size_t i = fullGroups * 4;
        const int a = val(encoded[i]);
        const int b = val(encoded[i + 1]);
        if (a < 0 || b < 0) {
            return false;
        }
        if (pad == 2) {
            if ((b & 0x0f) != 0) {
                return false;
            }
            const uint32_t triple = (static_cast<uint32_t>(a) << 18) | (static_cast<uint32_t>(b) << 12);
            out.push_back(static_cast<char>((triple >> 16) & 0xffU));
        } else {
            const int c = val(encoded[i + 2]);
            if (c < 0 || (c & 0x03) != 0) {
                return false;
            }
            const uint32_t triple = (static_cast<uint32_t>(a) << 18) | (static_cast<uint32_t>(b) << 12) |
                                    (static_cast<uint32_t>(c) << 6);
            out.push_back(static_cast<char>((triple >> 16) & 0xffU));
            out.push_back(static_cast<char>((triple >> 8) & 0xffU));
        }
    }
    return true;
}

bool isIdentity(const cairo_matrix_t& m) {
    return m.xx == 1.0 && m.yx == 0.0 && m.xy == 0.0 && m.yy == 1.0 && m.x0 == 0.0 && m.y0 == 0.0;
}

std::string formatPath(const std::vector<PathStep>& steps) {
    std::string d;
    for (const auto& step: steps) {
        switch (step.type) {
            case PathStep::Type::Move:
                d += 'M';
                d += formatDouble7(step.to.x);
                d += ' ';
                d += formatDouble7(step.to.y);
                break;
            case PathStep::Type::Line:
                d += 'L';
                d += formatDouble7(step.to.x);
                d += ' ';
                d += formatDouble7(step.to.y);
                break;
            case PathStep::Type::Curve:
                d += 'C';
                d += formatDouble7(step.c1.x);
                d += ' ';
                d += formatDouble7(step.c1.y);
                d += ' ';
                d += formatDouble7(step.c2.x);
                d += ' ';
                d += formatDouble7(step.c2.y);
                d += ' ';
                d += formatDouble7(step.to.x);
                d += ' ';
                d += formatDouble7(step.to.y);
                break;
            case PathStep::Type::Close:
                d += 'Z';
                break;
        }
    }
    return d;
}

bool parsePathNumber(std::string_view d, size_t& pos, double& out) {
    const size_t start = pos;
    if (pos < d.size() && d[pos] == '-') {
        ++pos;
    }
    if (pos >= d.size() || !g_ascii_isdigit(d[pos])) {
        return false;
    }
    if (d[pos] == '0') {
        ++pos;
        if (pos < d.size() && g_ascii_isdigit(d[pos])) {
            return false;
        }
    } else {
        while (pos < d.size() && g_ascii_isdigit(d[pos])) {
            ++pos;
        }
    }
    if (pos < d.size() && d[pos] == '.') {
        ++pos;
        const size_t fracStart = pos;
        while (pos < d.size() && g_ascii_isdigit(d[pos])) {
            ++pos;
        }
        if (pos == fracStart) {
            return false;
        }
    }
    if (pos < d.size() && (d[pos] == 'e' || d[pos] == 'E')) {
        ++pos;
        if (pos < d.size() && (d[pos] == '+' || d[pos] == '-')) {
            ++pos;
        }
        const size_t expStart = pos;
        while (pos < d.size() && g_ascii_isdigit(d[pos])) {
            ++pos;
        }
        if (pos == expStart) {
            return false;
        }
    }
    const std::string token(d.substr(start, pos - start));
    out = g_ascii_strtod(token.c_str(), nullptr);
    return std::isfinite(out) && isWithin(out);
}

bool parsePath(std::string_view d, size_t maxSteps, size_t& totalSteps, std::vector<PathStep>& out,
               std::string& problem) {
    auto skipWs = [&](size_t& pos) {
        while (pos < d.size() && (d[pos] == ' ' || d[pos] == '\t' || d[pos] == '\n' || d[pos] == '\r')) {
            ++pos;
        }
    };
    size_t pos = 0;
    while (true) {
        skipWs(pos);
        if (pos >= d.size()) {
            break;
        }
        const char cmd = d[pos++];
        int count = -1;
        if (cmd == 'M' || cmd == 'L') {
            count = 2;
        } else if (cmd == 'C') {
            count = 6;
        } else if (cmd == 'Z') {
            count = 0;
        } else {
            problem = std::string("unknown path command \"") + cmd + "\"";
            return false;
        }
        if (totalSteps >= maxSteps) {
            problem = "the paths of a drawing have at most " + std::to_string(maxSteps) + " steps together";
            return false;
        }
        double nums[6] = {};
        for (int i = 0; i < count; ++i) {
            const size_t beforeWs = pos;
            skipWs(pos);
            if (i > 0 && pos == beforeWs) {
                problem = "numbers in a path must be separated by space";
                return false;
            }
            if (!parsePathNumber(d, pos, nums[i])) {
                problem = "invalid number in path";
                return false;
            }
        }
        ++totalSteps;
        if (cmd == 'M') {
            out.push_back(PathStep::move(nums[0], nums[1]));
        } else if (cmd == 'L') {
            out.push_back(PathStep::line(nums[0], nums[1]));
        } else if (cmd == 'C') {
            out.push_back(PathStep::curve({nums[0], nums[1]}, {nums[2], nums[3]}, nums[4], nums[5]));
        } else {
            out.push_back(PathStep::close());
        }
    }
    return true;
}

Value makeFontJson(const XojFont& font) {
    Array arr;
    arr.reserve(2);
    arr.push_back(Value{font.getName()});
    arr.push_back(jsonNumber(font.getSize()));
    return Value{std::move(arr)};
}

Value makeGradientJson(const DrawingGradient& g) {
    Object obj;
    if (g.radial) {
        obj.push_back({"center", Value{Array{jsonNumber(g.from.x), jsonNumber(g.from.y)}}});
        obj.push_back({"radius", jsonNumber(g.radius)});
    } else {
        obj.push_back({"from", Value{Array{jsonNumber(g.from.x), jsonNumber(g.from.y)}}});
        obj.push_back({"to", Value{Array{jsonNumber(g.to.x), jsonNumber(g.to.y)}}});
    }
    Array stops;
    stops.reserve(g.stops.size());
    for (const auto& s: g.stops) {
        stops.push_back(Value{Array{jsonNumber(s.at), Value{formatColor(s.color)}}});
    }
    obj.push_back({"stops", Value{std::move(stops)}});
    return Value{std::move(obj)};
}

size_t countJsonValues(const Value& v) {
    size_t n = 1;
    if (const auto* arr = std::get_if<Array>(&v.data)) {
        for (const auto& elem: *arr) {
            n += countJsonValues(elem);
        }
    } else if (const auto* obj = std::get_if<Object>(&v.data)) {
        for (const auto& m: *obj) {
            n += countJsonValues(m.value);
        }
    }
    return n;
}

bool checkAllowedKeys(const Object& obj, std::initializer_list<std::string_view> allowed, std::string& problem) {
    for (const auto& m: obj) {
        if (!m.name.empty() && m.name[0] == '_') {
            continue;  // Forward-compatible ignored metadata
        }
        if (std::find(allowed.begin(), allowed.end(), m.name) == allowed.end()) {
            problem = "unknown field \"" + m.name + "\"";
            return false;
        }
    }
    return true;
}

bool readJsonNumber(const Value& v, double& out) {
    if (const auto* i = std::get_if<int64_t>(&v.data)) {
        out = static_cast<double>(*i);
        return std::isfinite(out);
    }
    if (const auto* d = std::get_if<double>(&v.data)) {
        out = *d;
        return std::isfinite(out);
    }
    return false;
}

bool readRequiredNumber(const Object& obj, std::string_view name, double& out, std::string& problem) {
    const Value* v = xoj::json::find(obj, name);
    if (!v || !readJsonNumber(*v, out)) {
        problem = "missing or invalid number \"" + std::string(name) + "\"";
        return false;
    }
    return true;
}

bool readPointArray(const Value& v, xoj::util::Point<double>& out) {
    const auto* arr = std::get_if<Array>(&v.data);
    if (!arr || arr->size() != 2) {
        return false;
    }
    return readJsonNumber((*arr)[0], out.x) && readJsonNumber((*arr)[1], out.y);
}

bool readFontArray(const Value& v, XojFont& out, std::string& problem) {
    const auto* arr = std::get_if<Array>(&v.data);
    if (!arr || arr->size() != 2) {
        problem = "\"font\" must be [name, size]";
        return false;
    }
    const auto* name = std::get_if<std::string>(&(*arr)[0].data);
    double size = 0;
    if (!name || !readJsonNumber((*arr)[1], size)) {
        problem = "\"font\" must be [name, size]";
        return false;
    }
    if (!isValidUtf8(*name) || name->empty() || name->size() > Drawing::MAX_FAMILY_BYTES) {
        problem = "the font needs a name of at most 200 bytes";
        return false;
    }
    if (!(size >= Drawing::MIN_FONT_SIZE && size <= Drawing::MAX_FONT_SIZE)) {
        problem = "the font size has to be from 0.1 to 1000 points";
        return false;
    }
    out = XojFont(*name, size);
    return true;
}

bool readFillField(const Value& v, std::optional<Color>& fillColor, std::shared_ptr<const DrawingGradient>& gradient,
                   size_t maxGradients, size_t& totalGradients, std::string& problem) {
    if (const auto* s = std::get_if<std::string>(&v.data)) {
        const auto c = parseColor(*s);
        if (!c) {
            problem = "invalid color \"" + *s + "\"";
            return false;
        }
        fillColor = *c;
        return true;
    }
    const auto* obj = std::get_if<Object>(&v.data);
    if (!obj) {
        problem = "\"fill\" must be a color or gradient";
        return false;
    }
    if (!checkAllowedKeys(*obj, {"from", "to", "center", "radius", "stops"}, problem)) {
        return false;
    }
    if (++totalGradients > maxGradients) {
        problem = "a drawing has at most " + std::to_string(maxGradients) + " items with a gradient";
        return false;
    }
    const Value* from = xoj::json::find(*obj, "from");
    const Value* to = xoj::json::find(*obj, "to");
    const Value* center = xoj::json::find(*obj, "center");
    const Value* radius = xoj::json::find(*obj, "radius");
    const Value* stopsVal = xoj::json::find(*obj, "stops");
    auto g = std::make_shared<DrawingGradient>();
    if (center != nullptr) {
        if (from || to || !radius) {
            problem = "a gradient has \"from\" and \"to\", or \"center\" and \"radius\"";
            return false;
        }
        g->radial = true;
        if (!readPointArray(*center, g->from) || !readJsonNumber(*radius, g->radius)) {
            problem = "invalid radial gradient";
            return false;
        }
    } else {
        if (radius || !from || !to) {
            problem = "a gradient has \"from\" and \"to\", or \"center\" and \"radius\"";
            return false;
        }
        g->radial = false;
        if (!readPointArray(*from, g->from) || !readPointArray(*to, g->to)) {
            problem = "invalid linear gradient";
            return false;
        }
    }
    const auto* stops = stopsVal ? std::get_if<Array>(&stopsVal->data) : nullptr;
    if (!stops || stops->size() < Drawing::MIN_STOPS || stops->size() > Drawing::MAX_STOPS) {
        problem = "a gradient has 2 to 16 stops";
        return false;
    }
    g->stops.reserve(stops->size());
    for (const auto& entry: *stops) {
        const auto* pair = std::get_if<Array>(&entry.data);
        if (!pair || pair->size() != 2) {
            problem = "each gradient stop must be [at, color]";
            return false;
        }
        double at = 0;
        const auto* colStr = std::get_if<std::string>(&(*pair)[1].data);
        const auto col = colStr ? parseColor(*colStr) : std::nullopt;
        if (!readJsonNumber((*pair)[0], at) || !col) {
            problem = "invalid gradient stop";
            return false;
        }
        g->stops.push_back({at, *col});
    }
    gradient = std::move(g);
    return true;
}

bool readStrokeFields(const Object& obj, DrawingItem& item, std::string& problem) {
    if (const Value* lineVal = xoj::json::find(obj, "line")) {
        const auto* s = std::get_if<std::string>(&lineVal->data);
        const auto c = s ? parseColor(*s) : std::nullopt;
        if (!c) {
            problem = "invalid \"line\" color";
            return false;
        }
        item.stroke = *c;
    }
    if (const Value* widthVal = xoj::json::find(obj, "lineWidth")) {
        if (!readJsonNumber(*widthVal, item.width)) {
            problem = "invalid \"lineWidth\"";
            return false;
        }
    }
    return true;
}

bool readCommonFields(const Object& obj, DrawingItem& item, std::string& problem) {
    if (const Value* idVal = xoj::json::find(obj, "id")) {
        const auto* s = std::get_if<std::string>(&idVal->data);
        if (!s || s->empty() || s->size() > Drawing::MAX_ID_BYTES || !isValidUtf8(*s)) {
            problem = "invalid \"id\"";
            return false;
        }
        item.id = *s;
    }
    const Value* matrixVal = xoj::json::find(obj, "matrix");
    const Value* clipVal = xoj::json::find(obj, "clip");
    if (!matrixVal && !clipVal) {
        return true;
    }
    auto place = std::make_shared<DrawingPlace>();
    if (matrixVal) {
        const auto* arr = std::get_if<Array>(&matrixVal->data);
        if (!arr || arr->size() != 6) {
            problem = "\"matrix\" must be 6 numbers";
            return false;
        }
        double m[6] = {};
        for (size_t i = 0; i < 6; ++i) {
            if (!readJsonNumber((*arr)[i], m[i])) {
                problem = "\"matrix\" must be 6 finite numbers";
                return false;
            }
        }
        place->matrix = {m[0], m[1], m[2], m[3], m[4], m[5]};
    }
    if (clipVal) {
        const auto* arr = std::get_if<Array>(&clipVal->data);
        if (!arr || arr->size() > Drawing::MAX_GROUP_DEPTH) {
            problem = "\"clip\" must be a list of at most 8 clips";
            return false;
        }
        place->clips.reserve(arr->size());
        for (const auto& entry: *arr) {
            const auto* nums = std::get_if<Array>(&entry.data);
            if (!nums || nums->size() != 10) {
                problem = "each clip must be 10 numbers";
                return false;
            }
            double v[10] = {};
            for (size_t i = 0; i < 10; ++i) {
                if (!readJsonNumber((*nums)[i], v[i])) {
                    problem = "clip entries must be finite numbers";
                    return false;
                }
            }
            place->clips.push_back({{v[0], v[1], v[2], v[3], v[4], v[5]}, {v[6], v[7], v[8], v[9]}});
        }
    }
    item.place = std::move(place);
    return true;
}

bool checkPieceTrust(const DrawingTextLine& piece, const XojFont& baseFont, PangoContext* textCtx, const Limits& limits,
                     std::string& problem) {
    const std::string_view trimmed = Drawing::trimLineEnd(piece.text);
    if (trimmed.empty()) {
        return true;
    }
    const XojFont& font = piece.font ? *piece.font : baseFont;
    // Guard against huge lines overflowing Pango's 32-bit coordinates before laying out directly
    if (static_cast<double>(trimmed.size()) * font.getSize() > 2.5e5) {
        const double k = 2.5e5 / (static_cast<double>(trimmed.size()) * font.getSize());
        auto smaller = Drawing::layoutLine(trimmed, XojFont(font.getName(), font.getSize() * k), piece.rtl, textCtx);
        if (PangoLayoutLine* line = pango_layout_get_line_readonly(smaller.get(), 0)) {
            PangoRectangle logical{};
            pango_layout_line_get_extents(line, nullptr, &logical);
            if (pango_units_to_double(logical.width) / k > Drawing::MAX_COORDINATE) {
                problem = "the text is too large to be laid out";
                return false;
            }
        }
    }
    const auto layout = Drawing::layoutLine(trimmed, font, piece.rtl, textCtx);
    if (pango_layout_get_line_count(layout.get()) != 1) {
        problem = "a line of text cannot contain a line break";
        return false;
    }
    if (pango_layout_get_unknown_glyphs_count(layout.get()) > 0) {
        problem = "missing glyph in available fonts";
        return false;
    }
    PangoLayoutLine* line = pango_layout_get_line_readonly(layout.get(), 0);
    PangoRectangle logical{};
    if (line) {
        pango_layout_line_get_extents(line, nullptr, &logical);
    }
    const double naturalWidth = pango_units_to_double(logical.width);
    if (naturalWidth == 0.0) {
        if (piece.width > 0.0) {
            problem = "text width does not match zero-width line";
            return false;
        }
        return true;
    }
    if (piece.width <= 0.0) {
        problem = "visible line of text has non-positive width";
        return false;
    }
    const double factor = piece.width / naturalWidth;
    const double delta = std::abs(piece.width - naturalWidth);
    if ((factor < limits.minTextStretch || factor > limits.maxTextStretch) &&
        delta > limits.maxShortTextDeltaEm * font.getSize()) {
        problem = "font metrics differ too much from stored text width";
        return false;
    }
    if (factor < Drawing::MIN_SCALE || factor > Drawing::MAX_SCALE) {
        problem = "a line of text is stretched too far";
        return false;
    }
    return true;
}

struct InflateGuard {
    z_stream& zs;
    bool active = false;
    ~InflateGuard() {
        if (active) {
            inflateEnd(&zs);
        }
    }
};

struct DeflateGuard {
    z_stream& zs;
    bool active = false;
    ~DeflateGuard() {
        if (active) {
            deflateEnd(&zs);
        }
    }
};

}  // namespace

Written toJson(const Drawing& drawing, std::string_view words, const Limits& limits) {
    Written result;
    if (!isValidUtf8(words)) {
        result.problem = "\"words\" must be valid UTF-8";
        return result;
    }
    if (words.size() > limits.maxTextBytes) {
        result.problem = "\"words\" has more than " + std::to_string(limits.maxTextBytes) + " bytes";
        return result;
    }

    Array itemsJson;
    size_t itemCount = 0;
    size_t totalSteps = 0;
    size_t totalGradients = 0;
    size_t totalTextBytes = 0;
    size_t totalTextLines = 0;
    size_t totalImageBytes = 0;
    size_t totalImagePixels = 0;
    std::set<uint64_t> seenImageIds;

    const auto& items = drawing.items();
    itemsJson.reserve(items.size());

    for (size_t i = 0; i < items.size(); ++i) {
        const DrawingItem& item = items[i];
        if (item.place && item.place->hidden) {
            continue;
        }
        if (++itemCount > limits.drawing.items) {
            result.problem = "a drawing has at most " + std::to_string(limits.drawing.items) + " items";
            return result;
        }

        Object obj;
        switch (item.type) {
            case DrawingItem::Type::Path:
                obj.push_back({"type", Value{std::string("path")}});
                break;
            case DrawingItem::Type::Ellipse:
                obj.push_back({"type", Value{std::string("ellipse")}});
                break;
            case DrawingItem::Type::Text:
                obj.push_back({"type", Value{std::string("text")}});
                break;
            case DrawingItem::Type::Image:
                obj.push_back({"type", Value{std::string("image")}});
                break;
        }

        if (!item.id.empty()) {
            obj.push_back({"id", Value{item.id}});
        }
        if (item.place) {
            if (!isIdentity(item.place->matrix)) {
                const auto& m = item.place->matrix;
                obj.push_back({"matrix", Value{Array{jsonNumber(m.xx), jsonNumber(m.yx), jsonNumber(m.xy),
                                                     jsonNumber(m.yy), jsonNumber(m.x0), jsonNumber(m.y0)}}});
            }
            if (!item.place->clips.empty()) {
                if (item.place->clips.size() > Drawing::MAX_GROUP_DEPTH) {
                    result.problem = "groups go at most 8 deep";
                    return result;
                }
                Array clips;
                clips.reserve(item.place->clips.size());
                for (const auto& c: item.place->clips) {
                    const auto& m = c.matrix;
                    clips.push_back(Value{Array{jsonNumber(m.xx), jsonNumber(m.yx), jsonNumber(m.xy), jsonNumber(m.yy),
                                                jsonNumber(m.x0), jsonNumber(m.y0), jsonNumber(c.box.x),
                                                jsonNumber(c.box.y), jsonNumber(c.box.width),
                                                jsonNumber(c.box.height)}});
                }
                obj.push_back({"clip", Value{std::move(clips)}});
            }
        }

        switch (item.type) {
            case DrawingItem::Type::Path:
                totalSteps += item.path.size();
                if (totalSteps > limits.drawing.steps) {
                    result.problem = "the paths of a drawing have at most " + std::to_string(limits.drawing.steps) +
                                     " steps together";
                    return result;
                }
                obj.push_back({"d", Value{formatPath(item.path)}});
                if (item.stroke) {
                    obj.push_back({"line", Value{formatColor(*item.stroke)}});
                    obj.push_back({"lineWidth", jsonNumber(item.width)});
                }
                if (item.gradient) {
                    if (++totalGradients > limits.drawing.gradients) {
                        result.problem = "a drawing has at most " + std::to_string(limits.drawing.gradients) +
                                         " items with a gradient";
                        return result;
                    }
                    obj.push_back({"fill", makeGradientJson(*item.gradient)});
                } else if (item.fill) {
                    obj.push_back({"fill", Value{formatColor(*item.fill)}});
                }
                break;

            case DrawingItem::Type::Ellipse:
                obj.push_back({"x", jsonNumber(item.box.x)});
                obj.push_back({"y", jsonNumber(item.box.y)});
                obj.push_back({"width", jsonNumber(item.box.width)});
                obj.push_back({"height", jsonNumber(item.box.height)});
                if (item.stroke) {
                    obj.push_back({"line", Value{formatColor(*item.stroke)}});
                    obj.push_back({"lineWidth", jsonNumber(item.width)});
                }
                if (item.gradient) {
                    if (++totalGradients > limits.drawing.gradients) {
                        result.problem = "a drawing has at most " + std::to_string(limits.drawing.gradients) +
                                         " items with a gradient";
                        return result;
                    }
                    obj.push_back({"fill", makeGradientJson(*item.gradient)});
                } else if (item.fill) {
                    obj.push_back({"fill", Value{formatColor(*item.fill)}});
                }
                break;

            case DrawingItem::Type::Text: {
                obj.push_back({"font", makeFontJson(item.font)});
                obj.push_back({"fill", Value{formatColor(*item.fill)}});
                if (item.lines.size() > limits.drawing.textLines ||
                    totalTextLines > limits.drawing.textLines - item.lines.size()) {
                    result.problem = "more than " + std::to_string(limits.drawing.textLines) + " lines of text";
                    return result;
                }
                totalTextLines += item.lines.size();
                Array linesJson;
                linesJson.reserve(item.lines.size());
                for (const auto& piece: item.lines) {
                    totalTextBytes += piece.text.size();
                    if (totalTextBytes > limits.maxTextBytes) {
                        result.problem = "the texts of a drawing have at most " + std::to_string(limits.maxTextBytes) +
                                         " bytes together";
                        return result;
                    }
                    Array entry;
                    entry.reserve(piece.rtl || piece.font || piece.fill ? 5 : 4);
                    entry.push_back(Value{piece.text});
                    entry.push_back(jsonNumber(piece.x));
                    entry.push_back(jsonNumber(piece.y));
                    entry.push_back(jsonNumber(piece.width));
                    if (piece.rtl || piece.font || piece.fill) {
                        Object opts;
                        if (piece.rtl) {
                            opts.push_back({"rtl", Value{true}});
                        }
                        if (piece.font) {
                            opts.push_back({"font", makeFontJson(*piece.font)});
                        }
                        if (piece.fill) {
                            opts.push_back({"fill", Value{formatColor(*piece.fill)}});
                        }
                        entry.push_back(Value{std::move(opts)});
                    }
                    linesJson.push_back(Value{std::move(entry)});
                }
                obj.push_back({"lines", Value{std::move(linesJson)}});
                break;
            }

            case DrawingItem::Type::Image: {
                if (!item.image || item.image->empty()) {
                    result.problem = "there are no bytes of a picture";
                    return result;
                }
                if (item.image->size() > limits.drawing.imageBytes ||
                    totalImageBytes > limits.drawing.imageBytes - item.image->size()) {
                    result.problem = "the picture files of a drawing are larger than " +
                                     std::to_string(std::max<size_t>(1, limits.drawing.imageBytes >> 20)) + " MiB";
                    return result;
                }
                totalImageBytes += item.image->size();
                if (cairo_surface_t* surf = drawing.imageOf(i)) {
                    const uint64_t imgId = drawing.imageIdOf(i);
                    if (imgId == 0 || seenImageIds.insert(imgId).second) {
                        const size_t px = static_cast<size_t>(cairo_image_surface_get_width(surf)) *
                                          static_cast<size_t>(cairo_image_surface_get_height(surf));
                        if (px > limits.drawing.imagePixels || totalImagePixels > limits.drawing.imagePixels - px) {
                            result.problem = "the pictures of a drawing have more than " +
                                             std::to_string(std::max<size_t>(1, limits.drawing.imagePixels >> 20)) +
                                             " megapixels together";
                            return result;
                        }
                        totalImagePixels += px;
                    }
                }
                obj.push_back({"x", jsonNumber(item.box.x)});
                obj.push_back({"y", jsonNumber(item.box.y)});
                obj.push_back({"width", jsonNumber(item.box.width)});
                obj.push_back({"height", jsonNumber(item.box.height)});
                obj.push_back({"data", Value{encodeBase64(*item.image)}});
                break;
            }
        }
        itemsJson.push_back(Value{std::move(obj)});
    }

    Object rootObj;
    rootObj.push_back({"items", Value{std::move(itemsJson)}});
    if (!words.empty()) {
        rootObj.push_back({"words", Value{std::string(words)}});
    }
    const Value root{std::move(rootObj)};

    if (countJsonValues(root) > limits.maxJsonValues) {
        result.problem = "the drawing has more than " + std::to_string(limits.maxJsonValues) + " JSON values";
        return result;
    }

    auto written = xoj::json::write(root);
    if (!written) {
        result.problem = "the drawing could not be written as JSON";
        return result;
    }
    if (written->size() > limits.maxJsonBytes) {
        result.problem = "the drawing is larger than " + std::to_string(limits.maxJsonBytes) + " bytes as JSON";
        return result;
    }
    result.bytes = std::move(*written);
    return result;
}

ReadResult fromJson(std::string_view json, const Limits& limits) {
    ReadResult result;
    result.unpackedBytes = json.size();
    if (json.size() > limits.maxJsonBytes) {
        result.problem = "the drawing JSON is larger than " + std::to_string(limits.maxJsonBytes) + " bytes";
        return result;
    }

    std::string parseError;
    const auto parsed = xoj::json::parse(json, &parseError,
                                         {.values = limits.maxJsonValues, .depth = xoj::json::MAX_DEPTH},
                                         &result.jsonValues);
    if (!parsed) {
        result.problem = parseError;
        return result;
    }

    const auto* rootObj = std::get_if<Object>(&parsed->data);
    if (!rootObj) {
        result.problem = "a drawing must be a JSON object";
        return result;
    }
    if (!checkAllowedKeys(*rootObj, {"items", "words"}, result.problem)) {
        return result;
    }

    const Value* itemsVal = xoj::json::find(*rootObj, "items");
    const auto* itemsArr = itemsVal ? std::get_if<Array>(&itemsVal->data) : nullptr;
    if (!itemsArr) {
        result.problem = "a drawing needs an \"items\" array";
        return result;
    }

    // Parse "words" first so it stays available if an item is unknown or a font fails
    if (const Value* wordsVal = xoj::json::find(*rootObj, "words")) {
        const auto* wordsStr = std::get_if<std::string>(&wordsVal->data);
        if (!wordsStr || !isValidUtf8(*wordsStr) || wordsStr->size() > limits.maxTextBytes) {
            result.problem = "invalid \"words\"";
            return result;
        }
        result.words = *wordsStr;
        result.hasWords = true;
    }

    if (itemsArr->size() > limits.drawing.items) {
        result.problem = "a drawing has at most " + std::to_string(limits.drawing.items) + " items";
        return result;
    }

    std::vector<DrawingItem> items;
    items.reserve(itemsArr->size());
    size_t totalSteps = 0;
    size_t totalGradients = 0;
    size_t totalTextBytes = 0;
    size_t totalTextLines = 0;
    size_t totalImageBytes = 0;
    std::map<std::string, std::shared_ptr<const std::string>> uniqueImages;
    xoj::util::GObjectSPtr<PangoContext> textCtx;

    for (size_t i = 0; i < itemsArr->size(); ++i) {
        const auto* obj = std::get_if<Object>(&(*itemsArr)[i].data);
        if (!obj) {
            result.problem = "item " + std::to_string(i) + " must be an object";
            return result;
        }
        const Value* typeVal = xoj::json::find(*obj, "type");
        const auto* typeStr = typeVal ? std::get_if<std::string>(&typeVal->data) : nullptr;
        if (!typeStr) {
            result.problem = "item " + std::to_string(i) + " needs a \"type\"";
            return result;
        }

        DrawingItem item;
        if (*typeStr == "path") {
            item.type = DrawingItem::Type::Path;
            if (!checkAllowedKeys(*obj, {"type", "id", "matrix", "clip", "d", "line", "lineWidth", "fill"},
                                  result.problem)) {
                return result;
            }
            if (!readCommonFields(*obj, item, result.problem) || !readStrokeFields(*obj, item, result.problem)) {
                return result;
            }
            const Value* dVal = xoj::json::find(*obj, "d");
            const auto* dStr = dVal ? std::get_if<std::string>(&dVal->data) : nullptr;
            if (!dStr) {
                result.problem = "a path needs \"d\"";
                return result;
            }
            if (!parsePath(*dStr, limits.drawing.steps, totalSteps, item.path, result.problem)) {
                return result;
            }
            if (const Value* fillVal = xoj::json::find(*obj, "fill")) {
                if (!readFillField(*fillVal, item.fill, item.gradient, limits.drawing.gradients, totalGradients,
                                   result.problem)) {
                    return result;
                }
            }
        } else if (*typeStr == "ellipse") {
            item.type = DrawingItem::Type::Ellipse;
            if (!checkAllowedKeys(*obj,
                                  {"type", "id", "matrix", "clip", "x", "y", "width", "height", "line", "lineWidth",
                                   "fill"},
                                  result.problem)) {
                return result;
            }
            if (!readCommonFields(*obj, item, result.problem) || !readStrokeFields(*obj, item, result.problem) ||
                !readRequiredNumber(*obj, "x", item.box.x, result.problem) ||
                !readRequiredNumber(*obj, "y", item.box.y, result.problem) ||
                !readRequiredNumber(*obj, "width", item.box.width, result.problem) ||
                !readRequiredNumber(*obj, "height", item.box.height, result.problem)) {
                return result;
            }
            if (const Value* fillVal = xoj::json::find(*obj, "fill")) {
                if (!readFillField(*fillVal, item.fill, item.gradient, limits.drawing.gradients, totalGradients,
                                   result.problem)) {
                    return result;
                }
            }
        } else if (*typeStr == "text") {
            item.type = DrawingItem::Type::Text;
            if (!checkAllowedKeys(*obj, {"type", "id", "matrix", "clip", "font", "fill", "lines"}, result.problem)) {
                return result;
            }
            if (!readCommonFields(*obj, item, result.problem)) {
                return result;
            }
            const Value* fontVal = xoj::json::find(*obj, "font");
            if (!fontVal || !readFontArray(*fontVal, item.font, result.problem)) {
                return result;
            }
            const Value* fillVal = xoj::json::find(*obj, "fill");
            const auto* fillStr = fillVal ? std::get_if<std::string>(&fillVal->data) : nullptr;
            const auto fillColor = fillStr ? parseColor(*fillStr) : std::nullopt;
            if (!fillColor) {
                result.problem = "a text needs a valid \"fill\" color";
                return result;
            }
            item.fill = *fillColor;
            const Value* linesVal = xoj::json::find(*obj, "lines");
            const auto* linesArr = linesVal ? std::get_if<Array>(&linesVal->data) : nullptr;
            if (!linesArr) {
                result.problem = "a text needs \"lines\"";
                return result;
            }
            if (linesArr->size() > limits.drawing.textLines ||
                totalTextLines > limits.drawing.textLines - linesArr->size()) {
                result.problem = "more than " + std::to_string(limits.drawing.textLines) + " lines of text";
                return result;
            }
            totalTextLines += linesArr->size();
            item.lines.reserve(linesArr->size());
            if (!textCtx) {
                textCtx = Drawing::createTextContext();
            }
            for (const auto& lineVal: *linesArr) {
                const auto* lineArr = std::get_if<Array>(&lineVal.data);
                if (!lineArr || (lineArr->size() != 4 && lineArr->size() != 5)) {
                    result.problem = "each text line must be [words, x, y, width] or [words, x, y, width, options]";
                    return result;
                }
                const auto* wordsStr = std::get_if<std::string>(&(*lineArr)[0].data);
                if (!wordsStr || !isValidUtf8(*wordsStr)) {
                    result.problem = "text line words must be valid UTF-8";
                    return result;
                }
                if (wordsStr->size() > limits.maxTextBytes || totalTextBytes > limits.maxTextBytes - wordsStr->size()) {
                    result.problem = "the texts of a drawing have at most " + std::to_string(limits.maxTextBytes) +
                                     " bytes together";
                    return result;
                }
                totalTextBytes += wordsStr->size();

                DrawingTextLine piece;
                piece.text = *wordsStr;
                if (!readJsonNumber((*lineArr)[1], piece.x) || !readJsonNumber((*lineArr)[2], piece.y) ||
                    !readJsonNumber((*lineArr)[3], piece.width)) {
                    result.problem = "text line coordinates must be finite numbers";
                    return result;
                }
                if (!isWithin(piece.x) || !isWithin(piece.y) ||
                    !(piece.width >= 0 && piece.width <= Drawing::MAX_COORDINATE) || !isWithin(piece.x + piece.width)) {
                    result.problem = "text line coordinates out of range";
                    return result;
                }
                if (lineArr->size() == 5) {
                    const auto* opts = std::get_if<Object>(&(*lineArr)[4].data);
                    if (!opts || !checkAllowedKeys(*opts, {"rtl", "font", "fill"}, result.problem)) {
                        if (!opts) {
                            result.problem = "text line options must be an object";
                        }
                        return result;
                    }
                    if (const Value* rtlVal = xoj::json::find(*opts, "rtl")) {
                        const auto* rtl = std::get_if<bool>(&rtlVal->data);
                        if (!rtl) {
                            result.problem = "\"rtl\" must be a boolean";
                            return result;
                        }
                        piece.rtl = *rtl;
                    }
                    if (const Value* pieceFontVal = xoj::json::find(*opts, "font")) {
                        XojFont pieceFont;
                        if (!readFontArray(*pieceFontVal, pieceFont, result.problem)) {
                            return result;
                        }
                        piece.font = std::move(pieceFont);
                    }
                    if (const Value* pieceFillVal = xoj::json::find(*opts, "fill")) {
                        const auto* pfStr = std::get_if<std::string>(&pieceFillVal->data);
                        const auto pfCol = pfStr ? parseColor(*pfStr) : std::nullopt;
                        if (!pfCol) {
                            result.problem = "invalid line \"fill\" color";
                            return result;
                        }
                        piece.fill = *pfCol;
                    }
                }
                if (!checkPieceTrust(piece, item.font, textCtx.get(), limits, result.problem)) {
                    return result;
                }
                item.lines.push_back(std::move(piece));
            }
        } else if (*typeStr == "image") {
            item.type = DrawingItem::Type::Image;
            if (!checkAllowedKeys(*obj, {"type", "id", "matrix", "clip", "x", "y", "width", "height", "data"},
                                  result.problem)) {
                return result;
            }
            if (!readCommonFields(*obj, item, result.problem) ||
                !readRequiredNumber(*obj, "x", item.box.x, result.problem) ||
                !readRequiredNumber(*obj, "y", item.box.y, result.problem) ||
                !readRequiredNumber(*obj, "width", item.box.width, result.problem) ||
                !readRequiredNumber(*obj, "height", item.box.height, result.problem)) {
                return result;
            }
            const Value* dataVal = xoj::json::find(*obj, "data");
            const auto* dataStr = dataVal ? std::get_if<std::string>(&dataVal->data) : nullptr;
            if (!dataStr) {
                result.problem = "an image needs \"data\"";
                return result;
            }
            std::string decoded;
            if (!decodeBase64Strict(*dataStr, limits.drawing.imageBytes - totalImageBytes, decoded)) {
                result.problem = "invalid or too large image \"data\"";
                return result;
            }
            totalImageBytes += decoded.size();
            auto [it, inserted] = uniqueImages.try_emplace(decoded, nullptr);
            if (inserted) {
                it->second = std::make_shared<const std::string>(std::move(decoded));
            }
            item.image = it->second;
        } else {
            result.problem = "unknown item type \"" + *typeStr + "\"";
            return result;
        }

        items.push_back(std::move(item));
    }

    Drawing::Problem makeProblem;
    auto drawing = Drawing::make(std::move(items), makeProblem, limits.drawing);
    if (!drawing) {
        result.problem = makeProblem.what;
        return result;
    }
    result.drawing = std::move(drawing);
    result.hasWords = true;
    return result;
}

Written pack(const Drawing& drawing, std::string_view words, const Limits& limits) {
    Written json = toJson(drawing, words, limits);
    if (!json) {
        return json;
    }
    z_stream zs{};
    if (deflateInit(&zs, Z_DEFAULT_COMPRESSION) != Z_OK) {
        return {{}, "zlib deflateInit failed"};
    }
    DeflateGuard guard{zs, true};
    Written out;
    out.bytes.reserve(std::min<size_t>(json.bytes.size(), 4096));
    const auto* input = reinterpret_cast<const Bytef*>(json.bytes.data());
    size_t offset = 0;
    char buf[ZLIB_CHUNK];
    while (true) {
        if (zs.avail_in == 0 && offset < json.bytes.size()) {
            const auto step = static_cast<uInt>(std::min<size_t>(json.bytes.size() - offset, 0x40000000U));
            zs.next_in = const_cast<Bytef*>(input + offset);
            zs.avail_in = step;
            offset += step;
        }
        const int flush = (offset == json.bytes.size()) ? Z_FINISH : Z_NO_FLUSH;
        zs.next_out = reinterpret_cast<Bytef*>(buf);
        zs.avail_out = static_cast<uInt>(sizeof(buf));
        const int ret = deflate(&zs, flush);
        if (ret != Z_OK && ret != Z_STREAM_END) {
            return {{}, "zlib deflate failed"};
        }
        const size_t produced = sizeof(buf) - zs.avail_out;
        out.bytes.append(buf, produced);
        if (ret == Z_STREAM_END) {
            break;
        }
    }
    return out;
}

ReadResult unpack(std::string_view packed, const Limits& limits) {
    ReadResult result;
    if (packed.empty()) {
        result.problem = "empty packed drawing";
        return result;
    }
    if (limits.maxJsonBytes <= static_cast<size_t>(-1) - MAX_ZLIB_OVERHEAD &&
        packed.size() > limits.maxJsonBytes + MAX_ZLIB_OVERHEAD) {
        result.problem = "packed drawing is too large";
        return result;
    }

    z_stream zs{};
    if (inflateInit(&zs) != Z_OK) {
        result.problem = "zlib inflateInit failed";
        return result;
    }
    InflateGuard guard{zs, true};

    std::string unpacked;
    unpacked.reserve(std::min<size_t>(limits.maxJsonBytes, std::max<size_t>(256, packed.size() * 4)));
    const auto* input = reinterpret_cast<const Bytef*>(packed.data());
    size_t offset = 0;
    char buf[ZLIB_CHUNK];
    while (true) {
        if (zs.avail_in == 0 && offset < packed.size()) {
            const auto step = static_cast<uInt>(std::min<size_t>(packed.size() - offset, 0x40000000U));
            zs.next_in = const_cast<Bytef*>(input + offset);
            zs.avail_in = step;
            offset += step;
        }
        const size_t room = (limits.maxJsonBytes == static_cast<size_t>(-1)) ?
                                    sizeof(buf) :
                                    (limits.maxJsonBytes - unpacked.size() + 1);
        const auto outStep = static_cast<uInt>(std::min<size_t>(sizeof(buf), room));
        zs.next_out = reinterpret_cast<Bytef*>(buf);
        zs.avail_out = outStep;
        const int ret = inflate(&zs, Z_NO_FLUSH);
        const size_t produced = outStep - zs.avail_out;
        if (unpacked.size() + produced > limits.maxJsonBytes) {
            result.unpackedBytes = unpacked.size() + produced;
            result.problem = "unpacked drawing is larger than " + std::to_string(limits.maxJsonBytes) + " bytes";
            return result;
        }
        unpacked.append(buf, produced);
        if (ret == Z_STREAM_END) {
            if (zs.avail_in != 0 || offset != packed.size()) {
                result.unpackedBytes = unpacked.size();
                result.problem = "trailing bytes after packed drawing";
                return result;
            }
            break;
        }
        if (ret != Z_OK) {
            result.unpackedBytes = unpacked.size();
            result.problem = "damaged packed drawing";
            return result;
        }
        if (zs.avail_in == 0 && offset == packed.size() && produced == 0) {
            result.unpackedBytes = unpacked.size();
            result.problem = "truncated packed drawing";
            return result;
        }
    }
    return fromJson(unpacked, limits);
}

std::optional<std::string> writeIntoPng(std::string_view png, const Drawing& drawing, std::string_view words,
                                        std::string& problem, const Limits& limits) {
    Written packed = pack(drawing, words, limits);
    if (!packed) {
        problem = std::move(packed.problem);
        return std::nullopt;
    }
    auto out = xoj::png::insertChunk(png, CHUNK_NAME, packed.bytes);
    if (!out) {
        problem = "the PNG file could not take the drawing chunk";
        return std::nullopt;
    }
    problem.clear();
    return out;
}

ReadResult readFromPng(std::string_view png, const Limits& limits) {
    const auto chunk = xoj::png::findChunk(png, CHUNK_NAME);
    if (!chunk) {
        ReadResult res;
        res.problem = "no valid drawing chunk in PNG";
        return res;
    }
    return unpack(*chunk, limits);
}

}  // namespace xoj::drawing
