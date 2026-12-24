/*
 * Xournal++
 *
 * This file is part of the Xournal UnitTests
 *
 * The fonts shipped with the program, as the layouts of document text see them
 *
 * @license GNU GPLv2 or later
 */

#include <string>
#include <system_error>
#include <thread>
#include <vector>

#include <config-test.h>
#include <gtest/gtest.h>
#include <pango/pangocairo.h>

#include "model/Font.h"
#include "model/Link.h"
#include "model/Text.h"
#include "util/PathUtil.h"

#include "filesystem.h"

#if defined(__linux__)
#include <fontconfig/fontconfig.h>
#include <pango/pangofc-font.h>
#endif

namespace {

struct RunFont {
    std::string family;  ///< of the font which was loaded, not of the one asked for
    std::string file;    ///< only known where fontconfig provides the fonts
};

std::vector<RunFont> runFonts(PangoLayout* layout, const char* text) {
    pango_layout_set_text(layout, text, -1);
    std::vector<RunFont> fonts;
    PangoLayoutIter* iter = pango_layout_get_iter(layout);
    do {
        const PangoLayoutRun* run = pango_layout_iter_get_run_readonly(iter);
        if (!run) {
            continue;
        }
        PangoFont* font = run->item->analysis.font;
        PangoFontDescription* desc = pango_font_describe(font);
        RunFont result{pango_font_description_get_family(desc), {}};
        pango_font_description_free(desc);
#if defined(__linux__)
        if (PANGO_IS_FC_FONT(font)) {
            FcChar8* file = nullptr;
            if (FcPatternGetString(pango_fc_font_get_pattern(PANGO_FC_FONT(font)), FC_FILE, 0, &file) ==
                FcResultMatch) {
                result.file = reinterpret_cast<const char*>(file);
            }
        }
#endif
        fonts.push_back(result);
    } while (pango_layout_iter_next_run(iter));
    pango_layout_iter_free(iter);
    return fonts;
}

std::vector<RunFont> textRuns(const char* text) {
    Text element;
    element.setFont(XojFont("Excalifont", 12));
    return runFonts(element.createPangoLayout().get(), text);
}

std::vector<RunFont> linkRuns(const char* text) {
    Link element;
    element.setFont(XojFont("Excalifont", 12));
    return runFonts(element.createPangoLayout().get(), text);
}

/// The font must be the one of this source or build tree: a copy installed on the machine must not make the test pass
void expectShippedExcalifont(const std::vector<RunFont>& runs) {
    ASSERT_EQ(runs.size(), 1U);
    EXPECT_EQ(runs.front().family, "Excalifont");
#if defined(__linux__)
    const fs::path file = runs.front().file;
    ASSERT_FALSE(file.empty());
    std::error_code error;  // only one of the two trees may have a copy
    EXPECT_TRUE(fs::equivalent(file, fs::path(PROJECT_SOURCE_DIR) / "fonts" / "Excalifont-Regular.ttf", error) ||
                fs::equivalent(file, fs::path(PROJECT_BINARY_DIR) / "fonts" / "Excalifont-Regular.ttf", error))
            << file;
#endif
}

}  // namespace

TEST(ShippedFont, isUsedByLayoutsOfTheMainThread) {
    expectShippedExcalifont(textRuns("Hello"));
    expectShippedExcalifont(linkRuns("Hello"));
}

// Pango has one default font map per thread, and pages are rendered, exported and saved on worker threads
TEST(ShippedFont, isUsedByLayoutsOfAnotherThread) {
    std::vector<RunFont> text;
    std::vector<RunFont> link;
    std::thread([&] {
        text = textRuns("Hello");
        link = linkRuns("Hello");
    }).join();
    expectShippedExcalifont(text);
    expectShippedExcalifont(link);
}

#if defined(__linux__)
TEST(ShippedFont, leavesOtherScriptsToAFallbackFont) {
    constexpr const char* THAI = "สวัสดี";
    Text sans;
    sans.setFont(XojFont("Sans", 12));
    auto reference = sans.createPangoLayout();
    pango_layout_set_text(reference.get(), THAI, -1);
    if (pango_layout_get_unknown_glyphs_count(reference.get()) != 0) {
        GTEST_SKIP() << "No font for Thai on this machine";
    }

    const auto runs = textRuns((std::string("Hello ") + THAI).c_str());
    ASSERT_GE(runs.size(), 2U);
    EXPECT_EQ(runs.front().family, "Excalifont");
    EXPECT_NE(runs.back().family, "Excalifont");

    Text element;
    element.setFont(XojFont("Excalifont", 12));
    auto layout = element.createPangoLayout();
    pango_layout_set_text(layout.get(), THAI, -1);
    EXPECT_EQ(pango_layout_get_unknown_glyphs_count(layout.get()), 0);
}
#endif
