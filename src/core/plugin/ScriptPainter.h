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

/// The callbacks of a drawing block in a script
struct AreaFunctions {
    std::shared_ptr<const LuaFunction> draw;
    std::shared_ptr<const LuaFunction> press;
    std::shared_ptr<const LuaFunction> move;
    std::shared_ptr<const LuaFunction> release;
    std::shared_ptr<const LuaFunction> cancel;
    std::shared_ptr<const LuaFunction> hover;
    std::shared_ptr<const LuaFunction> zoom;
    std::shared_ptr<const LuaFunction> key;
    std::shared_ptr<const LuaFunction> keyUp;
    std::shared_ptr<const LuaFunction> tick;
};

class ScriptPainter final: public blocks::AreaPainter {
public:
    /// @param owner gone: no function is called any more
    ScriptPainter(Plugin& plugin, std::weak_ptr<const void> owner, AreaFunctions functions);

    std::optional<blocks::AreaDrawn> draw(const blocks::AreaLook& look) const override;
    bool has(blocks::AreaHandler handler) const override;
    bool isAlive() const override;
    bool isFree() const override;
    bool isBlocked() const override;
    std::shared_ptr<const void> makeDrag() const override;
    blocks::AreaCallResult call(blocks::AreaHandler handler, const blocks::AreaEvent& event,
                                const std::shared_ptr<const void>& drag, const blocks::AreaLook& look) const override;
    void reportError(const std::string& message) const override;
    std::shared_ptr<std::atomic<size_t>> textureBytes() const override;
    bool whenFree(std::function<void()> fn) const override;
    void note(const std::string& message) const override;

private:
    Plugin& plugin;
    const std::weak_ptr<const void> owner;
    const AreaFunctions functions;
    const std::shared_ptr<std::atomic<size_t>> bytes;  ///< Of the plugin
};

}  // namespace xoj::plugin

#endif
