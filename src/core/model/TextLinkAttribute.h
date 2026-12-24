/*
 * Xournal++
 *
 * The link of a text range as a Pango attribute of its own type.
 *
 * Pango ignores it. Being an attribute, it moves with the text like any other (e.g. pre-edit strings), and says in a
 * layout which words are a link: that is all xoj::view::linkedWordsOf needs, for an element as well as for the editor.
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <pango/pango.h>  // for PangoAttribute

#include "LinkTarget.h"  // for LinkTargetPtr

namespace xoj::text {

/// A new attribute (transfer full) covering the whole text; set its start_index and end_index
PangoAttribute* newLinkAttribute(LinkTargetPtr target);

/// The target if the attribute is a link, else nullptr
LinkTargetPtr linkTargetOf(const PangoAttribute* attribute);

}  // namespace xoj::text
