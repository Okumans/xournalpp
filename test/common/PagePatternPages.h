/*
 * Xournal++
 *
 * Pages with a given paper, made as a file makes them: the tests of the page patterns ask nothing of how a PageType
 * holds its pattern.
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <fstream>
#include <memory>
#include <string>

#include <gtest/gtest.h>

#include "control/xojfile/LoadHandler.h"
#include "model/Document.h"
#include "model/XojPage.h"

#include "filesystem.h"

namespace xoj::test {

inline constexpr double PATTERN_PAGE_WIDTH = 200.0;
inline constexpr double PATTERN_PAGE_HEIGHT = 240.0;

/// One page, or what cannot be loaded. `style` and `config` go into the file as they are
inline std::unique_ptr<Document> documentWithPaper(const fs::path& folder, const std::string& style,
                                                   const std::string& config = "",
                                                   const std::string& color = "#ffffffff",
                                                   double width = PATTERN_PAGE_WIDTH,
                                                   double height = PATTERN_PAGE_HEIGHT) {
    const fs::path file = folder / "paper.xopp";
    std::ofstream(file, std::ios::binary)
            << R"(<?xml version="1.0" standalone="no"?><xournal creator="test" fileversion="4">)"
            << R"(<page width=")" << width << R"(" height=")" << height << R"(">)"
            << R"(<background type="solid" color=")" << color << R"(" style=")" << style << R"(")"
            << (config.empty() ? std::string() : " config=\"" + config + "\"") << "/><layer/></page></xournal>";
    return LoadHandler{}.loadDocument(file);
}

}  // namespace xoj::test
