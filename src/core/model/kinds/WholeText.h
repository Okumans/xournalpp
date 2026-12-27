/*
 * Xournal++
 *
 * Values for every word of a text, for the kinds which have words: a text box and the label of a shape
 *
 * All setters return false, and have changed nothing, if the value is none for them
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include "model/Text.h"  // for Text

#include "ElementKind.h"  // for PropertyValue

namespace xoj::kinds::whole {

PropertyValue font(const Text& t);
PropertyValue family(const Text& t);
PropertyValue size(const Text& t);
PropertyValue bold(const Text& t);
PropertyValue italic(const Text& t);
PropertyValue attribute(const Text& t, Text::InlineAttribute attribute);
/// Opaque
PropertyValue color(const Text& t);
PropertyValue highlight(const Text& t);
/// Of the words which are highlighted, or None
PropertyValue highlightOpacity(const Text& t);

bool setText(Text& t, const PropertyValue& value);
bool setFont(Text& t, const PropertyValue& value);
bool setFamily(Text& t, const PropertyValue& value);
bool setSize(Text& t, const PropertyValue& value);
bool addToSize(Text& t, double difference);
bool setBold(Text& t, const PropertyValue& value);
bool setItalic(Text& t, const PropertyValue& value);
bool setAttribute(Text& t, Text::InlineAttribute attribute, const PropertyValue& value);
bool setColor(Text& t, const PropertyValue& value);
bool setHighlight(Text& t, const PropertyValue& value);
/// Refused if no word is highlighted, and for 0: that is no highlight
bool setHighlightOpacity(Text& t, const PropertyValue& value);
bool setAlignment(Text& t, const PropertyValue& value);
bool setJustify(Text& t, const PropertyValue& value);

}  // namespace xoj::kinds::whole
