/*
 * Xournal++
 *
 * The list of the formats which can be opened
 *
 * @license GNU GPLv2 or later
 */

#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "control/importformat/ImportFormatRegistry.h"

#include "MadeUpFormat.h"

using xoj::importing::ImportFormatRegistry;
using xoj::test::MadeUpFormat;

namespace {
class ImportFormatRegistryTest: public ::testing::Test {
protected:
    void SetUp() override {
        registry.emplace();
        registry->addBuiltin(std::make_shared<MadeUpFormat>("xopp", std::vector<std::string>{"xopp", "xoj"}, "Notes"));
    }

    /// What add() says, or ""
    std::string refusal(const std::string& id, const std::vector<std::string>& extensions,
                        const std::string& name = "Markdown") {
        try {
            const auto registration = registry->add(std::make_shared<MadeUpFormat>(id, extensions, name));
            return "";
        } catch (const std::invalid_argument& e) {
            return e.what();
        }
    }
    std::vector<std::string> idsFor(const fs::path& file) const {
        std::vector<std::string> ids;
        for (const auto& format: registry->findFor(file)) {
            ids.push_back(format->getId());
        }
        return ids;
    }

    std::optional<ImportFormatRegistry> registry;
};
using Names = std::vector<std::string>;
}  // namespace

TEST_F(ImportFormatRegistryTest, aFormatIsFoundByTheExtension) {
    const auto registration = registry->add(std::make_shared<MadeUpFormat>("markdown", Names{"md", "markdown"}));
    EXPECT_EQ(idsFor("/a/lab.md"), Names{"markdown"});
    EXPECT_EQ(idsFor("/a/LAB.Markdown"), Names{"markdown"});
    EXPECT_EQ(idsFor("/a/lab.md~"), Names{"markdown"});
    EXPECT_EQ(idsFor("/a/lab.md.xoj"), Names{"xopp"});
    for (const char* other: {"/a/lab", "/a/lab.", "/a/.md", "/a.md/lab", "/a/lab.mdx", "/a/lab~", "/a/lab.~", ""}) {
        EXPECT_EQ(idsFor(other), Names{}) << other;
    }
    EXPECT_EQ(ImportFormatRegistry::extensionOf("lab.~"), "~") << "an extension, though nobody knows it";
    EXPECT_EQ(registry->find("markdown")->getId(), "markdown");
    EXPECT_EQ(registry->find("md"), nullptr);
}

TEST_F(ImportFormatRegistryTest, whatIsWrongWithAFormatIsSaid) {
    EXPECT_EQ(refusal("markdown", {"md"}), "");
    EXPECT_EQ(refusal("My.Format_2-b", {"1-b_c", "abcdefghijklmnop"}), "");
    EXPECT_EQ(refusal("My Plugin.markdown", {"md"}), "") << "a plugin has the name of its folder";
    EXPECT_EQ(refusal("", {"md"}), "A format needs an id");
    EXPECT_EQ(refusal("markdown", {"md"}, ""), "The format \"markdown\" has no name");
    EXPECT_EQ(refusal("markdown", {"md", "txt", "md"}), "The format \"markdown\" has the extension \"md\" twice");
    EXPECT_EQ(refusal("xopp", {"md"}), "There is a format \"xopp\" already");
    EXPECT_EQ(refusal("markdown", {}), "The format \"markdown\" has no extension");
    for (const char* extension: {"", ".md", "MD", "tar.gz", "abcdefghijklmnopq", "m d"}) {
        EXPECT_NE(refusal("markdown", {"md", extension}).find("is no extension"), std::string::npos) << extension;
    }
    EXPECT_EQ(refusal("markdown", {"md", "xoj"}), "\"xoj\" is a format of Xournal++");
    EXPECT_EQ(registry->getFormats().size(), 1U) << "nothing stays of a format which was refused";
}

TEST_F(ImportFormatRegistryTest, aFormatGoesWithItsRegistrationAndIsCancelled) {
    const auto first = std::make_shared<MadeUpFormat>("a");
    const auto second = std::make_shared<MadeUpFormat>("b");
    auto firstRegistration = registry->add(first);
    const auto secondRegistration = registry->add(second);
    EXPECT_EQ(idsFor("lab.md"), (Names{"a", "b"}));

    Names seenAtTheEnd;
    first->start("lab.md", [&](xoj::importing::ImportResult result) {
        EXPECT_TRUE(std::holds_alternative<xoj::importing::ImportCancelled>(result));
        seenAtTheEnd = idsFor("lab.md");
    });
    firstRegistration.reset();
    EXPECT_EQ(first->cancelled, 1);
    EXPECT_EQ(seenAtTheEnd, Names{"b"}) << "it is out of the list before it ends";
    EXPECT_EQ(second->cancelled, 0);

    // and may come back
    const auto again = registry->add(first);
    EXPECT_EQ(idsFor("lab.md"), (Names{"b", "a"}));
}

TEST_F(ImportFormatRegistryTest, aRegistrationMayOutliveTheRegistry) {
    const auto format = std::make_shared<MadeUpFormat>("markdown");
    auto registration = registry->add(format);
    registry.reset();
    registration.reset();
    EXPECT_EQ(format->cancelled, 0);
}

TEST_F(ImportFormatRegistryTest, twoFormatsWithOneNameAreNamedWithTheirPlugins) {
    const auto first = std::make_shared<MadeUpFormat>("a");
    const auto second = std::make_shared<MadeUpFormat>("b", Names{"markdown"});
    const auto firstRegistration = registry->add(first);
    EXPECT_EQ(registry->getLabel(*first), "Markdown");
    auto secondRegistration = registry->add(second);
    EXPECT_EQ(registry->getLabel(*first), "Markdown (Plugin of a)");

    Names names;
    for (const auto& type: registry->getFileTypes()) {
        names.push_back(type.name + ":" + type.extensions.front());
    }
    EXPECT_EQ(names, (Names{"Notes:xopp", "Markdown (Plugin of a):md", "Markdown (Plugin of b):markdown"}));

    secondRegistration.reset();
    EXPECT_EQ(registry->getLabel(*first), "Markdown");
    EXPECT_EQ(registry->getFileTypes().size(), 2U);
}
