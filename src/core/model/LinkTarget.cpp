#include "LinkTarget.h"

#include <algorithm>     // for all_of, find
#include <array>         // for array
#include <charconv>      // for from_chars, to_chars
#include <mutex>         // for mutex, lock_guard
#include <random>        // for mt19937_64, random_device
#include <system_error>  // for errc
#include <utility>       // for move

#include <glib.h>  // for g_ascii_strncasecmp

#include "util/PlaceholderString.h"  // for PlaceholderString
#include "util/Util.h"               // for npos
#include "util/i18n.h"               // for _F, FS, _

#include "LinkDestination.h"  // for LinkDestination

namespace {
constexpr std::string_view PAGE_ADDRESS = "#page=";
constexpr std::string_view CLIPBOARD_URL = "url:";
constexpr std::string_view CLIPBOARD_PAGE = "page:";
constexpr std::array<std::string_view, 2> WEB_PREFIXES = {"http://", "https://"};

bool startsWith(std::string_view text, std::string_view prefix) { return text.substr(0, prefix.size()) == prefix; }

bool isDigit(char c) { return c >= '0' && c <= '9'; }
bool isAsciiLetter(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
bool isBlank(char c) { return c == ' ' || (c >= '\t' && c <= '\r'); }

std::string_view trimmed(std::string_view text) {
    while (!text.empty() && isBlank(text.front())) {
        text.remove_prefix(1);
    }
    while (!text.empty() && isBlank(text.back())) {
        text.remove_suffix(1);
    }
    return text;
}

template <typename T>
std::optional<T> parseNumber(std::string_view text) {
    T value{};
    if (text.empty() || !std::all_of(text.begin(), text.end(), isDigit)) {
        return std::nullopt;
    }
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    return error == std::errc{} && end == text.data() + text.size() ? std::optional<T>(value) : std::nullopt;
}

/// No address has control characters. In a file or from a plugin they could hide a part of one behind line breaks, or
/// make a notebook that cannot be read again.
bool isControl(char c) { return static_cast<unsigned char>(c) < 0x20 || c == 0x7f; }

std::string withoutControlCharacters(std::string text) {
    std::erase_if(text, isControl);
    return text;
}

std::string describePage(size_t number) { return FS(_F("Go to page {1}") % static_cast<int64_t>(number + 1)); }

class AddressWriter final: public LinkWriter {
public:
    void writeUrl(const std::string& url) override { address = url; }
    void writePage(size_t number) override { address = std::string(PAGE_ADDRESS) + std::to_string(number + 1); }
    std::string address;
};

/// The scheme at the start of what the user typed, without the colon
std::string_view schemeOf(std::string_view typed) {
    const auto colon = typed.find(':');
    if (colon == std::string_view::npos || colon == 0 || !isAsciiLetter(typed[0])) {
        return {};
    }
    const auto scheme = typed.substr(0, colon);
    // A dot is allowed in a scheme, but none in use has one: that is the name of a host
    const bool valid = std::all_of(scheme.begin(), scheme.end(),
                                   [](char c) { return isAsciiLetter(c) || isDigit(c) || c == '+' || c == '-'; });
    if (!valid) {
        return {};
    }
    // "localhost:8080/start" is a host with a port, "tel:112" is not
    const auto rest = typed.substr(colon + 1);
    const auto port = rest.substr(0, rest.find_first_of("/?#"));
    constexpr std::array<std::string_view, 3> NUMBER_SCHEMES = {"tel", "sms", "callto"};
    if (parseNumber<uint16_t>(port) &&
        std::find(NUMBER_SCHEMES.begin(), NUMBER_SCHEMES.end(), scheme) == NUMBER_SCHEMES.end()) {
        return {};
    }
    return scheme;
}
}  // namespace

PageId newPageId() {
    // Pages are also made by jobs in other threads
    static std::mutex mutex;
    static std::mt19937_64 engine{std::random_device{}()};
    std::lock_guard lock(mutex);
    PageId id = 0;
    while (id == 0) {
        id = engine();
    }
    return id;
}

bool sameTarget(const LinkTargetPtr& a, const LinkTargetPtr& b) { return a == b || (a && b && a->equals(*b)); }

std::optional<LinkTargetPtr> commonTarget(const std::vector<LinkTargetPtr>& targets) {
    if (targets.empty()) {
        return LinkTargetPtr{};
    }
    const bool same = std::all_of(targets.begin(), targets.end(),
                                  [&](const LinkTargetPtr& t) { return sameTarget(t, targets.front()); });
    return same ? std::optional(targets.front()) : std::nullopt;
}

UrlTarget::UrlTarget(std::string url): url(withoutControlCharacters(std::move(url))) {}

void UrlTarget::follow(LinkNavigator& navigator) const { navigator.openUrl(this->url); }
std::string UrlTarget::describe(const PageNumbers&) const { return this->url; }
void UrlTarget::write(LinkWriter& writer, const PageNumbers&) const { writer.writeUrl(this->url); }
bool UrlTarget::isWithin(const PageNumbers&) const { return true; }
std::string UrlTarget::toClipboardText() const { return std::string(CLIPBOARD_URL) + this->url; }
bool UrlTarget::equals(const LinkTarget& other) const {
    const auto* o = dynamic_cast<const UrlTarget*>(&other);
    return o && o->url == this->url;
}

PageTarget::PageTarget(PageId page): page(page) {}

void PageTarget::follow(LinkNavigator& navigator) const { navigator.showPage(this->page); }
std::string PageTarget::describe(const PageNumbers& pages) const {
    const auto number = pages.numberOf(this->page);
    return number ? describePage(*number) : std::string(_("The page is not in this notebook"));
}
void PageTarget::write(LinkWriter& writer, const PageNumbers& pages) const {
    if (const auto number = pages.numberOf(this->page)) {
        writer.writePage(*number);
    }
}
bool PageTarget::isWithin(const PageNumbers& pages) const { return pages.numberOf(this->page).has_value(); }
std::string PageTarget::toClipboardText() const { return std::string(CLIPBOARD_PAGE) + std::to_string(this->page); }
bool PageTarget::equals(const LinkTarget& other) const {
    const auto* o = dynamic_cast<const PageTarget*>(&other);
    return o && o->page == this->page;
}

PdfPageTarget::PdfPageTarget(std::shared_ptr<const LinkDestination> destination): destination(std::move(destination)) {}

void PdfPageTarget::follow(LinkNavigator& navigator) const { navigator.showPdfDestination(*this->destination); }
std::string PdfPageTarget::describe(const PageNumbers& pages) const {
    const size_t pdfPage = this->destination->getPdfPage();
    if (pdfPage == npos) {
        return {};
    }
    const auto number = pages.numberOfPdfPage(pdfPage);
    return number ? describePage(*number) :
                    FS(_F("PDF page {1} (not in this document)") % static_cast<int64_t>(pdfPage + 1));
}
void PdfPageTarget::write(LinkWriter& writer, const PageNumbers& pages) const {
    if (const auto number = pages.numberOfPdfPage(this->destination->getPdfPage())) {
        writer.writePage(*number);
    }
}
bool PdfPageTarget::isWithin(const PageNumbers& pages) const {
    return pages.numberOfPdfPage(this->destination->getPdfPage()).has_value();
}
std::string PdfPageTarget::toClipboardText() const { return {}; }
bool PdfPageTarget::equals(const LinkTarget& other) const {
    const auto* o = dynamic_cast<const PdfPageTarget*>(&other);
    return o && o->destination == this->destination;
}

LinkTargetPtr linkFromPdf(std::shared_ptr<const LinkDestination> destination) {
    if (!destination) {
        return nullptr;
    }
    if (auto uri = destination->getURI()) {
        return std::make_shared<UrlTarget>(*std::move(uri));
    }
    return std::make_shared<PdfPageTarget>(std::move(destination));
}

std::string toLinkAddress(const LinkTargetPtr& target, const PageNumbers& pages) {
    return target ? toLinkAddress(*target, pages) : std::string();
}

std::string toLinkAddress(const LinkTarget& target, const PageNumbers& pages) {
    AddressWriter writer;
    target.write(writer, pages);
    return std::move(writer.address);
}

LinkTargetPtr linkFromAddress(std::string_view address, const PageNumbers& pages) {
    if (address.empty()) {
        return nullptr;
    }
    if (startsWith(address, PAGE_ADDRESS)) {
        if (const auto number = parseNumber<size_t>(address.substr(PAGE_ADDRESS.size())); number && *number > 0) {
            const auto page = pages.pageAt(*number - 1);
            return std::make_shared<PageTarget>(page ? *page : newPageId());
        }
    }
    return std::make_shared<UrlTarget>(std::string(address));
}

LinkTargetPtr linkFromClipboardText(std::string_view text) {
    if (startsWith(text, CLIPBOARD_URL)) {
        return std::make_shared<UrlTarget>(std::string(text.substr(CLIPBOARD_URL.size())));
    }
    if (startsWith(text, CLIPBOARD_PAGE)) {
        if (const auto page = parseNumber<PageId>(text.substr(CLIPBOARD_PAGE.size()))) {
            return std::make_shared<PageTarget>(*page);
        }
    }
    return nullptr;
}

LinkTargetPtr linkFromWebAddress(std::string_view text) {
    text = trimmed(text);
    const bool web = std::any_of(WEB_PREFIXES.begin(), WEB_PREFIXES.end(), [&](std::string_view prefix) {
        return text.size() > prefix.size() && g_ascii_strncasecmp(text.data(), prefix.data(), prefix.size()) == 0;
    });
    // Nothing in between either: that would be a sentence with an address in it
    const bool single = std::none_of(text.begin(), text.end(), [](char c) { return isBlank(c) || isControl(c); });
    return web && single ? std::make_shared<UrlTarget>(std::string(text)) : nullptr;
}

std::string completeAddress(std::string_view typed) {
    typed = trimmed(typed);
    const std::string address(typed);
    if (address.empty() || startsWith(typed, PAGE_ADDRESS) || !schemeOf(typed).empty()) {
        return address;
    }
    if (startsWith(typed, "//")) {
        return "https:" + address;
    }
    const auto at = typed.find('@');
    if (at != std::string_view::npos && at > 0 && typed.find_first_of("/: ") == std::string_view::npos) {
        return "mailto:" + address;
    }
    return "https://" + address;
}
