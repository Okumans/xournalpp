#include "LineStyle.h"

#include <algorithm>  // for all_of, max
#include <cmath>      // for isfinite
#include <cstring>    // for memcpy
#include <numeric>    // for accumulate
#include <vector>     // for vector

#include <glib.h>  // for g_free, g_malloc

#include "util/serializing/ObjectInputStream.h"   // for ObjectInputStream
#include "util/serializing/ObjectOutputStream.h"  // for ObjectOutputStream


LineStyle::LineStyle() = default;

LineStyle::~LineStyle() = default;

auto LineStyle::operator==(const LineStyle& rhs) const -> bool { return dashes == rhs.dashes; }

void LineStyle::serialize(ObjectOutputStream& out) const {
    out.writeObject("LineStyle");

    out.writeData(this->dashes);

    out.endObject();
}

void LineStyle::readSerialized(ObjectInputStream& in) {
    in.readObject("LineStyle");

    in.readData(dashes);
    if (!canDraw(dashes)) {
        dashes.clear();
    }

    in.endObject();
}

auto LineStyle::canDraw(const std::vector<double>& dashes) -> bool {
    // Files hold two decimals
    constexpr double MIN_PERIOD = 0.01;
    return std::all_of(dashes.begin(), dashes.end(), [](double d) { return std::isfinite(d) && d >= 0; }) &&
           std::accumulate(dashes.begin(), dashes.end(), 0.0) >= MIN_PERIOD;
}

auto LineStyle::getDashes() const -> const std::vector<double>& { return dashes; }

void LineStyle::setDashes(std::vector<double>&& dashes) { this->dashes = std::move(dashes); }

auto LineStyle::hasDashes() const -> bool { return !dashes.empty(); }

auto LineStyle::scaled(double factor) const -> LineStyle {
    LineStyle res = *this;
    for (double& dash: res.dashes) {
        // Files hold two decimals, and a pattern of nothing but zeros cannot be drawn
        dash = dash > 0 ? std::max(dash * factor, 0.01) : dash;
    }
    return res;
}
