#include "util/LanguageOverride.h"

#include <cstdlib>   // for getenv, setenv, unsetenv
#include <optional>  // for optional

namespace {
constexpr const char* VARIABLE = "LANGUAGE";

void setVariable(const char* value) {
#ifdef _WIN32
    _putenv_s(VARIABLE, value ? value : "");  // An empty value removes the variable
#else
    if (value) {
        setenv(VARIABLE, value, 1);
    } else {
        unsetenv(VARIABLE);
    }
#endif
}
}  // namespace

void xoj::util::overrideLanguage(const std::string& language) {
    /// While a language is set: what the variable held before
    static std::optional<std::optional<std::string>> before;

    if (!language.empty()) {
        if (!before) {
            const char* value = std::getenv(VARIABLE);
            before = value ? std::optional<std::string>(value) : std::nullopt;
        }
        setVariable(language.c_str());
    } else if (before) {
        setVariable(*before ? (*before)->c_str() : nullptr);
        before.reset();
    }
}
