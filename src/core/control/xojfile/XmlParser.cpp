#include "control/xojfile/XmlParser.h"

#include <algorithm>     // for all_of, find
#include <cctype>        // for isspace
#include <charconv>      // for from_chars
#include <cmath>         // for isfinite
#include <cstddef>       // for size_t
#include <cstdint>       // for uint64_t
#include <cstring>       // for strlen
#include <memory>        // for make_unique
#include <optional>      // for optional, nullopt
#include <ranges>        // for all_of, reverse_view
#include <stdexcept>     // for domain_error
#include <string>        // for stod, string
#include <string_view>   // for string_view
#include <system_error>  // for errc
#include <utility>       // for exchange, move
#include <vector>        // for vector

#include <glib.h>        // for GMarkupParseContext, g_warning...
#include <glibconfig.h>  // for gsize

#include "control/xojfile/DocumentBuilderInterface.h"  // for DocumentBuilderInterface
#include "control/xojfile/XmlAttrs.h"                  // for XmlAttrs
#include "control/xojfile/XmlParserHelper.h"           // for getAttrib...
#include "control/xojfile/XmlTags.h"                   // for XmlTags
#include "model/PageType.h"                            // for PageType
#include "model/Point.h"                               // for Point
#include "model/Shape.h"                               // for Shape
#include "model/ShapeGeometry.h"                       // for Frame
#include "model/ShapeTypes.h"                          // for ShapeKind
#include "model/Stroke.h"                              // for StrokeTool, StrokeCapStyle
#include "model/TextAlignment.h"                       // for TextAlignment
#include "util/Assert.h"                               // for xoj_assert
#include "util/Color.h"                                // for Color
#include "util/EnumIndexedArray.h"                     // for EnumIndexedArray
#include "util/Matrix.h"                               // for Matrix
#include "util/Size.h"                                 // for Size
#include "util/StringUtils.h"                          // for ellipsize
#include "util/i18n.h"                                 // for FS, _F, _
#include "util/utf8_view.h"                            // for xoj::util::utf8

#include "filesystem.h"  // for path


static constexpr auto& TAG_NAMES = xoj::xml_tags::NAMES;
using TagType = xoj::xml_tags::Type;


static auto isAllWhitespace(std::string_view string) -> bool {
    return std::ranges::all_of(string, [](unsigned char ch) -> bool { return std::isspace(ch); });
}

/**
 * Attempt parsing a double and print parsing error warnings
 *
 * Skips any leading whitespace, and reads a double from a string. When the end
 * of the string is reached before a value was parsed, the function returns
 * false. If a parsing error occured, the function prints an error message and
 * returns false.
 *
 * When available, we use std::from_chars, because it is about 10x faster than
 * streams and about 5x faster than g_ascii_strtod.
 *
 * @param it    Pointer to the beginning of the string, modified to point to the
 *              first unparsed character
 * @param end   Pointer to one character past the end of the string
 * @param value Output parameter for the parsed value
 * @return True if parsing was successful, false if no text is left in string or
 *         an error occured
 */
static auto parseDouble(const char*& it, const char* end, double& value) -> bool {
    // Skip any leading whitespace
    while (it != end && (*it == ' ' || *it == '\n')) {
        ++it;
    }

    // Return false if reached end of string
    if (it == end) {
        return false;
    }

    try {
        value = XmlParserHelper::parseNumeric<double>(it, end);
        return true;
    } catch (const std::domain_error& e) {
        g_warning("XML parser: Error parsing a double:\n"
                  "\"%s\"\n"
                  "Remaining string: \"%s\"",
                  e.what(), StringUtils::ellipsize(std::string_view{it, end}).c_str());
        return false;
    }
}

static auto parseHexId(const XmlParserHelper::AttributeMap& attributeMap,
                       std::u8string_view name = xoj::xml_attrs::ID_STR) -> ShapeId {
    if (const auto idSV = XmlParserHelper::getAttrib<std::string_view>(name, attributeMap)) {
        uint64_t val = 0;
        auto [ptr, ec] = std::from_chars(idSV->data(), idSV->data() + idSV->size(), val, 16);
        if (ec == std::errc{} && ptr == idSV->data() + idSV->size()) {
            return val;
        }
    }
    return 0;
}

static auto getMatrix(const XmlParserHelper::AttributeMap& attributeMap) -> std::optional<xoj::util::Matrix> {
    const auto sv = XmlParserHelper::getAttrib<std::string_view>(xoj::xml_attrs::MATRIX_STR, attributeMap);
    if (!sv) {
        return std::nullopt;
    }
    auto it = sv->data();
    auto end = sv->data() + sv->size();

    xoj::util::Matrix m;
    bool success = parseDouble(it, end, m.xx) && parseDouble(it, end, m.yx) && parseDouble(it, end, m.xy) &&
                   parseDouble(it, end, m.yy) && parseDouble(it, end, m.shift.x) && parseDouble(it, end, m.shift.y);
    return success ? std::make_optional(m) : std::nullopt;
}

static auto getNaturalSize(const XmlParserHelper::AttributeMap& attributeMap)
        -> std::optional<xoj::util::Size<double>> {
    const auto sv = XmlParserHelper::getAttrib<std::string_view>(xoj::xml_attrs::NATURAL_SIZE_STR, attributeMap);
    if (!sv) {
        return std::nullopt;
    }
    auto it = sv->data();
    auto end = sv->data() + sv->size();

    xoj::util::Size<double> s;
    bool success = parseDouble(it, end, s.width) && parseDouble(it, end, s.height);
    return success ? std::make_optional(s) : std::nullopt;
}

namespace {
namespace attrs = xoj::xml_attrs;

constexpr const char8_t* XOURNAL_ATTRIBUTES[] = {attrs::CREATOR_STR, attrs::VERSION_STR, attrs::FILEVERSION_STR};
constexpr const char8_t* MRWRITER_ATTRIBUTES[] = {attrs::VERSION_STR};
constexpr const char8_t* PAGE_ATTRIBUTES[] = {attrs::WIDTH_STR, attrs::HEIGHT_STR};
constexpr const char8_t* AUDIO_ATTRIBUTES[] = {attrs::AUDIO_FILENAME_STR};
constexpr const char8_t* BACKGROUND_ATTRIBUTES[] = {attrs::NAME_STR,     attrs::TYPE_STR,       attrs::STYLE_STR,
                                                    attrs::CONFIG_STR,   attrs::COLOR_STR,      attrs::DOMAIN_STR,
                                                    attrs::FILENAME_STR, attrs::PAGE_NUMBER_STR};
constexpr const char8_t* LAYER_ATTRIBUTES[] = {attrs::NAME_STR};
constexpr const char8_t* TIMESTAMP_ATTRIBUTES[] = {attrs::AUDIO_FILENAME_STR, attrs::TIMESTAMP_STR};
constexpr const char8_t* STROKE_ATTRIBUTES[] = {
        attrs::TOOL_STR,     attrs::COLOR_STR, attrs::WIDTH_STR,          attrs::PRESSURES_STR, attrs::FILL_STR,
        attrs::CAPSTYLE_STR, attrs::STYLE_STR, attrs::AUDIO_FILENAME_STR, attrs::TIMESTAMP_STR, attrs::URL_STR};
constexpr const char8_t* TEXT_ATTRIBUTES[] = {
        attrs::FONT_STR,    attrs::SIZE_STR,           attrs::COLOR_STR,     attrs::WRAP_STR,    attrs::ALIGN_STR,
        attrs::JUSTIFY_STR, attrs::STYLES_STR,         attrs::MATRIX_STR,    attrs::X_COORD_STR, attrs::Y_COORD_STR,
        attrs::ID_STR,      attrs::AUDIO_FILENAME_STR, attrs::TIMESTAMP_STR, attrs::URL_STR};
constexpr const char8_t* IMAGE_ATTRIBUTES[] = {attrs::NATURAL_SIZE_STR, attrs::ID_STR,      attrs::MATRIX_STR,
                                               attrs::LEFT_POS_STR,     attrs::TOP_POS_STR, attrs::RIGHT_POS_STR,
                                               attrs::BOTTOM_POS_STR,   attrs::URL_STR};
constexpr const char8_t* TEXIMAGE_ATTRIBUTES[] = {
        attrs::TEXT_STR,     attrs::COLOR_STR,   attrs::ID_STR,        attrs::MATRIX_STR,     attrs::NATURAL_SIZE_STR,
        attrs::LEFT_POS_STR, attrs::TOP_POS_STR, attrs::RIGHT_POS_STR, attrs::BOTTOM_POS_STR, attrs::URL_STR};
constexpr const char8_t* LINK_ATTRIBUTES[] = {attrs::ALIGN_STR,   attrs::FONT_STR,   attrs::SIZE_STR,
                                              attrs::COLOR_STR,   attrs::URL_STR,    attrs::MATRIX_STR,
                                              attrs::X_COORD_STR, attrs::Y_COORD_STR};
constexpr const char8_t* ATTACHMENT_ATTRIBUTES[] = {attrs::PATH_STR};
constexpr const char8_t* SHAPE_ATTRIBUTES[] = {attrs::KIND_STR,       attrs::ID_STR,
                                               attrs::COLOR_STR,      attrs::WIDTH_STR,
                                               attrs::STYLE_STR,      attrs::FILL_STR,
                                               attrs::CORNERS_STR,    attrs::PATH_STR,
                                               attrs::OPACITY_STR,    attrs::HEADS_STR,
                                               attrs::X_COORD_STR,    attrs::Y_COORD_STR,
                                               attrs::W_STR,          attrs::H_STR,
                                               attrs::ANGLE_STR,      attrs::START_STR,
                                               attrs::END_STR,        attrs::START_ANCHOR_STR,
                                               attrs::END_ANCHOR_STR, attrs::AUDIO_FILENAME_STR,
                                               attrs::TIMESTAMP_STR,  attrs::URL_STR};
constexpr const char8_t* LABEL_ATTRIBUTES[] = {attrs::FONT_STR, attrs::SIZE_STR, attrs::COLOR_STR, attrs::ALIGN_STR,
                                               attrs::STYLES_STR};

/// The tags which stand for something that keeps unknown attributes
constexpr bool keepsExtras(TagType tag) {
    switch (tag) {
        case TagType::XOURNAL:
        case TagType::PAGE:
        case TagType::BACKGROUND:
        case TagType::LAYER:
        case TagType::STROKE:
        case TagType::TEXT:
        case TagType::IMAGE:
        case TagType::TEXIMAGE:
        case TagType::LINK:
        case TagType::SHAPE:
        case TagType::LABEL:
            return true;
        default:
            return false;
    }
}
}  // namespace

auto XmlParser::knownAttributes(TagType tag) -> std::span<const char8_t* const> {
    switch (tag) {
        case TagType::XOURNAL:
            return XOURNAL_ATTRIBUTES;
        case TagType::MRWRITER:
            return MRWRITER_ATTRIBUTES;
        case TagType::PAGE:
            return PAGE_ATTRIBUTES;
        case TagType::AUDIO:
            return AUDIO_ATTRIBUTES;
        case TagType::BACKGROUND:
            return BACKGROUND_ATTRIBUTES;
        case TagType::LAYER:
            return LAYER_ATTRIBUTES;
        case TagType::TIMESTAMP:
            return TIMESTAMP_ATTRIBUTES;
        case TagType::STROKE:
            return STROKE_ATTRIBUTES;
        case TagType::TEXT:
            return TEXT_ATTRIBUTES;
        case TagType::IMAGE:
            return IMAGE_ATTRIBUTES;
        case TagType::TEXIMAGE:
            return TEXIMAGE_ATTRIBUTES;
        case TagType::LINK:
            return LINK_ATTRIBUTES;
        case TagType::ATTACHMENT:
            return ATTACHMENT_ATTRIBUTES;
        case TagType::SHAPE:
            return SHAPE_ATTRIBUTES;
        case TagType::LABEL:
            return LABEL_ATTRIBUTES;
        default:
            return {};
    }
}

auto XmlParser::collectExtras(TagType tag, const char** names, const char** values) -> xoj::Extras {
    const auto known = knownAttributes(tag);
    xoj::Extras::List list;
    bool dropped = false;
    for (; *names; ++names, ++values) {
        if (XmlParserHelper::isKnownAttribute(*names, known)) {
            continue;
        }
        const std::string_view name = *names;
        if (const auto it = std::ranges::find(list, name, &xoj::Extras::List::value_type::first); it != list.end()) {
            // As for the known ones, the first of a name counts
            if (it->second != *values && !std::exchange(this->extrasRepeated, true)) {
                this->builder.logError(FS(_F("The file has two different values for \"{1}\" in one place. The second "
                                             "one was left out: save under another name to keep the file as it is.") %
                                          std::string(name)));
            }
            continue;
        }
        const size_t length = name.size() + std::strlen(*values);
        if (list.size() >= xoj::Extras::MAX_COUNT || name.size() > xoj::Extras::MAX_NAME_BYTES ||
            length - name.size() > xoj::Extras::MAX_VALUE_BYTES ||
            this->extrasSize + length > xoj::Extras::MAX_BYTES_PER_DOCUMENT) {
            dropped = true;
            continue;
        }
        this->extrasSize += length;
        list.emplace_back(name, *values);
    }
    if (dropped && !this->extrasDropped) {
        this->extrasDropped = true;  // Said once: a file can hold a million of them
        this->builder.logError(_("The file holds more data unknown to this version than can be kept. Some of it was "
                                 "left out: save under another name to keep the file as it is."));
    }
    return xoj::Extras(std::move(list));
}

void XmlParser::parserStartElement(GMarkupParseContext* context, const gchar* elementName, const gchar** attributeNames,
                                   const gchar** attributeValues, gpointer userdata, GError** error) {
    auto self = static_cast<XmlParser*>(userdata);
    xoj_assert(self);

    const auto tagType = self->getTagType(elementName | xoj::util::utf8);

    // Check for unknown tags
    if (tagType == TagType::UNKNOWN) {
        if (self->lastValidTag == TagType::SHAPE) {
            // Shapes may get more children in later versions of the format: skip them silently
            g_debug("XML parser: ignoring unknown tag %s under shape", elementName);
        } else if (!self->lastValidTag) {
            if (!self->hierarchy.empty()) {
                self->builder.logError(
                        FS(_F("Ignoring unexpected {1} tag inside unrecognized document structure") % elementName));
            }
            // If the hierarchy is empty, we will attempt parsing it anyways
        } else {
            self->builder.logError(
                    FS(_F("Ignoring unexpected {1} tag under {2}") % elementName % TAG_NAMES[*self->lastValidTag]));
        }
    }

    // Call parsing function
    if (parsingTable[tagType].start) {
        const auto attributes =
                XmlParserHelper::AttributeMap{attributeNames, attributeValues, knownAttributes(tagType)};
        if (keepsExtras(tagType)) {
            auto extras = self->collectExtras(tagType, attributeNames, attributeValues);
            if (tagType == TagType::BACKGROUND) {
                self->builder.setBgExtras(std::move(extras));
            } else {
                self->builder.setExtras(std::move(extras));
            }
        }
        if (self->lastValidTag == TagType::LAYER) {
            // Any kind of element can be a link
            self->builder.setElementLink(std::string(
                    XmlParserHelper::getAttrib<std::string_view>(xoj::xml_attrs::URL_STR, attributes).value_or("")));
        }
        (self->*parsingTable[tagType].start)(attributes);
    }

    self->hierarchy.push_back(tagType);
    if (tagType != TagType::UNKNOWN) {
        self->lastValidTag = tagType;
    }
}

void XmlParser::parserEndElement(GMarkupParseContext* context, const gchar* elementName, gpointer userdata,
                                 GError** error) {
    auto self = static_cast<XmlParser*>(userdata);
    xoj_assert(self);

    // GMarkup should have already risen an error if there was an error in the document structure.
    xoj_assert(!self->hierarchy.empty());
    xoj_assert(TAG_NAMES[self->hierarchy.back()] == xoj::util::utf8(elementName) ||
               self->hierarchy.back() == TagType::UNKNOWN);
    self->closeTopTag();
}

void XmlParser::parserText(GMarkupParseContext* context, const gchar* text, gsize textLen, gpointer userdata,
                           GError** error) {
    auto self = static_cast<XmlParser*>(userdata);
    xoj_assert(self);

    const auto textSV = std::string_view{text, textLen};

    // GMarkup should have risen an error for text at document root
    xoj_assert(!self->hierarchy.empty());
    const auto tagType = self->hierarchy.back();

    if (self->parsingTable[tagType].text) {
        // Text may come in separated chunks only if it contains comments or other
        // special instances starting with '<', which we do not expect. This means
        // we always get the whole text in a single callback.
        // There is no hard guarantee for this, but it has long been the status-quo.
        // See also https://gitlab.gnome.org/GNOME/glib/issues/3772
        (self->*parsingTable[tagType].text)(textSV);
    } else if (tagType != TagType::TITLE && tagType != TagType::PREVIEW && tagType != TagType::UNKNOWN &&
               !isAllWhitespace(textSV)) {
        self->builder.logError(
                FS(_F("Unexpected text in {1} node: \"{2}\"") % TAG_NAMES[tagType] % StringUtils::ellipsize(textSV)));
    }
}


XmlParser::XmlParser(DocumentBuilderInterface& builder): builder(builder) {}

void XmlParser::closeOpenNodes() {
    while (!this->hierarchy.empty()) {
        closeTopTag();
    }
}


void XmlParser::parseUnknownTag(const XmlParserHelper::AttributeMap& attributeMap) {
    if (this->hierarchy.empty()) {
        // Unknown tag at document root. Assume it's another application (like Xournal++ or MrWriter) that has
        // its own tag name, but a similar structure. Attempt parsing anyways.
        this->builder.addDocument(u8"Unknown", 1);
        g_warning("XML parser: Attempting to parse unknown document type");
    }
}

void XmlParser::parseXournalTag(const XmlParserHelper::AttributeMap& attributeMap) {
    const auto optCreator = XmlParserHelper::getAttrib<c_string_utf8_view>(xoj::xml_attrs::CREATOR_STR, attributeMap);
    std::u8string creator;
    if (optCreator) {
        creator = optCreator->str();
    } else {
        // Compatibility: the creator attribute exists since 7017b71. Before that, only a version string was written
        const auto optVersion = XmlParserHelper::getAttrib<string_utf8_view>(xoj::xml_attrs::VERSION_STR, attributeMap);
        if (optVersion) {
            creator = u8"Xournal ";
            creator.append(optVersion->begin(), optVersion->end());
        } else {
            creator = u8"Unknown";
        }
    }

    const auto fileVersion =
            XmlParserHelper::getAttribMandatory<int>(xoj::xml_attrs::FILEVERSION_STR, attributeMap, 1,
                                                     /*do not warn: attribute does not exist in zip files*/ false);

    this->builder.addDocument(std::move(creator), fileVersion);
}

void XmlParser::parseMrWriterTag(const XmlParserHelper::AttributeMap& attributeMap) {
    const auto optVersion = XmlParserHelper::getAttrib<string_utf8_view>(xoj::xml_attrs::VERSION_STR, attributeMap);
    std::u8string creator;
    if (optVersion) {
        creator = u8"MrWriter ";
        creator.append(optVersion->begin(), optVersion->end());
    } else {
        creator = u8"Unknown";
    }

    this->builder.addDocument(std::move(creator), 1);
}

void XmlParser::parsePageTag(const XmlParserHelper::AttributeMap& attributeMap) {
    const auto width = XmlParserHelper::getAttribMandatory<double>(xoj::xml_attrs::WIDTH_STR, attributeMap);
    const auto height = XmlParserHelper::getAttribMandatory<double>(xoj::xml_attrs::HEIGHT_STR, attributeMap);

    this->builder.addPage(width, height);
}

void XmlParser::parseAudioTag(const XmlParserHelper::AttributeMap& attributeMap) {
    const auto filename =
            XmlParserHelper::getAttribMandatory<fs::path>(xoj::xml_attrs::AUDIO_FILENAME_STR, attributeMap);

    this->builder.addAudioAttachment(filename);
}

void XmlParser::parseBackgroundTag(const XmlParserHelper::AttributeMap& attributeMap) {
    const auto name = XmlParserHelper::getAttrib<std::string_view>(xoj::xml_attrs::NAME_STR, attributeMap);
    using xoj::xml_attrs::BackgroundType;
    const auto optType = XmlParserHelper::getAttrib<BackgroundType>(xoj::xml_attrs::TYPE_STR, attributeMap);

    if (name && !name->empty()) {  // An empty name is none
        this->builder.setBgName(std::string{*name});
    }
    if (optType) {
        switch (*optType) {
            case BackgroundType::SOLID:
                parseBgSolid(attributeMap);
                break;
            case BackgroundType::PIXMAP:
                parseBgPixmap(attributeMap);
                break;
            case BackgroundType::PDF:
                parseBgPdf(attributeMap);
                break;
            default:
                xoj_assert_message(false, "All background types must be covered");
        }
    } else {
        // It's not possible to assume a default type as other attributes have to be set in function of this. Not
        // setting a background will leave the default-constructed one.
        this->builder.logError(_(R"(Attribute "type" not found in background tag. Ignoring tag)"));
    }
}

void XmlParser::parseBgSolid(const XmlParserHelper::AttributeMap& attributeMap) {
    const auto optStyle = XmlParserHelper::getAttrib<std::string_view>(xoj::xml_attrs::STYLE_STR, attributeMap);
    const auto config =
            XmlParserHelper::getAttribMandatory<std::string_view>(xoj::xml_attrs::CONFIG_STR, attributeMap, "", false);
    PageType bg;
    if (optStyle) {
        // The style is kept as it is, whether this version has such a pattern or not. ":copy" was once written by
        // mistake: it stands for no style
        if (optStyle->empty() || *optStyle == ":copy") {
            bg.id = PageType::PLAIN;
        } else if (optStyle->size() <= xoj::Extras::MAX_VALUE_BYTES) {
            bg.id = *optStyle;
        } else {
            bg.id = PageType::PLAIN;
            this->builder.logError(_("A page style with an overlong name was left out."));
        }
    }
    bg.config = config;

    const auto color = XmlParserHelper::getAttribColorMandatory(attributeMap, Colors::white, true);

    this->builder.setBgSolid(bg, color);
}

void XmlParser::parseBgPixmap(const XmlParserHelper::AttributeMap& attributeMap) {
    const auto domain = XmlParserHelper::getAttribMandatory<xoj::xml_attrs::Domain>(
            xoj::xml_attrs::DOMAIN_STR, attributeMap, xoj::xml_attrs::Domain::ABSOLUTE);

    if (domain != xoj::xml_attrs::Domain::CLONE) {
        const auto filename = XmlParserHelper::getAttribMandatory<fs::path>(xoj::xml_attrs::FILENAME_STR, attributeMap);
        this->builder.setBgPixmap(domain == xoj::xml_attrs::Domain::ATTACH, filename);
    } else {
        // In case of a cloned background image, filename contains the page
        // number from which the image is cloned.
        const auto pageNr = XmlParserHelper::getAttribMandatory<size_t>(xoj::xml_attrs::FILENAME_STR, attributeMap);
        this->builder.setBgPixmapCloned(pageNr);
    }
}

void XmlParser::parseBgPdf(const XmlParserHelper::AttributeMap& attributeMap) {
    if (!this->pdfFilenameParsed) {
        auto domain = XmlParserHelper::getAttribMandatory<xoj::xml_attrs::Domain>(
                xoj::xml_attrs::DOMAIN_STR, attributeMap, xoj::xml_attrs::Domain::ABSOLUTE);
        if (domain == xoj::xml_attrs::Domain::CLONE) {
            this->builder.logError(_(R"(Domain "clone" is invalid for PDF backgrounds. Using "absolute" instead)"));
            domain = xoj::xml_attrs::Domain::ABSOLUTE;
        }

        const auto filename = XmlParserHelper::getAttribMandatory<fs::path>(xoj::xml_attrs::FILENAME_STR, attributeMap);

        if (!filename.empty()) {
            this->pdfFilenameParsed = true;
            this->builder.loadBgPdf(domain == xoj::xml_attrs::Domain::ATTACH, filename);
        } else {
            this->builder.logError(_("PDF background filename is empty"));
        }
    }

    const auto pageno =
            XmlParserHelper::getAttribMandatory<size_t>(xoj::xml_attrs::PAGE_NUMBER_STR, attributeMap, 1) - 1;

    this->builder.setBgPdf(pageno);
}

void XmlParser::parseLayerTag(const XmlParserHelper::AttributeMap& attributeMap) {
    const auto name = XmlParserHelper::getAttrib<std::string_view>(xoj::xml_attrs::NAME_STR, attributeMap);

    this->builder.addLayer(name);
}

void XmlParser::parseTimestampTag(const XmlParserHelper::AttributeMap& attributeMap) {
    // Compatibility: timestamps for audio elements are stored in the attributes since 6b43baf

    if (!this->tempFilename.empty()) {
        this->builder.logError(FS(_F("Discarding unused audio timestamp element. Filename: {1}") %
                                  char_cast(this->tempFilename.u8string())));
    }

    this->tempFilename =
            XmlParserHelper::getAttribMandatory<fs::path>(xoj::xml_attrs::AUDIO_FILENAME_STR, attributeMap);
    this->tempTimestamp = XmlParserHelper::getAttribMandatory<size_t>(xoj::xml_attrs::TIMESTAMP_STR, attributeMap);
}

void XmlParser::parseStrokeTag(const XmlParserHelper::AttributeMap& attributeMap) {
    // tool
    const auto tool =
            XmlParserHelper::getAttribMandatory<StrokeTool>(xoj::xml_attrs::TOOL_STR, attributeMap, StrokeTool::PEN);
    // color
    const auto color = XmlParserHelper::getAttribColorMandatory(attributeMap, Colors::black);

    // width
    auto widthSV = XmlParserHelper::getAttribMandatory<std::string_view>(xoj::xml_attrs::WIDTH_STR, attributeMap, "1");
    auto it = widthSV.data();
    auto end = widthSV.data() + widthSV.size();
    double width{};
    parseDouble(it, end, width);  // First number in the width attribute is the global width

    // pressures
    const auto pressureSV = XmlParserHelper::getAttrib<std::string_view>(xoj::xml_attrs::PRESSURES_STR, attributeMap);
    if (pressureSV) {
        // MrWriter writes pressures in a separate field
        it = pressureSV->data();
        end = pressureSV->data() + pressureSV->size();
    }
    // Xournal and Xournal++ use the width field. `it` and `end` pointers are already in place.

    double pressure{};
    while (parseDouble(it, end, pressure)) {
        // The builder leaves out what has no pressure
        this->pressureBuffer.emplace_back(std::isfinite(pressure) ? pressure : 0.);
    }

    // fill
    const auto fill = XmlParserHelper::getAttribMandatory<int>(xoj::xml_attrs::FILL_STR, attributeMap, -1, false);

    // cap style
    const auto capStyle = XmlParserHelper::getAttribMandatory<StrokeCapStyle>(
            xoj::xml_attrs::CAPSTYLE_STR, attributeMap, StrokeCapStyle::ROUND, false);

    // line style
    const auto lineStyle =
            XmlParserHelper::getAttribMandatory<LineStyle>(xoj::xml_attrs::STYLE_STR, attributeMap, {}, false);

    // audio filename and timestamp
    const auto optFilename = XmlParserHelper::getAttrib<fs::path>(xoj::xml_attrs::AUDIO_FILENAME_STR, attributeMap);
    if (optFilename && !optFilename->empty()) {
        if (!this->tempFilename.empty()) {
            g_warning("XML parser: Discarding audio timestamp element, because stroke tag contains \"fn\" attribute");
        }
        this->tempFilename = *optFilename;
        this->tempTimestamp =
                XmlParserHelper::getAttribMandatory<size_t>(xoj::xml_attrs::TIMESTAMP_STR, attributeMap, 0UL);
    }

    // forward data to builder
    this->builder.addStroke(tool, color, width, fill, capStyle, lineStyle, std::move(this->tempFilename),
                            this->tempTimestamp);

    // Reset timestamp, filename was already moved from
    this->tempTimestamp = 0;
}

static std::string damagedPoints() { return _("Found points with damaged coordinates. Discarding them"); }

void XmlParser::parseStrokeText(std::string_view text) {
    std::vector<Point> pointVector;
    pointVector.reserve(this->pressureBuffer.size() + 1);  // The last point has no pressure value

    auto it = text.data();
    const auto end = text.data() + text.size();
    auto pit = pressureBuffer.begin();
    double x{}, y{};
    while (parseDouble(it, end, x)) {
        if (!parseDouble(it, end, y)) {
            this->builder.logError(_("Found stroke that contains an odd number of valid coordinates. "
                                     "Discarding the last value"));
            break;
        }
        const auto p = (pit != pressureBuffer.end()) ? *pit++ : Point::NO_PRESSURE;
        pointVector.emplace_back(x, y, p);
    }

    // Check for strokes with the wrong number of coordinates or pressure points
    // An empty pressure buffer is valid: all points have NO_PRESSURE
    if (this->pressureBuffer.size() + 1 < pointVector.size() && !this->pressureBuffer.empty()) {
        this->builder.logError(FS(_F("Found stroke with more coordinates than pressure points: {1}, expected {2}. "
                                     "Shrinking stroke to match pressure point count") %
                                  pointVector.size() % (this->pressureBuffer.size() + 1)));
        pointVector.resize(this->pressureBuffer.size() + 1);
    }
    if (this->pressureBuffer.size() >= pointVector.size() && !pointVector.empty()) {
        this->builder.logError(FS(_F("Found stroke with too many pressure points: {1}, expected {2}. "
                                     "Discarding remaining pressure points") %
                                  this->pressureBuffer.size() % (pointVector.size() - 1)));
        pointVector.back().z = Point::NO_PRESSURE;  // The last point should have no pressure
    }

    if (std::erase_if(pointVector, [](const Point& p) { return !p.hasPlace(); }) > 0) {
        this->builder.logError(damagedPoints());
        if (!pointVector.empty()) {
            pointVector.back().z = Point::NO_PRESSURE;  // It may not have been the last one before
        }
    }

    this->builder.setStrokePoints(std::move(pointVector), !this->pressureBuffer.empty());
    this->pressureBuffer.clear();
}

void XmlParser::parseShapeTag(const XmlParserHelper::AttributeMap& attributeMap) {
    namespace attrs = xoj::xml_attrs;

    const auto kindSV = XmlParserHelper::getAttrib<std::string_view>(attrs::KIND_STR, attributeMap);
    const auto kind = kindSV ? shapeKindFromString(*kindSV) : std::nullopt;
    if (!kind) {
        // Keep the audio state clean: the element is skipped
        this->tempFilename.clear();
        this->tempTimestamp = 0;
        this->builder.logError(FS(_F("Ignoring shape of unknown kind \"{1}\"") % std::string(kindSV.value_or(""))));
        return;
    }

    ShapeId id = parseHexId(attributeMap);
    if (id == 0) {
        id = newShapeId();
    }

    const auto color = XmlParserHelper::getAttribColorMandatory(attributeMap, Colors::black);

    ShapeStyle style;
    style.width = XmlParserHelper::getAttribMandatory<double>(attrs::WIDTH_STR, attributeMap, style.width, false);
    style.lineStyle = XmlParserHelper::getAttribMandatory<LineStyle>(attrs::STYLE_STR, attributeMap, {}, false);
    if (const auto fillSV = XmlParserHelper::getAttrib<std::string_view>(attrs::FILL_STR, attributeMap)) {
        style.fill = XmlParserHelper::parseColorCode(*fillSV);
    }
    if (const auto cornersSV = XmlParserHelper::getAttrib<std::string_view>(attrs::CORNERS_STR, attributeMap)) {
        style.corners = shapeCornersFromString(*cornersSV).value_or(style.corners);
    }
    if (const auto pathSV = XmlParserHelper::getAttrib<std::string_view>(attrs::PATH_STR, attributeMap)) {
        style.pathMode = pathModeFromString(*pathSV).value_or(PathMode::Curved);
    }
    if (const auto opacity = XmlParserHelper::getAttrib<double>(attrs::OPACITY_STR, attributeMap)) {
        style.opacity = clampShapeOpacity(*opacity);
    }
    if (const auto headsSV = XmlParserHelper::getAttrib<std::string_view>(attrs::HEADS_STR, attributeMap)) {
        const auto sep = headsSV->find(' ');
        style.startHead = arrowHeadFromString(headsSV->substr(0, sep)).value_or(ArrowHead::None);
        if (sep != std::string_view::npos) {
            style.endHead = arrowHeadFromString(headsSV->substr(sep + 1)).value_or(ArrowHead::None);
        }
    }

    auto shape = std::make_unique<Shape>();
    shape->setId(id);
    if (isClosedKind(*kind)) {
        xoj::shape::Frame frame;
        auto num = [&](std::u8string_view name) {
            return XmlParserHelper::getAttribMandatory<double>(name, attributeMap, 0.0, false);
        };
        frame.centre = {num(attrs::X_COORD_STR), num(attrs::Y_COORD_STR)};
        frame.width = num(attrs::W_STR);
        frame.height = num(attrs::H_STR);
        frame.angle = num(attrs::ANGLE_STR);
        shape = Shape::makeClosed(*kind, frame, color, style);
    } else {
        shape = Shape::makeLinear(*kind, {}, color, style);
    }
    shape->setId(id);
    if (!shape->isClosed()) {
        // The ids are resolved by the builder once the whole layer is read. Here only a binding to the shape itself
        // is dropped; a duplicate target on a 2-point shape is dropped in LoadHandler::finalizeShape() once <points>
        // has been parsed (shapes with >= 3 points may self-bind).
        auto readAnchor = [&](std::u8string_view name) -> std::optional<xoj::util::Point<double>> {
            const auto str = XmlParserHelper::getAttrib<std::string>(name, attributeMap);
            if (!str || str->empty()) {
                return std::nullopt;
            }
            const auto comma = str->find(',');
            if (comma == std::string::npos || str->find(',', comma + 1) != std::string::npos) {
                return std::nullopt;
            }
            const std::string uStr = str->substr(0, comma);
            const std::string vStr = str->substr(comma + 1);
            if (uStr.empty() || vStr.empty()) {
                return std::nullopt;
            }
            char* uEnd = nullptr;
            char* vEnd = nullptr;
            const double u = g_ascii_strtod(uStr.c_str(), &uEnd);
            const double v = g_ascii_strtod(vStr.c_str(), &vEnd);
            if (uEnd != uStr.c_str() + uStr.size() || vEnd != vStr.c_str() + vStr.size() || !std::isfinite(u) ||
                !std::isfinite(v)) {
                return std::nullopt;
            }
            return xoj::util::Point<double>{u, v};
        };
        const ShapeId start = parseHexId(attributeMap, attrs::START_STR);
        const ShapeId end = parseHexId(attributeMap, attrs::END_STR);
        ShapeGeometry geom = shape->getGeometry();
        if (start != 0 && start != id) {
            geom.bindings[static_cast<size_t>(ShapeEnd::Start)] = {start, readAnchor(attrs::START_ANCHOR_STR)};
        } else {
            geom.bindings[static_cast<size_t>(ShapeEnd::Start)] = {};
        }
        if (end != 0 && end != id) {
            geom.bindings[static_cast<size_t>(ShapeEnd::End)] = {end, readAnchor(attrs::END_ANCHOR_STR)};
        } else {
            geom.bindings[static_cast<size_t>(ShapeEnd::End)] = {};
        }
        shape->setGeometry(geom);
    }

    // audio filename and timestamp
    const auto optFilename = XmlParserHelper::getAttrib<fs::path>(attrs::AUDIO_FILENAME_STR, attributeMap);
    if (optFilename && !optFilename->empty()) {
        this->tempFilename = *optFilename;
        this->tempTimestamp = XmlParserHelper::getAttribMandatory<size_t>(attrs::TIMESTAMP_STR, attributeMap, 0UL);
    }

    this->builder.addShape(std::move(shape), std::move(this->tempFilename), this->tempTimestamp);
    this->tempTimestamp = 0;
}

void XmlParser::parseShapePointsText(std::string_view text) {
    std::vector<xoj::util::Point<double>> pts;
    auto it = text.data();
    const auto end = text.data() + text.size();
    double x{}, y{};
    while (parseDouble(it, end, x)) {
        if (!parseDouble(it, end, y)) {
            this->builder.logError(_("Found shape that contains an odd number of valid coordinates. "
                                     "Discarding the last value"));
            break;
        }
        pts.emplace_back(x, y);
    }
    if (std::erase_if(pts, [](const auto& p) { return !Point::isPlace(p.x, p.y); }) > 0) {
        this->builder.logError(damagedPoints());
    }
    if (!pts.empty()) {
        this->builder.setShapePoints(std::move(pts));
    }
}

void XmlParser::parseLabelTag(const XmlParserHelper::AttributeMap& attributeMap) {
    // Same attributes as <text>, minus the position, the wrap width and the transformation: a label is placed by its
    // shape. The alignment is only written when it is not the default of a label, which is centred.
    const auto font =
            XmlParserHelper::getAttribMandatory<std::string_view>(xoj::xml_attrs::FONT_STR, attributeMap, "Sans");
    const auto size = XmlParserHelper::getAttribMandatory<double>(xoj::xml_attrs::SIZE_STR, attributeMap, 12);
    const auto color = XmlParserHelper::getAttribColorMandatory(attributeMap, Colors::black);
    const auto align = XmlParserHelper::getAttrib<TextAlignment>(xoj::xml_attrs::ALIGN_STR, attributeMap);
    const auto styles = XmlParserHelper::getAttrib<std::string_view>(xoj::xml_attrs::STYLES_STR, attributeMap);

    this->builder.addShapeLabel(std::string{font}, size, color, align, styles ? std::string{*styles} : std::string{});
}

void XmlParser::parseLabelText(std::string_view text) { this->builder.setShapeLabelContents(std::string{text}); }

void XmlParser::parseTextTag(const XmlParserHelper::AttributeMap& attributeMap) {
    const auto font =
            XmlParserHelper::getAttribMandatory<std::string_view>(xoj::xml_attrs::FONT_STR, attributeMap, "Sans");
    const auto size = XmlParserHelper::getAttribMandatory<double>(xoj::xml_attrs::SIZE_STR, attributeMap, 12);
    const auto color = XmlParserHelper::getAttribColorMandatory(attributeMap, Colors::black);
    const auto wrap = XmlParserHelper::getAttrib<double>(xoj::xml_attrs::WRAP_STR, attributeMap);
    const auto align = XmlParserHelper::getAttrib<TextAlignment>(xoj::xml_attrs::ALIGN_STR, attributeMap);
    const bool justify =
            XmlParserHelper::getAttribMandatory<bool>(xoj::xml_attrs::JUSTIFY_STR, attributeMap, false, false);
    const auto styles = XmlParserHelper::getAttrib<std::string_view>(xoj::xml_attrs::STYLES_STR, attributeMap);

    // audio filename and timestamp
    const auto optFilename = XmlParserHelper::getAttrib<fs::path>(xoj::xml_attrs::AUDIO_FILENAME_STR, attributeMap);
    if (optFilename && !optFilename->empty()) {
        if (!this->tempFilename.empty()) {
            g_warning("XML parser: Discarding audio timestamp element, because text tag contains \"fn\" attribute");
        }
        this->tempFilename = *optFilename;
        this->tempTimestamp =
                XmlParserHelper::getAttribMandatory<size_t>(xoj::xml_attrs::TIMESTAMP_STR, attributeMap, 0UL);
    }

    auto matrix = getMatrix(attributeMap);

    if (!matrix) {
        // Legacy code - to open file version <= 4
        const auto x = XmlParserHelper::getAttribMandatory<double>(xoj::xml_attrs::X_COORD_STR, attributeMap);
        const auto y = XmlParserHelper::getAttribMandatory<double>(xoj::xml_attrs::Y_COORD_STR, attributeMap);
        matrix = xoj::util::Matrix::TRANSLATION(x, y);
    }

    const ShapeId id = parseHexId(attributeMap);

    this->builder.addText(std::string{font}, size, matrix.value(), color, wrap, align, justify,
                          styles ? std::string{*styles} : std::string{}, std::move(tempFilename), tempTimestamp, id);

    this->tempTimestamp = 0;
}

void XmlParser::parseTextText(std::string_view text) { this->builder.setTextContents(std::string{text}); }

void XmlParser::parseImageTag(const XmlParserHelper::AttributeMap& attributeMap) {
    auto size = getNaturalSize(attributeMap);
    const ShapeId id = parseHexId(attributeMap);
    if (const auto matrix = getMatrix(attributeMap); matrix) {
        // File format version >= 5. Single attribute with the transformation matrix
        this->builder.addImage(matrix.value(), size, id);
        return;
    }

    // Legacy code - to open file version <= 4
    const auto left = XmlParserHelper::getAttribMandatory<double>(xoj::xml_attrs::LEFT_POS_STR, attributeMap);
    const auto top = XmlParserHelper::getAttribMandatory<double>(xoj::xml_attrs::TOP_POS_STR, attributeMap);
    const auto right = XmlParserHelper::getAttribMandatory<double>(xoj::xml_attrs::RIGHT_POS_STR, attributeMap);
    const auto bottom = XmlParserHelper::getAttribMandatory<double>(xoj::xml_attrs::BOTTOM_POS_STR, attributeMap);

    this->builder.addImageLegacy(left, top, right, bottom, size, id);
}

void XmlParser::parseImageText(std::string_view text) {
    if (!isAllWhitespace(text)) {
        std::string imageData = XmlParserHelper::decodeBase64(text);
        this->builder.setImageData(std::move(imageData));
    }
}

void XmlParser::parseTexImageTag(const XmlParserHelper::AttributeMap& attributeMap) {
    auto text = XmlParserHelper::getAttribMandatory<std::string_view>(xoj::xml_attrs::TEXT_STR, attributeMap);
    Color color = Colors::black;
    if (const auto colorSV = XmlParserHelper::getAttrib<std::string_view>(xoj::xml_attrs::COLOR_STR, attributeMap)) {
        if (auto parsed = XmlParserHelper::parseColorCode(*colorSV)) {
            color = *parsed;
        }
    }
    const ShapeId id = parseHexId(attributeMap);

    if (const auto matrix = getMatrix(attributeMap); matrix) {
        // File format version >= 5. Single attribute with the transformation matrix
        this->builder.addTexImage(matrix.value(), std::string(text), color, id);
        return;
    }

    // Legacy code - to open file version <= 4
    const auto left = XmlParserHelper::getAttribMandatory<double>(xoj::xml_attrs::LEFT_POS_STR, attributeMap);
    const auto top = XmlParserHelper::getAttribMandatory<double>(xoj::xml_attrs::TOP_POS_STR, attributeMap);
    const auto right = XmlParserHelper::getAttribMandatory<double>(xoj::xml_attrs::RIGHT_POS_STR, attributeMap);
    const auto bottom = XmlParserHelper::getAttribMandatory<double>(xoj::xml_attrs::BOTTOM_POS_STR, attributeMap);

    auto size = getNaturalSize(attributeMap);
    this->builder.addTexImageLegacy(left, top, right, bottom, std::string{text}, size, color, id);
}

void XmlParser::parseTexImageText(std::string_view text) {
    if (!isAllWhitespace(text)) {
        std::string imageData = XmlParserHelper::decodeBase64(text);
        this->builder.setTexImageData(std::move(imageData));
    }
}

void XmlParser::parseLinkTag(const XmlParserHelper::AttributeMap& attributeMap) {
    const auto align = XmlParserHelper::getAttribMandatory<TextAlignment>(xoj::xml_attrs::ALIGN_STR, attributeMap,
                                                                          TextAlignment::LEFT);
    const auto font =
            XmlParserHelper::getAttribMandatory<std::string_view>(xoj::xml_attrs::FONT_STR, attributeMap, "Sans");
    const auto size = XmlParserHelper::getAttribMandatory<double>(xoj::xml_attrs::SIZE_STR, attributeMap, 12);
    const auto color = XmlParserHelper::getAttribColorMandatory(attributeMap, Colors::black);

    // The builder has got the address already, as for any element: this only reports a missing one
    XmlParserHelper::getAttribMandatory<std::string_view>(xoj::xml_attrs::URL_STR, attributeMap);

    auto matrix = getMatrix(attributeMap);

    if (!matrix) {
        // Legacy code - to open file version <= 4
        const auto x = XmlParserHelper::getAttribMandatory<double>(xoj::xml_attrs::X_COORD_STR, attributeMap);
        const auto y = XmlParserHelper::getAttribMandatory<double>(xoj::xml_attrs::Y_COORD_STR, attributeMap);
        matrix = xoj::util::Matrix::TRANSLATION(x, y);
    }

    this->builder.addLink(align, std::string{font}, size, matrix.value(), color);
}

void XmlParser::parseLinkText(std::string_view text) { this->builder.setLinkContent(std::string{text}); }

void XmlParser::parseAttachmentTag(const XmlParserHelper::AttributeMap& attributeMap) {
    const auto path = XmlParserHelper::getAttribMandatory<fs::path>(xoj::xml_attrs::PATH_STR, attributeMap);

    xoj_assert(this->lastValidTag);
    switch (*this->lastValidTag) {
        case TagType::IMAGE:
            this->builder.setImageAttachment(path);
            break;
        case TagType::TEXIMAGE:
            this->builder.setTexImageAttachment(path);
            break;
        default:
            this->builder.logError(FS(_F("Ignoring attachment tag under {1}") % TAG_NAMES[*this->lastValidTag]));
            break;
    }
}

auto XmlParser::getTagType(c_string_utf8_view name) const -> TagType {
    if (this->hierarchy.empty()) {
        // Parser is at top level
        if (TAG_NAMES[TagType::XOURNAL] == name)
            return TagType::XOURNAL;
        if (TAG_NAMES[TagType::MRWRITER] == name)
            return TagType::MRWRITER;
    } else if (!this->lastValidTag) {
        // Hierarchy contains only unknown tags. Allow parsing of document contents.
        if (TAG_NAMES[TagType::TITLE] == name)
            return TagType::TITLE;
        if (TAG_NAMES[TagType::PREVIEW] == name)
            return TagType::PREVIEW;
        if (TAG_NAMES[TagType::PAGE] == name)
            return TagType::PAGE;
        if (TAG_NAMES[TagType::AUDIO] == name)
            return TagType::AUDIO;
    } else {
        switch (*this->lastValidTag) {
            case TagType::XOURNAL:
            case TagType::MRWRITER:
                if (TAG_NAMES[TagType::TITLE] == name)
                    return TagType::TITLE;
                if (TAG_NAMES[TagType::PREVIEW] == name)
                    return TagType::PREVIEW;
                if (TAG_NAMES[TagType::PAGE] == name)
                    return TagType::PAGE;
                if (TAG_NAMES[TagType::AUDIO] == name)
                    return TagType::AUDIO;
                break;
            case TagType::PAGE:
                if (TAG_NAMES[TagType::BACKGROUND] == name)
                    return TagType::BACKGROUND;
                if (TAG_NAMES[TagType::LAYER] == name)
                    return TagType::LAYER;
                break;
            case TagType::LAYER:
                if (TAG_NAMES[TagType::TIMESTAMP] == name)
                    return TagType::TIMESTAMP;
                if (TAG_NAMES[TagType::STROKE] == name)
                    return TagType::STROKE;
                if (TAG_NAMES[TagType::SHAPE] == name)
                    return TagType::SHAPE;
                if (TAG_NAMES[TagType::TEXT] == name)
                    return TagType::TEXT;
                if (TAG_NAMES[TagType::IMAGE] == name)
                    return TagType::IMAGE;
                if (TAG_NAMES[TagType::TEXIMAGE] == name)
                    return TagType::TEXIMAGE;
                if (TAG_NAMES[TagType::LINK] == name)
                    return TagType::LINK;
                break;
            case TagType::SHAPE:
                if (TAG_NAMES[TagType::POINTS] == name)
                    return TagType::POINTS;
                if (TAG_NAMES[TagType::LABEL] == name)
                    return TagType::LABEL;
                break;
            case TagType::IMAGE:
            case TagType::TEXIMAGE:
                if (TAG_NAMES[TagType::ATTACHMENT] == name)
                    return TagType::ATTACHMENT;
                break;
            case TagType::UNKNOWN:
                xoj_assert_message(false, "TagType::UNKNOWN is not a valid tag");
            default:
                // We are opening a new tag under a tag that normally doesn't have
                // children (e.g. preview, stroke, text...). Either the previous
                // tag has not been closed or the file format is different. In any
                // case, we cannot parse it properly.
                return TagType::UNKNOWN;
        }
    }

    // Tag name could not be matched with an expected type
    return TagType::UNKNOWN;
}

void XmlParser::closeTopTag() {
    xoj_assert(!this->hierarchy.empty());
    const auto tagType = this->hierarchy.back();

    // Check for unknown tags
    if (tagType == TagType::UNKNOWN && this->hierarchy.size() == 1) {
        // We are closing an unknown top level node. Assume it's the end of the document.
        this->builder.finalizeDocument();
    }

    // Call parsing function
    if (parsingTable[tagType].end) {
        (this->builder.*parsingTable[tagType].end)();
    }

    this->hierarchy.pop_back();

    // Track last valid tag
    this->lastValidTag.reset();  // Default for empty hierarchy or no valid tag found
    for (const auto tag: std::ranges::reverse_view(this->hierarchy)) {
        if (tag != TagType::UNKNOWN) {
            this->lastValidTag = tag;
            break;
        }
    }
}
