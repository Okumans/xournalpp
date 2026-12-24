/*
 * Xournal++
 *
 * Select-tool behaviour of links
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include "ElementInteraction.h"

namespace xoj::interaction {

/// A double-click opens the link editor once the button is released.
class LinkInteraction final: public ElementInteraction {
public:
    std::unique_ptr<xoj::view::LinkLook> linkLook(const Element& e) const override;
    bool activate(const Element& e, const ActivateContext& ctx) const override;
};

}  // namespace xoj::interaction
