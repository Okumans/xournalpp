/*
 * Xournal++
 *
 * The kinds of fields of a form: their options, their values, and what is made of a stored value which does not fit
 *
 * @license GNU GPLv2 or later
 */

#include <algorithm>
#include <optional>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "gui/form/Field.h"

using namespace xoj::form;
namespace json = xoj::json;

namespace {

json::Object parse(const std::string& text) {
    std::string error;
    auto value = json::parse(text, &error);
    EXPECT_TRUE(value) << text << ": " << error;
    return value ? std::get<json::Object>(value->data) : json::Object{};
}
json::Value value(const std::string& text) { return std::get<json::Array>(json::parse("[" + text + "]")->data)[0]; }
std::string print(const json::Value& v) { return json::write(v).value_or("?"); }
std::string print(const std::optional<json::Value>& v) { return v ? print(*v) : "none"; }

std::shared_ptr<const Field> make(const std::string& kind, const std::string& options) {
    return readField(parse(R"({"id": "a", "label": "A", "kind": ")" + kind + "\"" +
                           (options.empty() ? "" : ", " + options) + "}"));
}
std::string problemOf(const std::string& field) {
    try {
        readField(parse(field));
    } catch (const FormError& e) {
        return e.what();
    }
    return "";
}

struct Kind {
    const char* kind;
    const char* options;
    const char* defaultValue;
    std::vector<std::pair<const char*, const char*>> accepted;  ///< and what is kept
    std::vector<const char*> refused;
    std::vector<std::pair<const char*, const char*>> repaired;  ///< Stored under other options
    const char* values;
};

const std::vector<Kind> KINDS = {
        {"switch", "", "false", {{"true", "true"}}, {"1", "\"true\"", "null"}, {{"1", "false"}}, "true or false"},
        {"text",
         "",
         "\"\"",
         {{"\"ä b\"", "\"ä b\""}, {"\"a\\nb\"", "\"a b\""}},
         {"1"},
         {{"\"a\\nb\"", "\"a b\""}, {"3", "\"\""}},
         "a text of one line of at most 65000 letters and 65534 bytes"},
        {"number",
         R"("min": 10, "max": 400, "default": 48)",
         "48",
         {{"10", "10"}, {"400", "400"}, {"48.0", "48"}},
         {"9", "401", "48.5", "\"48\"", "true"},
         {{"3", "10"}, {"1000", "400"}, {"48.6", "49"}, {"\"x\"", "48"}, {"[1]", "48"}},
         "a whole number from 10 to 400"},
        {"number",
         R"("step": 0.25, "min": 0.5, "default": 1)",
         "1",
         {{"0.5", "0.5"}, {"2", "2"}, {"1.239", "1.24"}},
         {"0.4"},
         {{"-1", "0.5"}, {"1.239", "1.24"}},
         "a number of at least 0.5"},
        {"number",
         R"("max": 5, "default": -3)",
         "-3",
         {{"-100", "-100"}},
         {"6"},
         {{"6", "5"}},
         "a whole number of at most 5"},
        {"choice",
         R"("choices": ["cm", "inch"])",
         "\"cm\"",
         {{"\"inch\"", "\"inch\""}},
         {"\"mm\"", "1"},
         {{"\"mm\"", "\"cm\""}},
         "one of \"cm\", \"inch\""},
        {"choice",
         R"("choices": [{"id": "s", "label": "Small"}, {"id": "l", "label": "Large"}], "default": "l")",
         "\"l\"",
         {{"\"s\"", "\"s\""}},
         {"\"Small\""},
         {{"\"m\"", "\"l\""}},
         "one of \"s\", \"l\""},
        {"color",
         R"("default": 16773120)",
         "16773120",
         {{"0", "0"}, {"16777215", "16777215"}},
         {"-1", "16777216", "1.5", "\"red\""},
         {{"16777216", "16773120"}},
         "a color from 0x000000 to 0xffffff"},
        {"font",
         R"("default": {"name": "Sans", "size": 12.0})",
         R"({"name":"Sans","size":12})",
         {{R"({"size": 9.5, "name": "Serif Bold"})", R"({"name":"Serif Bold","size":9.5})"}},
         {R"({"name": "Sans"})", R"({"name": "", "size": 1})", R"({"name": "Sans", "size": 0})",
          R"({"name": "Sans", "size": 1, "bold": true})", "\"Sans 12\""},
         {{R"({"name": "Sans"})", R"({"name":"Sans","size":12})"}},
         "a font such as { name = \"Sans Bold\", size = 12 }"},
        {"file",
         "",
         "false",
         {{"\"/a/b.png\"", "\"/a/b.png\""}, {"\"b.png\"", "\"b.png\""}, {"false", "false"}},
         {"true", "\"\"", "1"},
         {{"true", "false"}},
         "the path of a file, or false"},
        {"file", R"("mode": "folder")", "false", {}, {"3"}, {}, "the path of a folder, or false"},
};

}  // namespace

TEST(FormField, everyKindHasRowsHere) {
    for (const FieldKind& kind: fieldKinds()) {
        EXPECT_TRUE(std::any_of(KINDS.begin(), KINDS.end(), [&](const Kind& k) {
            return std::string(k.kind) == kind.name;
        })) << kind.name;
    }
}

TEST(FormField, acceptsAndRepairsValues) {
    for (const Kind& row: KINDS) {
        SCOPED_TRACE(std::string(row.kind) + " " + row.options);
        const auto field = make(row.kind, row.options);
        EXPECT_EQ(print(field->getDefault()), row.defaultValue);
        EXPECT_EQ(print(field->effective(nullptr)), row.defaultValue);
        EXPECT_EQ(field->describeValues(), row.values);
        for (const auto& [given, kept]: row.accepted) {
            EXPECT_EQ(print(field->accept(value(given))), kept) << given;
            const json::Value stored = value(given);
            EXPECT_EQ(print(field->effective(&stored)), kept) << given;
        }
        for (const char* given: row.refused) {
            EXPECT_EQ(print(field->accept(value(given))), "none") << given;
        }
        for (const auto& [given, shown]: row.repaired) {
            const json::Value stored = value(given);
            EXPECT_EQ(print(field->effective(&stored)), shown) << given;
        }
    }
}

TEST(FormField, requiredFieldsRefuseWhatIsEmpty) {
    const auto text = make("text", R"("required": true)");
    EXPECT_NE(text->refusal(value("\"\"")), "");
    EXPECT_NE(text->refusal(value("\"  \"")), "");
    EXPECT_EQ(text->refusal(value("\" a \"")), "");
    EXPECT_EQ(make("text", "")->refusal(value("\"\"")), "");
    const auto file = make("file", R"("required": true)");
    EXPECT_NE(file->refusal(value("false")), "");
    EXPECT_EQ(file->refusal(value("\"/a\"")), "");
}

TEST(FormField, tellsTheAuthorWhatIsWrong) {
    const std::string kinds =
            ": the kinds are \"switch\", \"text\", \"number\", \"choice\", \"color\", \"font\", \"file\"";
    const std::pair<const char*, std::string> rows[] = {
            {R"({"id": "a", "label": "A"})", "it needs \"kind\"" + kinds},
            {R"({"kind": "toggle", "id": "a", "label": "A"})", "there is no kind \"toggle\"" + kinds},
            {R"({"kind": "text", "label": "A"})",
             "it needs an \"id\" of 1 to 128 letters, digits, \"-\", \"_\" and \".\""},
            {R"({"kind": "text", "id": "a b", "label": "A"})",
             "it needs an \"id\" of 1 to 128 letters, digits, \"-\", \"_\" and \".\""},
            {R"({"kind": "text", "id": "a"})", "it needs a \"label\""},
            {R"({"kind": "text", "id": "a", "label": 3})", "\"label\" must be a text"},
            {R"({"kind": "text", "id": "a", "label": "A", "min": 3})", "a text has no option \"min\""},
            {R"({"kind": "text", "id": "a", "label": "A", "required": 1})", "\"required\" must be true or false"},
            {R"({"kind": "number", "id": "a", "label": "A", "default": 1, "maximum": 3})",
             "a number has no option \"maximum\""},
            {R"({"kind": "number", "id": "a", "label": "A", "min": 1, "max": 3})",
             "it needs a \"default\": a whole number from 1 to 3"},
            {R"({"kind": "number", "id": "a", "label": "A", "min": 1, "max": 3, "default": 4})",
             "\"default\" must be a whole number from 1 to 3"},
            {R"({"kind": "number", "id": "a", "label": "A", "min": 3, "max": 3, "default": 3})",
             "\"min\" must be less than \"max\""},
            {R"({"kind": "number", "id": "a", "label": "A", "min": 0.5, "default": 1})",
             "\"min\" has more decimals than \"step\""},
            {R"({"kind": "number", "id": "a", "label": "A", "step": 0, "default": 1})",
             "\"step\" must be a number from 0.000001 to 1000000000"},
            {R"({"kind": "number", "id": "a", "label": "A", "min": "1", "default": 1})", "\"min\" must be a number"},
            {R"({"kind": "choice", "id": "a", "label": "A"})", "it needs \"choices\", a list of 1 to 1000"},
            {R"({"kind": "choice", "id": "a", "label": "A", "choices": {}})",
             "it needs \"choices\", a list of 1 to 1000"},
            {R"({"kind": "choice", "id": "a", "label": "A", "choices": ["x", "x"]})",
             "the choice \"x\" is there twice"},
            {R"({"kind": "choice", "id": "a", "label": "A", "choices": [{"label": "x"}]})", "a choice needs an \"id\""},
            {R"({"kind": "choice", "id": "a", "label": "A", "choices": [{"id": "x", "text": "x"}]})",
             "a choice has no option \"text\""},
            {R"({"kind": "choice", "id": "a", "label": "A", "choices": ["x"], "default": "y"})",
             "\"default\" must be one of \"x\""},
            {R"({"kind": "color", "id": "a", "label": "A"})",
             "it needs a \"default\": a color from 0x000000 to 0xffffff"},
            {R"({"kind": "file", "id": "a", "label": "A", "mode": "read"})",
             "\"mode\" must be \"open\", \"save\" or \"folder\""},
            {R"({"kind": "file", "id": "a", "label": "A", "filter": "*.png"})",
             "\"filter\" must be a list such as { \"*.png\", \"*.jpg\" }"},
            {R"({"kind": "file", "id": "a", "label": "A", "filter": ["*.png"], "mode": "folder"})",
             "a field for a folder has no \"filter\""},
    };
    for (const auto& [field, problem]: rows) {
        EXPECT_EQ(problemOf(field), problem) << field;
    }
}

TEST(FormField, aTextIsKeptSoThatItCanBeSetAgain) {
    const auto field = [](int lines) {
        xoj::json::Object options;
        options.push_back({"kind", {std::string("text")}});
        options.push_back({"id", {std::string("t")}});
        options.push_back({"label", {std::string("T")}});
        if (lines > 1) {
            options.push_back({"lines", {int64_t(lines)}});
        }
        return xoj::form::readField(std::move(options));
    };
    const xoj::json::Value pasted{std::string("a\r\nb\rc\nd\te\x01")};
    const auto taken = [&](int lines) { return std::get<std::string>(field(lines)->accept(pasted)->data); };
    EXPECT_EQ(taken(1), "a b c d e ");
    EXPECT_EQ(taken(3), "a\nb\nc\nd\te ");
}
