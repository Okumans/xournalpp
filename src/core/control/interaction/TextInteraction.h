/*
 * Xournal++
 *
 * Select-tool behaviour of text boxes
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include "ElementInteraction.h"

namespace xoj::interaction {

/// A double-click opens the text editor at the pointer and selects the word under it.
class TextInteraction final: public ElementInteraction {
public:
    Hit hitTest(const Element& e, double x, double y, const HitContext& ctx) const override;
    std::unique_ptr<xoj::view::LinkLook> linkLook(const Element& e) const override;
    std::vector<xoj::view::LinkedWords> linkedWords(const Element& e) const override;
    bool activate(const Element& e, const ActivateContext& ctx) const override;
};

}  // namespace xoj::interaction
