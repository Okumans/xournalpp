/*
 * Xournal++
 *
 * The `draw` function of a drawing area of a script
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include "config-features.h"  // for ENABLE_PLUGINS

#ifdef ENABLE_PLUGINS

#include <memory>  // for shared_ptr, weak_ptr

#include "gui/blocks/AreaPainter.h"  // for AreaPainter

class LuaFunction;
class Plugin;

namespace xoj::plugin {

class ScriptPainter final: public blocks::AreaPainter {
public:
    /// @param owner gone: the function is not called any more
    ScriptPainter(Plugin& plugin, std::weak_ptr<const void> owner, std::shared_ptr<const LuaFunction> function);

    std::optional<blocks::AreaDrawn> draw(const blocks::AreaLook& look) const override;
    std::shared_ptr<std::atomic<size_t>> textureBytes() const override;
    bool whenFree(std::function<void()> fn) const override;
    void note(const std::string& message) const override;

private:
    Plugin& plugin;
    const std::weak_ptr<const void> owner;
    const std::shared_ptr<const LuaFunction> function;
    const std::shared_ptr<std::atomic<size_t>> bytes;  ///< Of the plugin
};

}  // namespace xoj::plugin

#endif
