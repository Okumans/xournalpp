/*
 * Xournal++
 *
 * What the kinds of elements are: for each kind a table of its properties by name (color, line width, text, ...), its
 * texts in the undo menu and what the search finds in it. Whoever wants the color of "any element which has one" asks
 * here, and never which kind it is. Scripts see the same names and values.
 *
 * What an element does under the pointer (picking, handles, double click) is not here but in
 * control/interaction/ElementInteraction.h: that needs the window, this only the model.
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstddef>      // for size_t
#include <cstdint>      // for uint8_t
#include <functional>   // for less
#include <map>          // for map
#include <memory>       // for shared_ptr
#include <optional>     // for optional
#include <span>         // for span
#include <string>       // for string
#include <string_view>  // for string_view
#include <variant>      // for variant
#include <vector>       // for vector

#include "model/Element.h"        // for Element, ElementType
#include "model/Font.h"           // for XojFont
#include "model/LineStyle.h"      // for LineStyle
#include "model/Point.h"          // for Point
#include "model/ShapeBinding.h"   // for BindTargetGeometry
#include "pdf/base/XojPdfPage.h"  // for XojPdfRectangle
#include "util/Color.h"           // for Color
#include "util/Registration.h"    // for Registration

namespace xoj::kinds {

/// There is none: no fill, no highlight
struct None {
    bool operator==(const None&) const = default;
};
/// The words of a text differ. Only get() gives it, no set() takes it
struct Mixed {
    bool operator==(const Mixed&) const = default;
};

/// Lengths are in points of the page (1/72 inch), opacities from 0 to 1. A choice is one of a few words ("round").
using PropertyValue =
        std::variant<None, Mixed, bool, double, std::string, Color, XojFont, LineStyle, std::vector<Point>>;

/// The names of the properties. They are the same in every kind which has such a thing, and part of the interface for
/// scripts: a name may be added, but never changed. What scripts can ask of every element (x, page, move, ... see
/// plugin/api/Document.cpp) is no name for a property.
namespace name {
inline constexpr std::string_view COLOR = "color";           ///< of the line, or of the words without one of their own
inline constexpr std::string_view LINE_WIDTH = "lineWidth";  ///< (not "width": that is the width of a box)
inline constexpr std::string_view LINE_STYLE = "lineStyle";
inline constexpr std::string_view FILL = "fill";                 ///< a color of its own, or None
inline constexpr std::string_view FILL_OPACITY = "fillOpacity";  ///< None: not filled
inline constexpr std::string_view OPACITY = "opacity";           ///< of the whole element
inline constexpr std::string_view CORNERS = "corners";           ///< sharp, round
inline constexpr std::string_view PATH_MODE = "pathMode";        ///< sharp, curved
inline constexpr std::string_view START_HEAD = "startHead";      ///< none, arrow, triangle, dot, bar
inline constexpr std::string_view END_HEAD = "endHead";
inline constexpr std::string_view TOOL = "tool";    ///< what a stroke was drawn with: pen, highlighter, eraser
inline constexpr std::string_view SHAPE = "shape";  ///< rectangle, diamond, ellipse, line, arrow
inline constexpr std::string_view POINTS = "points";
inline constexpr std::string_view TEXT = "text";
inline constexpr std::string_view FONT = "font";  ///< of the words without one of their own
// These are the look of every word. Setting one changes them all
inline constexpr std::string_view TEXT_FONT = "textFont";
inline constexpr std::string_view FONT_FAMILY = "fontFamily";
inline constexpr std::string_view FONT_SIZE = "fontSize";
inline constexpr std::string_view BOLD = "bold";
inline constexpr std::string_view ITALIC = "italic";
inline constexpr std::string_view UNDERLINE = "underline";
inline constexpr std::string_view STRIKETHROUGH = "strikethrough";
inline constexpr std::string_view SUPERSCRIPT = "superscript";
inline constexpr std::string_view SUBSCRIPT = "subscript";
inline constexpr std::string_view TEXT_COLOR = "textColor";  ///< always opaque
inline constexpr std::string_view TEXT_HIGHLIGHT = "textHighlight";
inline constexpr std::string_view TEXT_HIGHLIGHT_OPACITY = "textHighlightOpacity";  ///< None: no word is highlighted
// Of the text as a whole
inline constexpr std::string_view TEXT_ALIGNMENT = "textAlignment";  ///< left, center, right
inline constexpr std::string_view JUSTIFY = "justify";
inline constexpr std::string_view WRAP =
        "wrap";  ///< how long a line is at most. None: it only ends where the text says
}  // namespace name

/// What a property was, for those which set() cannot put back exactly
class PropertyMemory {
public:
    virtual ~PropertyMemory() = default;
    /// `e` is the element it was taken from
    virtual void restore(Element& e) const = 0;
    /// `other` was taken from the same property of the same element
    virtual bool equals(const PropertyMemory& other) const = 0;
};
using PropertyMemoryPtr = std::shared_ptr<const PropertyMemory>;

/// The type of the values other than None and Mixed
enum class ValueType : uint8_t { BOOL, NUMBER, STRING, COLOR, FONT, LINE_STYLE, POINTS };

/// How a property can be changed
enum class Change : uint8_t {
    NO,
    YES,
    LATER,  ///< not by set(): the element has to be made anew for it, which takes a while (a formula)
};

/// Whether the style bar has a control for it, if such an element is selected
enum class Offer : uint8_t {
    NO,
    YES,
    IGNORED,  ///< no command is there for its sake, but it does not keep one from the other elements of its kind
};

/// One line of the table of a kind. All functions want the document locked: shared to read, exclusively to change.
struct Property {
    std::string_view name;
    ValueType type;
    PropertyValue (*get)(const Element& e);
    /// Null if `change` is not YES. Returns false, and has changed nothing, for a value which is none for this
    /// property: another type, not finite, out of its range, an unknown word
    bool (*set)(Element& e, const PropertyValue& value) = nullptr;
    /// Whether this element has the property. Null: every one of the kind. The other functions are not called without
    /// it
    bool (*applies)(const Element& e) = nullptr;
    /// Null: every element for which it can be changed
    Offer (*offer)(const Element& e) = nullptr;
    /// Null if set(get()) puts back exactly what was there
    PropertyMemoryPtr (*remember)(const Element& e) = nullptr;
    /// Adds a number to the value of every word, where they may differ. Null: there is no such thing
    bool (*add)(Element& e, double difference) = nullptr;
    /// What the style bar shows, if that is not get(). Null: it is
    PropertyValue (*shown)(const Element& e) = nullptr;
    /// The undo step of a change, to be translated
    const char* undoText = nullptr;
    Change change = set ? Change::YES : Change::NO;
};

/// Values by the names of their properties
using Values = std::map<std::string, PropertyValue, std::less<>>;

enum class UndoVerb : uint8_t { INSERT, PASTE, REMOVE };

/// One instance for each kind, which lives as long as the program. Any thread may ask it.
class ElementKind {
public:
    ElementKind() = default;
    ElementKind(const ElementKind&) = delete;
    ElementKind& operator=(const ElementKind&) = delete;
    virtual ~ElementKind() = default;

    /// "stroke", "text", ... Part of the interface for scripts, as the names of the properties
    virtual std::string_view id() const = 0;
    /// "Draw stroke", "Paste stroke", "Delete stroke": whole sentences, as other languages do not put them together
    virtual std::string undoText(UndoVerb verb) const = 0;
    virtual std::span<const Property> properties() const = 0;

    /// The words in the element which the search looks through. Default: none
    virtual std::string searchText(const Element& e) const;
    /// Where `search` is found in them, on the page. Default: nowhere
    virtual std::vector<XojPdfRectangle> findText(const Element& e, const std::string& search) const;

    /// The name of the tool whose settings (sizes, opacity of the fill) such an element takes: "pen", "highlighter",
    /// "eraser", "shape". Default: the pen
    virtual std::string_view styleTool(const Element& e) const;

    /// Where arrows and lines can be bound to the element: its outline, under the id of Element::getBindingId().
    /// Default: nothing, they cannot
    virtual std::optional<xoj::shape::BindTargetGeometry> bindTarget(const Element& e) const;

    /// What another program gets as text if the element is copied. Default: nothing
    virtual std::optional<std::string> plainText(const Element& e) const;

    struct Replaced {
        size_t count = 0;          ///< How often it was found
        bool nothingLeft = false;  ///< It had words and has none now. Whoever asked for it takes it off the page
    };
    /// Puts other words in the place of `search`, wherever searchText() has it. The rest keeps its look and its links.
    /// Both are valid UTF-8, and `search` is not empty. Default: does nothing, the words cannot be changed
    virtual Replaced replaceText(Element& e, const std::string& search, const std::string& replacement) const;

    /**
     * A new element. It takes those of the values which decide what it is, or which it cannot be without, and leaves
     * the others: see makeElement(). Default: a new one cannot be made from values.
     * @param problem why there is none, in English, for the author of a script
     */
    virtual ElementPtr make(Values& values, std::string& problem) const;

    /// The line of the table, or null
    const Property* find(std::string_view property) const;
};

const ElementKind& kindOf(const Element& e);
/// Every registered kind
std::vector<const ElementKind*> allKinds();
/// By its id, or null
const ElementKind* findKind(std::string_view id);

/**
 * A new element with these properties, and "x" and "y": the upper left corner of its box. nullptr if one of the values
 * cannot be set; then `problem` tells an author of a script why.
 */
ElementPtr makeElement(const ElementKind& kind, Values values, std::string& problem);

/// Adds a kind. The type must be free. Only on the UI thread, before there is an element of the kind; it goes after the
/// last one
[[nodiscard]] xoj::util::Registration registerKind(ElementType type, const ElementKind& kind);

/// Looks a property up by name in the kinds of one element after another. Quick if many of the same kind follow
class PropertyLookup {
public:
    explicit PropertyLookup(std::string_view name): name(name) {}
    /// Null if the element does not have it
    const Property* in(const Element& e);
    /// The same for an element whose kind is known already
    const Property* in(const ElementKind& kind, const Element& e);

private:
    std::string_view name;
    const ElementKind* kind = nullptr;
    const Property* property = nullptr;
};

/// The value of a property, or nothing if the element does not have it
std::optional<PropertyValue> getProperty(const Element& e, std::string_view name);
/// Returns false, and has changed nothing, if the element does not have the property, if it can only be read, or if the
/// value is none for it. The caller holds the lock (DocumentWrite) and tells the listeners of the page
bool setProperty(Element& e, std::string_view name, const PropertyValue& value);

/// What the style bar shows. `p` applies to `e`
inline PropertyValue shownValue(const Property& p, const Element& e) { return p.shown ? p.shown(e) : p.get(e); }

/// Whether the style bar has a control for it, see Offer. `p` applies to `e`
Offer offerOf(const Property& p, const Element& e);

}  // namespace xoj::kinds
