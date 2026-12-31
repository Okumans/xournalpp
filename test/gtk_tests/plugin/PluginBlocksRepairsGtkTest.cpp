/*
 * Xournal++
 *
 * Pictures, the bar, the keys of buttons and the shipped plugins: what a review of them found
 *
 * @license GNU GPLv2 or later
 */

#include <chrono>
#include <fstream>
#include <iterator>
#include <string>

#include <cairo.h>
#include <gtest/gtest.h>

#include "../gui/SidebarGtkFixture.h"  // for PoisonFreedMemory
#include "model/Drawing.h"
#include "model/PluginData.h"
#include "model/Text.h"
#include "undo/ElementSteps.h"
#include "util/PathUtil.h"

#include "BlocksDriver.h"
#include "DamagedPng.h"
#include "ToastTexts.h"

#ifdef __linux__
#include <unistd.h>
#endif

#ifdef ENABLE_PLUGINS
using xoj::test::runMainLoop;
namespace {

class BlocksRepairs: public PluginBlocks {
protected:
    static fs::path folder(const std::string& plugin = "calltest") {
        return Util::getConfigSubfolder("plugins") / plugin;
    }
    static void png(const std::string& name, int width, int height, double red = 1, double blue = 0,
                    const std::string& plugin = "calltest") {
        cairo_surface_t* s = cairo_image_surface_create(CAIRO_FORMAT_RGB24, width, height);
        cairo_t* cr = cairo_create(s);
        cairo_set_source_rgb(cr, red, 0, blue);
        cairo_paint(cr);
        cairo_destroy(cr);
        ASSERT_EQ(cairo_surface_write_to_png(s, (folder(plugin) / name).string().c_str()), CAIRO_STATUS_SUCCESS);
        cairo_surface_destroy(s);
    }
    /// With gdk-pixbuf: cairo makes no surface which is that wide
    static void pixbuf(const std::string& name, int width, int height, const char* type) {
        GdkPixbuf* p = gdk_pixbuf_new(GDK_COLORSPACE_RGB, false, 8, width, height);
        gdk_pixbuf_fill(p, 0x3366ccffU);
        for (int i = 0; i < std::min(width, height); ++i) {  // Something to compress
            gdk_pixbuf_get_pixels(p)[i * gdk_pixbuf_get_rowstride(p) + 3 * i] = static_cast<guchar>(i * 37);
        }
        GError* e = nullptr;
        ASSERT_TRUE(gdk_pixbuf_save(p, (folder() / name).string().c_str(), type, &e, nullptr)) << (e ? e->message : "");
        g_object_unref(p);
    }
    void add(const std::string& script) { addPlugin("calltest", withBlocks(script), "api=2\npermissions=files\n"); }
    void open() {
        startWindow();
        openPanel();
    }
    Lines toasts() const { return xoj::test::toastTexts(window->getToastOverlay()); }
    /// Until the script has reported this many lines
    void waitForLines(size_t lines) {
        xoj::test::waitFor([&]() { return output().size() >= lines; }, 30);
        runMainLoop(300);  // Nothing comes twice
    }
    double secondsFor(const std::string& command) {
        const auto begin = std::chrono::steady_clock::now();
        run(command);
        return std::chrono::duration<double>(std::chrono::steady_clock::now() - begin).count();
    }
    static double residentMB() {
#ifdef __linux__
        std::ifstream in("/proc/self/statm");
        size_t all = 0, resident = 0;
        in >> all >> resident;
        return static_cast<double>(resident) * static_cast<double>(sysconf(_SC_PAGESIZE)) / 1e6;
#else
        return 0;
#endif
    }
    static guint codeOf(guint keyval) {
        GdkKeymapKey* keys = nullptr;
        int count = 0;
        EXPECT_TRUE(gdk_display_map_keyval(gdk_display_get_default(), keyval, &keys, &count));
        const guint code = count > 0 ? keys[0].keycode : 0;
        g_free(keys);
        return code;
    }
};

// ------------------------------------------------------------------------------------------------- pictures

TEST_F(BlocksRepairs, aSideAboveWhatCairoHoldsIsAnErrorAtOnce) {
    add("cmd('t', function() local ok, message = pcall(xoj.image, 'wide.png') report(tostring(ok) .. ' ' .. "
        "tostring(message)) end)");
    pixbuf("wide.png", 40000, 10, "png");
    open();
    run("t");
    ASSERT_EQ(output().size(), 1U);
    EXPECT_NE(output()[0].find("false"), std::string::npos) << output()[0];
    EXPECT_NE(output()[0].find("32767"), std::string::npos) << output()[0];
    // Unpacking says it too, for who has the bytes from elsewhere
    std::ifstream in(folder() / "wide.png", std::ios::binary);
    DrawingItem item;
    item.type = DrawingItem::Type::Image;
    item.box = {0, 0, 1, 1};
    item.image =
            std::make_shared<const std::string>(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    Drawing::Problem problem;
    EXPECT_FALSE(Drawing::make({item}, problem));
}

/// Other programs show such a file too
TEST_F(BlocksRepairs, aJpegWhichEndsWithinItsPixelsIsTaken) {
    add("cmd('t', function() report(tostring(pcall(xoj.image, 'half.jpg'))) end)");
    pixbuf("half.jpg", 800, 600, "jpeg");
    std::ifstream in(folder() / "half.jpg", std::ios::binary);
    const std::string bytes(std::istreambuf_iterator<char>(in), {});
    std::ofstream(folder() / "half.jpg", std::ios::binary) << bytes.substr(0, bytes.size() * 2 / 3);
    open();
    run("t");
    EXPECT_EQ(output(), Lines{"true"});
}

TEST_F(BlocksRepairs, onReadyIsCalledOnceAndNotFromInsideOfTheCall) {
    add(R"LUA(
local function told(name) return function(ok, message) report(name .. ' ' .. tostring(ok) .. ' ' .. tostring(message)) end end
cmd('t', function()
  local a = xoj.image('a.png', { onReady = told('good') })
  report('returned')
  xoj.image('broken.png', { onReady = told('broken') })  -- Nobody keeps it, and it is told all the same
  report('returned')
end)
cmd('wrong', function() report(tostring(pcall(xoj.image, 'a.png', { onReady = 5 }))) end)
)LUA");
    png("a.png", 40, 30);
    png("broken.png", 400, 300);
    xoj::test::damagePixelsOf(folder() / "broken.png");
    open();
    run("t");
    waitForLines(4);
    Lines lines = output();
    ASSERT_EQ(lines.size(), 4U);
    EXPECT_EQ(lines[0], "returned");
    EXPECT_EQ(lines[1], "returned");
    std::sort(lines.begin() + 2, lines.end());
    EXPECT_EQ(lines[2], "broken false the picture cannot be read");
    EXPECT_EQ(lines[3], "good true nil");
    run("wrong");
    EXPECT_EQ(output().back(), "false");
}

TEST_F(BlocksRepairs, onReadyIsNotCalledAfterThePluginWasLoadedAgain) {
    add("cmd('t', function() xoj.image('a.png', { onReady = function() report('told') end }) report('asked') end)");
    png("a.png", 4000, 3000);
    open();
    // No turn of the main loop in between: the answer is not delivered yet
    ASSERT_TRUE(control->getCommands().run("calltest.t"));
    plugins().reload("calltest");
    runMainLoop(2500);
    EXPECT_EQ(output(), Lines{"asked"});
}

TEST_F(BlocksRepairs, anErrorInOnReadyIsReported) {
    add("cmd('t', function() xoj.image('a.png', { onReady = function() error('after unpacking') end }) end)");
    png("a.png", 40, 30);
    open();
    run("t");
    EXPECT_TRUE(xoj::test::waitFor([&]() { return !messageDialogs().empty(); }));
}

/// The shipped Stamp with a picture of the user whose pixels are damaged
TEST_F(BlocksRepairs, theStampGoesBackToItsOwnPictureAndSaysSo) {
    std::ifstream in(fs::path(PROJECT_SOURCE_DIR) / "plugins/DrawingTools/stamp.lua");
    std::string script(std::istreambuf_iterator<char>(in), {});
    const std::string given = "default = \"stamp.png\"";
    ASSERT_NE(script.find(given), std::string::npos);
    script.replace(script.find(given), given.size(), "default = \"broken.png\"");
    script += "\nxoj.commands.add{ id = 'w', label = 'w', run = function() report(picture.width) end }\n";
    addPlugin("calltest", withBlocks("") + script, "api=2\npermissions=files\n");
    png("stamp.png", 48, 48);
    png("broken.png", 400, 300);
    xoj::test::damagePixelsOf(folder() / "broken.png");
    open();
    EXPECT_TRUE(xoj::test::waitFor([&]() { return !toasts().empty(); }));
    runMainLoop(500);
    EXPECT_EQ(toasts(), Lines{"The picture of the stamp cannot be read"});
    run("w");
    EXPECT_EQ(output(), Lines{"48"});
}

TEST_F(BlocksRepairs, aPluginHoldsAtMost100MegapixelsOfPictures) {
    add(R"LUA(
local all = {}
cmd('t', function()
  for i = 1, 24 do
    local ok, image = pcall(xoj.image, 'a.png')
    if not ok then report(i .. ' ' .. image) return end
    all[i] = image
  end
  report('all')
end)
cmd('go', function() all = {} report(tostring(pcall(xoj.image, 'a.png'))) end)
)LUA");
    png("a.png", 4000, 3000);
    open();
    run("t");
    ASSERT_EQ(output().size(), 1U);
    EXPECT_EQ(output()[0].rfind("9 ", 0), 0U) << output()[0];
    EXPECT_NE(output()[0].find("100 megapixels"), std::string::npos) << output()[0];
    run("go");
    EXPECT_EQ(output().back(), "true");
}

/// A plugin which looks through a folder and keeps nothing
TEST_F(BlocksRepairs, picturesWhichTheScriptLetsGoAreLetGo) {
    add("cmd('t', function() for i = 1, 24 do local image = xoj.image('a.png') end report('done') end)");
    png("a.png", 4000, 3000);
    open();
    const double before = residentMB();
    run("t");
    EXPECT_EQ(output(), Lines{"done"});
    runMainLoop(8000);
    EXPECT_LT(residentMB() - before, 500) << "at most the 100 megapixels of the limit, of 24 pictures";
}

/// 12 megapixels which take as long to unpack as a photograph: a plain colour is unpacked at once
void writePhotograph(const fs::path& file) {
    GdkPixbuf* p = gdk_pixbuf_new(GDK_COLORSPACE_RGB, false, 8, 4000, 3000);
    guint32 noise = 1;
    for (int y = 0; y < 3000; ++y) {
        guchar* line = gdk_pixbuf_get_pixels(p) + y * gdk_pixbuf_get_rowstride(p);
        for (int x = 0; x < 3 * 4000; ++x) {
            noise = noise * 1103515245U + 12345U;
            line[x] = static_cast<guchar>((x + y) / 80 + (noise >> 27));
        }
    }
    GError* error = nullptr;
    ASSERT_TRUE(gdk_pixbuf_save(p, file.string().c_str(), "jpeg", &error, nullptr)) << (error ? error->message : "");
    g_object_unref(p);
}

TEST_F(BlocksRepairs, aPictureWhichIsWaitedForGoesFirst) {
    add(R"LUA(
local big, small
local function insert(image)
  xoj.document.edit('x', function()
    xoj.document.currentPage().layerInUse:insert{kind = 'image', image = image, x = 1, y = 1, width = 40, height = 30}
  end)
  report('done')
end
cmd('one', function() big = xoj.image('a.jpg') insert(big) end)
cmd('many', function()
  -- Each is to be told how it went, so each is unpacked, kept or not
  for i = 1, 30 do xoj.image('a.jpg', { onReady = function() end }) end
  small = xoj.image('small.png')
end)
cmd('insert', function() insert(small) end)
)LUA");
    writePhotograph(folder() / "a.jpg");
    png("small.png", 40, 30);
    open();
    // What one large picture takes on this computer: the measure for the small one
    const double one = secondsFor("one");
    // More than the threads which GLib has for this
    run("many");
    const double seconds = secondsFor("insert");
    EXPECT_EQ(output(), (Lines{"done", "done"}));
    std::cout << "[ TIME     ] the insert took " << seconds << " s, a large picture alone " << one << " s\n";
    // Behind the others it waits for three rounds of them or more
    EXPECT_LT(seconds, 2 * one + 0.3);
}

/// The copy which is made for the screen beside the window is of the picture before: it is not for the new one
TEST_F(BlocksRepairs, aCopyOfThePictureBeforeIsNotShownForTheNewOne) {
    add(R"LUA(
local red, blue = xoj.image('red.png'), xoj.image('blue.png')
local function show(image) set{ { kind = 'picture', id = 'p', label = 'x', image = image } } end
set{ { kind = 'label', text = 'x' } }
cmd('red', function() show(red) end)
cmd('blue', function() show(blue) end)
)LUA");
    png("red.png", 4000, 3000);
    png("blue.png", 4000, 3000, 0, 1);
    open();
    runMainLoop(2500);  // Both are unpacked
    for (int round = 0; round < 3; ++round) {
        ASSERT_TRUE(control->getCommands().run("calltest.red"));
        GdkFrameClock* clock = gtk_widget_get_frame_clock(GTK_WIDGET(gtkWindow()));
        const gint64 frame = gdk_frame_clock_get_frame_counter(clock);
        gtk_widget_queue_draw(GTK_WIDGET(gtkWindow()));
        // One frame, in which the copy is begun
        while (!block("picture p") || gdk_frame_clock_get_frame_counter(clock) < frame + 1) {
            g_main_context_iteration(nullptr, true);
        }
        run("blue");
        runMainLoop(1500);
        settle();
        const auto pixels = pixelsOf(block("picture p"));
        EXPECT_GT(std::count(pixels.begin(), pixels.end(), 0xff0000ffU), 0) << round;
        EXPECT_EQ(std::count(pixels.begin(), pixels.end(), 0xffff0000U), 0) << round;
    }
}

TEST_F(BlocksRepairs, aPanelWhichIsGoneIsNotToldThatItsPictureIsReady) {
    const xoj::sidebar_test::PoisonFreedMemory poison;
    add(R"LUA(
cmd('show', function() set{ { kind = 'picture', id = 'p', label = 'x', image = xoj.image('a.png') } } end)
cmd('away', function() p:remove() end)
)LUA");
    png("a.png", 4000, 4000);
    open();
    run("show");
    run("away");
    runMainLoop(2500);
    SUCCEED();
}

// ------------------------------------------------------------------------------------------------- the bar

TEST_F(BlocksRepairs, theBarMovesOnlyWhileItIsOnScreenAndNobodyKnowsHowFar) {
    add(R"LUA(
local function show(value) set{ { kind = 'progress', id = 'p', label = 'Working', value = value } } end
show()
cmd('half', function() show(0.5) end)
cmd('on', function() show() end)
)LUA");
    open();
    GtkWidget* bar = findWidget(block("progress p"), [](GtkWidget* w) { return GTK_IS_PROGRESS_BAR(w); });
    ASSERT_TRUE(bar);
    const auto moving = [bar]() { return g_object_get_data(G_OBJECT(bar), "xoj-moving") != nullptr; };
    EXPECT_TRUE(moving());
    control->getSidebar()->selectTab(xoj::sidebar::PAGES_TAB);
    settle();
    EXPECT_FALSE(moving()) << "in a hidden panel";
    openPanel();
    EXPECT_TRUE(moving());
    run("half");
    EXPECT_FALSE(moving()) << "a value came";
    run("on");
    GtkSettings* settings = gtk_widget_get_settings(bar);
    gboolean animations = true;
    g_object_get(settings, "gtk-enable-animations", &animations, nullptr);
    g_object_set(settings, "gtk-enable-animations", false, nullptr);
    EXPECT_FALSE(moving()) << "animations are off";
    g_object_set(settings, "gtk-enable-animations", true, nullptr);
    EXPECT_TRUE(moving());
    g_object_set(settings, "gtk-enable-animations", animations, nullptr);
}

// ------------------------------------------------------------------------------------------------- keys

class BlocksRepairsKeys: public BlocksRepairs {
protected:
    void SetUp() override {
        BlocksRepairs::SetUp();
        startWith(withBlocks(R"LUA(
local function say(what) return function() report(what) end end
set{ { kind = 'button', id = 'a', label = 'One', key = '1', run = say('1') },
     { kind = 'button', id = 'b', label = 'Two', key = '2', run = say('2') },
     { kind = 'button', id = 'm', label = 'M', key = 'm', run = say('m') } }
)LUA"));
        letButtonsAge();
        ASSERT_TRUE(gtk_widget_grab_focus(block("button a")));
        settle();
    }
    Lines press(guint keyval, guint placeOf, GdkModifierType state = GdkModifierType(0)) {
        const size_t before = output().size();
        key(keyval, state, codeOf(placeOf));
        const Lines all = output();
        return Lines(all.begin() + static_cast<std::ptrdiff_t>(before), all.end());
    }
};

TEST_F(BlocksRepairsKeys, shiftPassesForADigit) {
    EXPECT_EQ(press(GDK_KEY_1, GDK_KEY_1, GDK_SHIFT_MASK), Lines{"1"}) << "French";
    EXPECT_EQ(press(GDK_KEY_exclam, GDK_KEY_1, GDK_SHIFT_MASK), Lines{});
    EXPECT_EQ(press(GDK_KEY_M, GDK_KEY_m, GDK_SHIFT_MASK), Lines{});
}

TEST_F(BlocksRepairsKeys, aKeyWithoutLatinLettersIsFoundByItsPlace) {
    EXPECT_EQ(press(GDK_KEY_Cyrillic_softsign, GDK_KEY_m), Lines{"m"});
    EXPECT_EQ(press(GDK_KEY_slash, GDK_KEY_2), Lines{"2"}) << "Thai: a sign on the number row";
}

TEST_F(BlocksRepairsKeys, aSignOfALatinLayoutIsFoundByItsPlaceOnTheNumberRowOnly) {
    EXPECT_EQ(press(GDK_KEY_ampersand, GDK_KEY_1), Lines{"1"}) << "French";
    EXPECT_EQ(press(GDK_KEY_eacute, GDK_KEY_2), Lines{"2"}) << "French";
    EXPECT_EQ(press(GDK_KEY_comma, GDK_KEY_m), Lines{});
}

TEST_F(BlocksRepairsKeys, aKeyWhichGoesUpAsAnotherSignIsNotHeld) {
    const guint code = codeOf(GDK_KEY_1);
    keyDown(GDK_KEY_1, GdkModifierType(0), code);
    keyUp(GDK_KEY_ampersand, code);
    keyDown(GDK_KEY_1, GdkModifierType(0), code);
    keyUp(GDK_KEY_1, code);
    EXPECT_EQ(output(), (Lines{"1", "1"}));
}

// ------------------------------------------------------------------------------------------------- Flashcards

class BlocksRepairsCards: public BlocksRepairs {
protected:
    Text* write(const std::string& words, const std::string& data = "", double down = 60) {
        auto text = std::make_unique<Text>();
        text->setText(words);
        text->move(60, down);
        if (!data.empty()) {
            text->setExtras(xoj::PluginData("Flashcards").with(text->getExtras(), data));
        }
        Text* written = text.get();
        const PageRef on = control->getDocument()->getPage(0);
        xoj::undo::insertAsStep(*control->getDocument(), *control->getUndoRedoHandler(), on, *on->getSelectedLayer(),
                                std::move(text));
        settle();
        return written;
    }
    void startCards() {
        std::ifstream in(fs::path(PROJECT_SOURCE_DIR) / "plugins/Flashcards/main.lua");
        addPlugin("Flashcards", std::string(std::istreambuf_iterator<char>(in), {}), "api=2\npermissions=\n");
        startWindow();
        openPanel("Flashcards.cards");
    }
    void again() {
        plugins().reload("Flashcards");
        settle();
        openPanel("Flashcards.cards");
    }
    void rateGood() {
        letButtonsAge();
        click("Show answer");
        letButtonsAge();
        click("Good");
    }
    /// An edit puts another element in the place of the one which was written
    std::string firstData() const {
        const auto* element = control->getDocument()->getPage(0)->getSelectedLayer()->getElementsView().front();
        const std::string* data = xoj::PluginData("Flashcards").find(element->getExtras());
        return data ? *data : "";
    }
};

/// What a file says is not to be trusted
TEST_F(BlocksRepairsCards, otherDataInTheFileCountsAsNothing) {
    startCards();
    const char* const others[] = {R"({"known":"many"})", "5", R"({"known":-3})", R"({"known":[1]})", "{"};
    double down = 60;
    for (const char* data: others) {
        write("Capital of Peru :: Lima", data, down += 40);
    }
    again();
    EXPECT_TRUE(messageDialogs().empty()) << "an error is shown";
    EXPECT_TRUE(content() && block("label front")) << "no card is asked";
}

TEST_F(BlocksRepairsCards, aRatingStartsFromWhatTheTextHasNow) {
    startCards();
    Text* card = write("Capital of Peru :: Lima", R"({"known":2.5})");
    again();
    card->setExtras(xoj::PluginData("Flashcards").with(card->getExtras(), R"({"known":7})"));
    rateGood();
    EXPECT_NE(firstData().find('8'), std::string::npos) << firstData();
}

TEST_F(BlocksRepairsCards, aRatingWhichCannotBeKeptIsSaid) {
    startCards();
    write("Capital of Peru :: Lima");
    // All the room which the plugin has in a document
    write("notes", "\"" + std::string(xoj::PluginData::MAX_BYTES_PER_DOCUMENT, 'x') + "\"", 200);
    again();
    rateGood();
    ASSERT_FALSE(toasts().empty());
    EXPECT_EQ(toasts().back().rfind("The rating could not be kept: ", 0), 0U) << toasts().back();
}

}  // namespace
#endif
