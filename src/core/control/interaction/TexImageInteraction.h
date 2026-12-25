/*
 * Xournal++
 *
 * Select-tool behaviour of LaTeX images
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include "ElementInteraction.h"

namespace xoj::interaction {

/// A double-click re-opens the LaTeX editor once the button is released.
class TexImageInteraction final: public ElementInteraction {
public:
    Hit hitTest(const Element& e, double x, double y, const HitContext& ctx) const override;
    std::unique_ptr<xoj::view::LinkLook> linkLook(const Element& e) const override;
    bool activate(const Element& e, const ActivateContext& ctx) const override;
};

}  // namespace xoj::interaction
