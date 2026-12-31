/*
 * Xournal++
 *
 * Who listens to the PluginController may come and go while the others are told
 *
 * @license GNU GPLv2 or later
 */

#include <utility>

#include "plugin/PluginController.h"

#include "InstalledPluginFixture.h"

#ifdef ENABLE_PLUGINS

namespace {
class PluginListenersTest: public InstalledPluginTest {
protected:
    PluginController& plugins() const { return *control->getPluginController(); }

    /// Of a to c, which listen at first, a leaves when it is first told, takes c with it and brings d
    template <class Listen>
    void check(const Listen& listen, const std::function<void()>& fire) {
        std::string told;
        xoj::util::Registration listening[4];
        bool changed = false;
        std::function<void(char)> join = [&](char who) {
            listening[who - 'a'] = listen([&, who]() {
                told += who;
                if (who == 'a' && !std::exchange(changed, true)) {
                    listening[0].reset();
                    listening[2].reset();
                    join('d');
                }
                // What a listener keeps is still there after it has left
                told += who;
            });
        };
        for (char c: {'a', 'b', 'c'}) {
            join(c);
        }
        fire();
        EXPECT_EQ(told, "aabb");
        told.clear();
        fire();
        EXPECT_EQ(told, "bbdd");
    }
};
}  // namespace

TEST_F(PluginListenersTest, switching) {
    install("");
    bool on = true;
    check([&](std::function<void()> f) { return plugins().listen([f](const std::string&) { f(); }); },
          [&] { plugins().setOn("calltest", on = !on); });
}

TEST_F(PluginListenersTest, leavingFields) {
    install(R"LUA(
        function initUi()
          app.registerUi{ menu = "Add", callback = "add", accelerator = "<Control><Alt>F9" }
        end
        function add()
          xoj.settings.add{ title = "T", fields = { { kind = "switch", id = "b", label = "B", default = true } } }
        end)LUA");
    bool on = true;
    check(
            [&](std::function<void()> f) {
                return plugins().listenToLeavingFields([f](const PluginFieldGroup&) { f(); });
            },
            [&] {
                // The fields go when the plugin is switched off
                plugins().setOn("calltest", true);
                activateMenuEntry();
                plugins().setOn("calltest", false);
            });
}

#endif
