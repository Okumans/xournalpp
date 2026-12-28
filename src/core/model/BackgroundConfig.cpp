#include "BackgroundConfig.h"

#include <cmath>    // for isfinite
#include <cstddef>  // for size_t
#include <sstream>  // for istringstream, basic_ios::imbue, basi...
#include <utility>  // for pair
#include <vector>   // for vector

#include "util/StringUtils.h"   // for StringUtils
#include "util/serdesstream.h"  // for serdes_stream

using std::string;

BackgroundConfig::BackgroundConfig(const string& config) {
    for (const string& s: StringUtils::split(config, ',')) {
        size_t dotPos = s.find_last_of('=');
        if (dotPos != string::npos) {
            string key = s.substr(0, dotPos);
            string value = s.substr(dotPos + 1);
            data[key] = value;
        }
    }
}

BackgroundConfig::~BackgroundConfig() = default;

auto BackgroundConfig::loadValue(const string& key, string& value) const -> bool {
    auto it = data.find(key);
    if (it != this->data.end()) {
        value = it->second;
        return true;
    }

    return false;
}

namespace {
/// The number which the whole of `str` is, but for blanks around it. Else `value` is left alone
template <class T>
bool readNumber(const string& str, T& value, std::ios_base::fmtflags base = std::ios_base::dec) {
    auto valueStream = serdes_stream<std::istringstream>(str);
    valueStream.setf(base, std::ios_base::basefield);
    T read{};
    if (!(valueStream >> read) || !(valueStream >> std::ws).eof()) {
        return false;
    }
    value = read;
    return true;
}
}  // namespace

auto BackgroundConfig::loadValue(const string& key, int& value) const -> bool {
    string str;
    return loadValue(key, str) && readNumber(str, value);
}

auto BackgroundConfig::loadValue(const string& key, double& value) const -> bool {
    string str;
    double read = 0;
    // libc++ reads "0x10" as 16, libstdc++ does not: a file has to look the same everywhere
    if (!loadValue(key, str) || str.find_first_of("xX") != string::npos || !readNumber(str, read) ||
        !std::isfinite(read)) {
        return false;
    }
    value = read;
    return true;
}

auto BackgroundConfig::loadValueHex(const string& key, uint32_t& value) const -> bool {
    string str;
    // A stream reads "-1" as the largest number
    return loadValue(key, str) && str.find('-') == string::npos && readNumber(str, value, std::ios_base::hex);
}
