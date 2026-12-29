/*
 * Xournal++
 *
 * What the scripts of plugins read and change in the main window beside the document
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include "config-features.h"  // for ENABLE_PLUGINS

#ifdef ENABLE_PLUGINS

#include <vector>  // for vector

#include "ScriptDocument.h"  // for DocumentWindow

class Control;

namespace xoj::plugin {

class PluginDocumentWindow final: public DocumentWindow {
public:
    explicit PluginDocumentWindow(Control& control): control(control) {}

    void settle() override;
    PageId getCurrentPage() const override;
    std::vector<PageId> getSelectedPages() const override;
    std::vector<ElementId> getSelection() const override;
    Selected select(PageId page, LayerId layer, const std::vector<ElementId>& elements) override;

private:
    Control& control;
};

}  // namespace xoj::plugin

#endif
