/*
 * Xournal++
 *
 * A text element
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstddef>  // for size_t
#include <cstdint>
#include <functional>
#include <optional>
#include <string>  // for string
#include <string_view>
#include <vector>

#include <pango/pango.h>

#include "util/Color.h"
#include "util/Point.h"
#include "util/raii/GObjectSPtr.h"
#include "util/raii/PangoSPtr.h"

#include "AudioContent.h"
#include "Font.h"  // for XojFont
#include "LinkTarget.h"  // for LinkTargetPtr, LinkTarget
#include "RectangularElement.h"
#include "ShapeTypes.h"  // for ShapeId
#include "TextAlignment.h"

class ObjectInputStream;
class ObjectOutputStream;
class XojPdfRectangle;

class Text: public RectangularElement, public AudioContent {
public:
    enum InlineAttribute : uint32_t { UNDERLINE = 1, STRIKETHROUGH = 2, SUPERSCRIPT = 4, SUBSCRIPT = 8 };

    static uint32_t withAttribute(uint32_t attributes, InlineAttribute attribute, bool enabled);
    static double scriptRise(uint32_t attributes, double fontSize);

    /// How the targets of links are written, and read: as in the clipboard, or as in a file (see toLinkAddress)
    using LinkToText = std::function<std::string(const LinkTarget&)>;
    using LinkFromText = std::function<LinkTargetPtr(std::string_view)>;
    static std::string linkToClipboardText(const LinkTarget& target) { return target.toClipboardText(); }

    /**
     * Inline attributes applied to a half-open UTF-8 byte range of the text.
     *
     * The offsets deliberately use UTF-8 bytes because that is the coordinate
     * system used by Pango and GtkTextIter's line indices.  Text always keeps
     * these offsets on character boundaries.
     */
    struct StyleRun {
        size_t start = 0;
        size_t end = 0;
        XojFont font;
        // An empty value inherits the text element's base color.  Keeping this
        // optional preserves the compact legacy font-only style encoding.
        std::optional<Color> color;
        uint32_t attributes = 0;
        // The background, alpha included. An empty value means none: the text element has no base highlight.
        std::optional<Color> highlight;
        // Where a click on these words leads; nullptr if they are not a link
        LinkTargetPtr link;

        bool operator==(const StyleRun& other) const;
        /// Everything but the range is the same
        bool sameStyle(const StyleRun& other) const;
    };

    Text();
    ~Text() override;

private:
    /// For cloneText()
    Text(const Text& other);

public:
    static constexpr double NO_WRAP = -1;

public:
    void setColor(Color color) override;
    void setFont(const XojFont& font);
    XojFont& getFont();
    const XojFont& getFont() const;
    double getFontSize() const;       // same result as getFont()->getSize(), but const
    std::string getFontName() const;  // same result as getFont()->getName(), but const

    const std::string& getText() const;
    void setText(std::string text);

    /**
     * Puts `replacement` in the place of `search` wherever that is found, from the start, as it is written. All other
     * words keep their styles and links, and the new ones take those of the first letter which they replace. Both are
     * valid UTF-8, and `search` is not empty.
     * @return how often it was found
     */
    size_t replaceWords(const std::string& search, const std::string& replacement);

    const std::vector<StyleRun>& getStyleRuns() const;
    void setStyleRuns(std::vector<StyleRun> runs);

    /** Return the effective font at a UTF-8 byte offset. */
    XojFont getFontAtByteOffset(size_t offset) const;

    /** Return the effective color at a UTF-8 byte offset. */
    Color getColorAtByteOffset(size_t offset) const;

    /** Apply a complete font to a half-open UTF-8 byte range. */
    void setFontRange(size_t start, size_t end, const XojFont& font);
    /** Apply an explicit foreground color to a half-open UTF-8 byte range. */
    void setColorRange(size_t start, size_t end, Color color);
    uint32_t getAttributesAtByteOffset(size_t offset) const;
    /** The highlight (background color) at a UTF-8 byte offset, if any. */
    std::optional<Color> getHighlightAtByteOffset(size_t offset) const;
    /** Highlight a half-open UTF-8 byte range. No color, or a fully transparent one, removes the highlight. */
    void setHighlightRange(size_t start, size_t end, std::optional<Color> highlight);
    /** Where a click on the text at a UTF-8 byte offset leads, or nullptr. */
    LinkTargetPtr getLinkAtByteOffset(size_t offset) const;
    /// The link all of the bytes [start, end) have (nullptr: none has one), or nothing if they differ
    std::optional<LinkTargetPtr> getCommonLink(size_t start, size_t end) const;
    /** Make a half-open UTF-8 byte range a link. nullptr removes the links in it. */
    void setLinkRange(size_t start, size_t end, const LinkTargetPtr& target);
    void setAttribute(size_t start, size_t end, InlineAttribute attribute, bool enabled);
    void setBold(size_t start, size_t end, bool bold);
    void setItalic(size_t start, size_t end, bool italic);
    /// Changes the family of a half-open UTF-8 byte range, keeping weight, style and size of every segment
    void setFontFamily(size_t start, size_t end, const std::string& family);
    void setFontSize(size_t start, size_t end, double size);
    void adjustFontSize(size_t start, size_t end, double delta);

    static bool isBold(const XojFont& font);
    static bool isItalic(const XojFont& font);
    static XojFont withBold(const XojFont& font, bool bold);
    static XojFont withItalic(const XojFont& font, bool italic);
    static XojFont withSize(const XojFont& font, double size);
    /// The family part of the font's Pango description (empty if there is none)
    static std::string familyOf(const XojFont& font);
    /// The font with another family, keeping its weight, style and size
    static XojFont withFamily(const XojFont& font, const std::string& family);

    /**
     * Serialize inline styles for the optional .xopp `styles` attribute.
     * An empty return value means that the text uses only its object font.
     * Records contain range:base64-font:size[:color[:attribute-flags]], with
     * "-" for an inherited color when attribute flags are present. Legacy
     * font-only and font/color records remain valid.
     *
     * A highlight is a record of its own, h<start>-<end>:<argb>, after the
     * records above: a version that does not know it skips this record only
     * (its range is not a number there) and keeps every other style. New
     * optional styles should get their own record letter for the same reason.
     *
     * Linked words are such a record too, l<start>-<end>:<base64 of the text
     * `write` gives for the target>. An empty text means that the target leads
     * nowhere: there is no record then.
     */
    std::string serializeStyleRuns(const LinkToText& write = linkToClipboardText) const;

    /**
     * Decode the optional .xopp `styles` attribute. Invalid runs are ignored
     * and the return value reports whether the complete value was valid.
     * `read` is the opposite of `write` above.
     */
    bool deserializeStyleRuns(std::string_view serialized, const LinkFromText& read = linkFromClipboardText);

    /** Build the Pango attributes representing the inline style runs. */
    xoj::util::PangoAttrListSPtr createPangoAttrList() const;

    xoj::util::GObjectSPtr<PangoLayout> createPangoLayout() const;
    /// With the text and its styles
    xoj::util::GObjectSPtr<PangoLayout> createFilledPangoLayout() const;
    void updatePangoFont(PangoLayout* layout) const;

    /// Set the text's wrapping width. Use Text::NO_WRAP to disable wrapping
    void setWrap(double wrap);

    /// Return Text::NO_WRAP if wrapping is disabled
    inline double getWrap() const { return wrapWidth; }

    void setAlignment(TextAlignment a);
    inline TextAlignment getAlign() const { return align; }

    inline void setJustify(bool j) { this->justify = j; }
    inline bool getJustify() const { return justify; }

    auto cloneText() const -> std::unique_ptr<Text>;
    auto clone() const -> ElementPtr override;

    bool hasLinks() const override;
    bool hasLinkedWords() const;
    /// The first and the last byte (exclusive) of the link that touches the offset, over all its styles. Between two
    /// links it is the one behind.
    std::optional<std::pair<size_t, size_t>> getLinkRangeAt(size_t offset) const;
    void keepLinks(const std::function<bool(const LinkTarget&)>& keep) override;

public:
    // Serialize interface
    void serialize(ObjectOutputStream& out) const override;
    void readSerialized(ObjectInputStream& in) override;
    bool hasPlace() const override;

    /// Return the un-transformed Pango layout bounds (in Text local coordinates).
    xoj::util::Rectangle<double> getEffectiveBounds() const {
        ensureSizeCalculated();
        return effectiveBounds;
    }

    struct Boxes {
        xoj::util::Size<double> theoreticalSize;
        /// Could be larger or smaller than the theoretical size, and there could be an offset
        xoj::util::Rectangle<double> effectiveBounds;
    };
    /// Get the boxes out of a Pango context, ignoring any affine transformation
    static Boxes computeBoxesForLayout(PangoLayout* layout, double wrapWidth);

protected:
    void calcSize() const override;

public:
    std::vector<XojPdfRectangle> findText(const std::string& search) const;

private:
    void normalizeStyleRuns();
    /// The run at the offset (at the end of the text: the run that ends there), or nullptr for the base style
    const StyleRun* findRunAt(size_t offset) const;
    /// Whether the run looks like text without a run
    bool isBaseStyle(const StyleRun& run) const;
    /// `transform` changes the style of each segment of the range, not its start and end
    void transformStyleRange(size_t start, size_t end, const std::function<void(StyleRun&)>& transform);
    struct StyleChange {
        size_t start;
        size_t end;
        std::function<void(StyleRun&)> transform;
    };
    /// Many changes in one pass. Where ranges overlap, the one that starts first wins.
    void transformStyleRanges(std::vector<StyleChange> changes);

    XojFont font;

    std::string text;

    /**
     * The size of the Pango layout, without any affine transformation applied (so in Text element coordinates)
     *
     * Could be larger or smaller than the theoretical size this->naturalSize, and there could be an offset
     */
    mutable xoj::util::Rectangle<double> effectiveBounds;
    std::vector<StyleRun> styleRuns;

    double wrapWidth = NO_WRAP;  ///< NO_WRAP for no wrap
    TextAlignment align = TextAlignment::LEFT;
    bool justify = false;  ///< Stretch whitespaces to make all complete lines have the same width
};
