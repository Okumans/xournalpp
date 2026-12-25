/*
 * Xournal++
 *
 * This file is part of the Xournal UnitTests
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#include <utility>
#include <vector>

#include <config-test.h>
#include <glib.h>
#include <gtest/gtest.h>

#include "model/LineStyle.h"
#include "util/serializing/BinObjectEncoding.h"
#include "util/serializing/ObjectInputStream.h"
#include "util/serializing/ObjectOutputStream.h"


TEST(LineStyle, testLineStyle) {
    LineStyle ls;

    EXPECT_EQ(ls.hasDashes(), false);
    EXPECT_EQ(ls.getDashes().empty(), true);

    const double data2[] = {6, 2};
    ls.setDashes(std::vector<double>(data2, data2 + 2));
    const auto& dashes = ls.getDashes();
    EXPECT_EQ(!dashes.empty(), true);
    EXPECT_EQ(dashes.size(), 2);
    EXPECT_EQ(dashes, std::vector<double>(data2, data2 + 2));
    EXPECT_EQ(ls.hasDashes(), true);
}

// The clipboard hands patterns over without StrokeStyle::parseStyle
TEST(LineStyle, ReadingDropsAPatternWhichCannotBeDrawn) {
    for (const auto& [dashes, kept]:
         {std::pair{std::vector<double>{0, 0}, false}, std::pair{std::vector<double>{-1, 2}, false},
          std::pair{std::vector<double>{6, 3}, true}}) {
        LineStyle written;
        written.setDashes(std::vector<double>(dashes));
        ObjectOutputStream out(new BinObjectEncoding());
        written.serialize(out);
        GString* data = out.stealData();
        ObjectInputStream in;
        ASSERT_TRUE(in.read(data->str, data->len));
        LineStyle read;
        read.readSerialized(in);
        g_string_free(data, TRUE);  // the stream reads from it
        EXPECT_EQ(read.hasDashes(), kept) << dashes[0];
    }
}
