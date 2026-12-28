/*
 * Xournal++
 *
 * How the elements of a kind are written into a file, and made again from the clipboard. One instance for each
 * format serves the whole program: a format keeps nothing between two saves and touches nothing of the window, as files
 * are saved on another thread.
 *
 * A new kind of element needs its class, its ElementKind (model/kinds), one format registered for that kind, its row in
 * the reader's table and its drawing. Nothing else for paste and save.
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstddef>      // for size_t
#include <string>       // for string
#include <string_view>  // for string_view

#include "model/Element.h"      // for Element, ElementPtr
#include "model/ShapeTypes.h"   // for ShapeId
#include "util/Color.h"         // for Color
#include "util/Registration.h"  // for Registration

class AudioContent;
class PageNumbers;
class Text;
class XmlNode;
namespace xoj {
class Extras;
}
namespace xoj::kinds {
class ElementKind;
}

namespace xoj::xojfile {

/// What the file being written can hold. The formats differ by nothing else
struct FileTarget {
    bool shapes = true;            ///< else a shape is written as strokes and a text
    bool strokeExtensions = true;  ///< fill, cap style and dashes of a stroke
    bool audio = true;
    bool elementLinks = true;     ///< any element can have the address of a link, not only the element made for one
    bool extras = true;           ///< what the loaded file said that this version does not understand
    bool encodedPictures = true;  ///< a picture keeps its own bytes. Else it has to be a PNG
};

/// One save, as a format sees it
class SaveContext {
public:
    virtual const FileTarget& file() const = 0;
    virtual const PageNumbers& pages() const = 0;
    /// Of the page being written, from 1. For messages
    virtual size_t pageNumber() const = 0;
    /// Whether an arrow of the layer can be bound to the element of this id
    virtual bool isBindTarget(ShapeId id) const = 0;
    /// Whether an arrow of the layer is bound to it
    virtual bool isReferenced(ShapeId id) const = 0;
    /// Does nothing if the file holds no recordings
    virtual void writeAudio(XmlNode& node, const AudioContent& audio) = 0;
    /// Does nothing if the file holds no unknown attributes
    virtual void writeExtras(XmlNode& node, const xoj::Extras& extras) = 0;
    /// Writes an element which is none of the layer: a piece of the one being written. Its extras are left to the
    /// caller
    virtual void savePart(XmlNode& layer, const Element& part) = 0;
    /// The file must not be written at all
    virtual void refuse(const std::string& why) = 0;

protected:
    ~SaveContext() = default;
};

class ElementFormat {
public:
    ElementFormat() = default;
    ElementFormat(const ElementFormat&) = delete;
    ElementFormat& operator=(const ElementFormat&) = delete;
    virtual ~ElementFormat() = default;

    /// The name of the object which Element::serialize() writes. By it the clipboard finds the format
    virtual std::string_view clipboardName() const = 0;
    /// An empty element, for readSerialized()
    virtual ElementPtr create() const = 0;
    /// Adds the tag, or tags, of the element to the layer. The address of its link and its extras are added by the
    /// caller to every one of them
    virtual void save(XmlNode& layer, const Element& e, SaveContext& context) const = 0;
    /// Whether its tag has the attribute of the address even without a link
    virtual bool alwaysWritesAddress() const { return false; }
};

/// Gives a kind its format. Several kinds may have the same one; two formats never have the same clipboard name. The
/// kind must have none yet
[[nodiscard]] xoj::util::Registration registerFormat(const xoj::kinds::ElementKind& kind, const ElementFormat& format);
/// Null if the kind has none
const ElementFormat* findFormat(const xoj::kinds::ElementKind& kind);
/// Null if no format has this name
const ElementFormat* findClipboardFormat(std::string_view name);

/// "#rrggbbaa"
std::string colorString(Color color, unsigned char alpha = 0xff);
/// The `styles` attribute of a text: empty if there is nothing to write
std::string stylesOf(const Text& text, const SaveContext& context);
/// The `id` attribute, if an arrow of the layer is bound to the element
void writeReferencedId(XmlNode& node, ShapeId id, const SaveContext& context);

}  // namespace xoj::xojfile
