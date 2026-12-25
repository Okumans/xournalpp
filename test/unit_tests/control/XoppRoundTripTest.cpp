/*
 * Xournal++
 *
 * What loading and saving does to the files in test/files.
 *
 * @license GNU GPLv2 or later
 */

#include <algorithm>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include <config-test.h>
#include <glib.h>
#include <gtest/gtest.h>
#include <zip.h>

#include "control/xojfile/LoadHandler.h"
#include "control/xojfile/SaveHandler.h"
#include "model/Document.h"
#include "util/GzInputStream.h"
#include "util/PathUtil.h"
#include "util/StringUtils.h"

#include "TempDir.h"
#include "filesystem.h"

namespace {

/// The XML of a .xopp (ZIP or gzip) or .xoj file
std::string readXml(const fs::path& file) {
    std::string xml;
    std::vector<char> buffer(1 << 16);
    int error = 0;
    if (zip_t* zip = zip_open(char_cast(file.u8string().c_str()), ZIP_RDONLY, &error)) {
        zip_file_t* entry = zip_fopen(zip, "content.xml", 0);
        for (zip_int64_t n = 0; entry && (n = zip_fread(entry, buffer.data(), buffer.size())) > 0;) {
            xml.append(buffer.data(), static_cast<size_t>(n));
        }
        zip_fclose(entry);
        zip_close(zip);
    } else {
        xoj::util::GzInputStream in(file);
        for (int n = 0; (n = in.read(buffer.data(), static_cast<unsigned int>(buffer.size()))) > 0;) {
            xml.append(buffer.data(), static_cast<size_t>(n));
        }
    }
    return xml;
}

struct Tag {
    std::string name;
    std::map<std::string, std::string> attributes;
};

/// The tags which stand for something of the document, with the names of their attributes
std::vector<Tag> tagsOf(const std::string& xml) {
    static const std::set<std::string> DOCUMENT_TAGS = {"xournal", "page",  "background", "layer", "stroke", "text",
                                                        "image",   "shape", "teximage",   "link",  "label"};
    std::vector<Tag> tags;
    GMarkupParser parser = {};
    parser.start_element = [](GMarkupParseContext*, const gchar* name, const gchar** attributes, const gchar** values,
                              gpointer data, GError**) {
        if (DOCUMENT_TAGS.contains(name)) {
            Tag tag{name, {}};
            for (size_t i = 0; attributes[i]; ++i) {
                tag.attributes.emplace(attributes[i], values[i]);
            }
            static_cast<std::vector<Tag>*>(data)->push_back(std::move(tag));
        }
    };
    GMarkupParseContext* context = g_markup_parse_context_new(&parser, GMarkupParseFlags(0), &tags, nullptr);
    g_markup_parse_context_parse(context, xml.data(), static_cast<gssize>(xml.size()), nullptr);
    g_markup_parse_context_free(context);
    return tags;
}

/// Loads a file of test/files and saves it again, both in a copy of its folder (a relative path stays the same)
struct RoundTrip {
    std::string before;
    std::string after;
    std::string error;

    explicit RoundTrip(const std::u8string& name) {
        xoj::test::TempDir tmp;
        const fs::path source = fs::path(GET_TESTFILE(u8"")) / name;
        for (const auto& sibling: fs::directory_iterator(source.parent_path())) {
            if (sibling.is_regular_file()) {
                fs::copy_file(sibling.path(), tmp.path() / sibling.path().filename());
            }
        }
        const fs::path input = tmp.path() / source.filename();
        before = readXml(input);

        std::vector<std::string> messages;
        auto doc = LoadHandler(&messages).loadDocument(input);
        SaveHandler handler;
        const fs::path output = tmp.path() / "saved.xopp";
        handler.prepareSave(doc.get(), output);
        handler.saveTo(output);
        error = handler.getErrorMessage();
        after = readXml(output);

        // The program version is not part of what is compared
        const auto creator = after.find("creator=\"");
        const auto end = creator == std::string::npos ? creator : after.find('"', creator + 9);
        if (end != std::string::npos) {
            after.replace(creator, end + 1 - creator, "creator=\"\"");
        }
    }
};

struct Golden {
    const char8_t* file;
    const char* sha256;  ///< of the saved XML
};

/// What the files are saved as. A change here is a change of what is written for an existing file.
const Golden GOLDEN[] = {
        {u8"benchmark/handwritten-text.xopp", "498532295aca4052fbfb9cff171326362b63b590003e4202c69993b02898fa36"},
        {u8"benchmark/latex.xopp", "cc22998ddf15aeb912aaa035907ff63842cbaa6c702e1209531423a5b4ac1bea"},
        {u8"benchmark/typed-text.xopp", "494666fe7eb86a0658ae5f72b7cc751bdef79463cfa35f63404e3cccb695835b"},
        {u8"big-test.xoj", "b2e08b00b48c90e707e869b2b0d2878d092e8b155ab333d8618aa9443bc39f2f"},
        {u8"cjk/测试.unzipped.xopp", "b0d66366feb09660fd454424541564f2512277e3a621da6c881acb9ee7c32dfc"},
        {u8"cjk/测试.xopp", "b0d66366feb09660fd454424541564f2512277e3a621da6c881acb9ee7c32dfc"},
        {u8"load/clonedBackground.xopp", "416b44cb6f4fd6bf590de4b8e03310e095e4bc3aaf754371e43b17d55d6254d5"},
        {u8"load/compatibility/stroke_line_return.xoj",
         "b3a3c8d94a4d3445930871f25a723e1a820d47187ded3f4bcf2a7ebbd2e7e2a2"},
        {u8"load/image-fileversion-4.xopp", "f91cf8b44862c48daac252a85d9f556d523adc125217ffcb61c67b2a4276d7d6"},
        {u8"load/image-fileversion-5.xopp", "bc3bef38135722dd8e7253e1fd5350c2283746c9d3290ff62fc19391bda36e49"},
        {u8"load/latex-fileversion-4.xopp", "e9c91d2d8e8b14471b58729a9141c72309d86a39661e3bc175df7fa0b96ae1be"},
        {u8"load/latex-fileversion-5.xopp", "05ae654334822cbed9307fe7edca9fd67a71d0d8e9a16e591ecdd7663ec1d7e0"},
        {u8"load/layers.xopp", "2a8da6bd8a94131d290c9c6feb59bf44fb1504cec1fb2a77c6ac0be3d8bfd26d"},
        {u8"load/linebreaksLatex.xopp", "a9306359b70fea89feffc2b288d7908d4552924bdf84721d213e303b7f84f8e3"},
        {u8"load/links-fileversion-5.xopp", "0805cee959079b8c4a7ec26cdec2ef80ba91663a7c7cba0e9adab8e1bcfe5f75"},
        {u8"load/pages.xopp", "e73ec1d2c835f5ae6ac448a13f617f448845764a4a9b18566b50beafbcc8a676"},
        {u8"load/relativePaths.xopp", "922b07d44e5c61c740f636727952a62ba9f33af20d8555401db2b79f137a898c"},
        {u8"load/strokes.xopp", "48252a24a145671d4147f6e13aacad43a447b66ce9f9f8d267ca167babf891a6"},
        {u8"load/text-fileversion-4.xopp", "933935ea751c52550b2317c7c64cb26d3bbf1999c48923756157505534305e26"},
        {u8"load/text-fileversion-5.xopp", "1534fa4cbb41abbeacc3d2060a6571c20294f01492942d2b19573b6677175eba"},
        {u8"packaged_xopp/audioAttachment/new.xopp",
         "77ea9b04a3c0feadb127c32beee5fb552e5a9897858125f99507da4a5ea3c83a"},
        {u8"packaged_xopp/audioAttachment/old.xopp",
         "c2ce3e4500f73d07f8f7980dab9cb84db2f5808da6f33fb3d2adbd1f2c438a18"},
        {u8"packaged_xopp/big-test.xopp", "b2e08b00b48c90e707e869b2b0d2878d092e8b155ab333d8618aa9443bc39f2f"},
        {u8"packaged_xopp/imgAttachment/doc_with_jpg.xopp",
         "569ca449f2f34717f3cce62829250c140cc80684751239459ecfd875b4bc2733"},
        {u8"packaged_xopp/imgAttachment/new.xopp", "79807e87e96641c76536a62d3d6043c7201dd547771a153445aa18f29158b980"},
        {u8"packaged_xopp/imgAttachment/old.xopp", "953a0b7c0975c91167de2cf734c6d2c329ab80e2c2d6277da694fb9071adc659"},
        {u8"packaged_xopp/imgBackground/new.xopp", "52c34de04a9fe4db519106f7b1136bb21ba771ad1da7b8621c4e739d7aebdb68"},
        {u8"packaged_xopp/imgBackground/old.xopp", "52c34de04a9fe4db519106f7b1136bb21ba771ad1da7b8621c4e739d7aebdb68"},
        {u8"packaged_xopp/layer.xopp", "7615d1799d2ec8d0920d7b554a2feb581110c673857b41a0cf3105f69188c917"},
        {u8"packaged_xopp/pages.xopp", "ed367f78c94d29b6da4be2652ee78b1eedfa9634ab930c9abb1affc5f2bcf779"},
        {u8"packaged_xopp/pdfBackground/new.xopp", "8cc675c94921364728a5bdff45e089838ee978e9f6359d09967491c91ac98abf"},
        {u8"packaged_xopp/pdfBackground/old.xopp", "8cc675c94921364728a5bdff45e089838ee978e9f6359d09967491c91ac98abf"},
        {u8"packaged_xopp/stroke/new.xopp", "536640617a8bcc3a5b91a16b20a4ebf53c4acce849215676179a583b2492e11b"},
        {u8"packaged_xopp/stroke/old.xopp", "536640617a8bcc3a5b91a16b20a4ebf53c4acce849215676179a583b2492e11b"},
        {u8"packaged_xopp/stroke/width_recovery.xopp",
         "d03b9ae09f0cb06dc96a8cab1b19137c138959737d98b5617ef7940f5754686e"},
        {u8"packaged_xopp/suite.xopp", "0ecdbdb0121097bc330511797b7367e49355d2d23742d8282b45af69344fba1d"},
        {u8"packaged_xopp/suite_float_bw_compat.xopp",
         "0ecdbdb0121097bc330511797b7367e49355d2d23742d8282b45af69344fba1d"},
        {u8"packaged_xopp/test.xopp", "39eff981708c619a3757854c93ef23446fe42747c09b7bf953a79626031bd49c"},
        {u8"packaged_xopp/testPreview.xopp", "536640617a8bcc3a5b91a16b20a4ebf53c4acce849215676179a583b2492e11b"},
        {u8"packaged_xopp/testPreview2.xopp", "536640617a8bcc3a5b91a16b20a4ebf53c4acce849215676179a583b2492e11b"},
        {u8"packaged_xopp/text.xopp", "7a62663fdc68c3b99f7705e8061991e1ed156c77df5fd31f4284a25867c3f58c"},
        {u8"pageTypeFormatCopy.xopp", "3c4dd3a0631debd508c071407889f0b8ce6b54b6d18c5229b2d21867c4553ceb"},
        {u8"preview-test-no-preview.unzipped.xoj", "7b3468d69374b5548e21f81691666a3d4e5d5146966f9a2182930d2ea478242c"},
        {u8"preview-test.unzipped.xoj", "7b3468d69374b5548e21f81691666a3d4e5d5146966f9a2182930d2ea478242c"},
        {u8"preview-test.xoj", "52b421f7a0d6e8126b23109b802bd307788785446785354ae368e3557c9931d7"},
        {u8"preview-test2.xoj", "d6c81396d36ba84e980d250e94603a0fb90c6a9f3d706f30fb00e73be84297b5"},
        {u8"shapes-v7.xopp", "409ab381dde504e3cb92d91daa0e6a025f48351317d5c533890c7687d678fe2a"},
        {u8"test1.unzipped.xoj", "5c5f8fb8a247efb26099bbd52dcee06c6321bbef38f588ef063e2a208f42c619"},
        {u8"test1.xoj", "b7d552c6616ebebb8f2c63952a62d7f388c18dc0c6b7ef8055d3cd17d59720b0"},
};

}  // namespace

namespace {
/// Whatever is in a test file is also in the saved file: every tag keeps every attribute, except for the known
/// rewrites listed here
void expectNoAttributeLost(const RoundTrip& trip, const char* file) {
    // Written in another way by this version
    const std::map<std::string, std::set<std::string>> REWRITTEN = {
            {"xournal", {"version"}},  // the creator and fileversion attributes replace it
            {"text", {"x", "y", "size", "matrix"}},
            {"image", {"left", "top", "right", "bottom", "matrix"}},
            {"teximage", {"left", "top", "right", "bottom", "matrix"}},
    };
    const auto before = tagsOf(trip.before);
    const auto after = tagsOf(trip.after);
    size_t j = 0;
    for (const Tag& tag: before) {
        while (j < after.size() && after[j].name != tag.name) {
            ++j;
        }
        ASSERT_LT(j, after.size()) << file << ": a <" << tag.name << "> is gone";
        const auto value = [&tag](const std::string& name) {
            const auto it = tag.attributes.find(name);
            return it == tag.attributes.end() ? std::string() : it->second;
        };
        for (const auto& [attribute, unused]: tag.attributes) {
            // An audio position without a recording is dropped
            if ((attribute == "fn" || attribute == "ts") && value("fn").empty()) {
                continue;
            }
            // shapes-v7.xopp has one arrow end bound to a shape which does not exist
            if (attribute == "start" && value("start") == "00000000000000ff") {
                continue;
            }
            const auto rewritten = REWRITTEN.find(tag.name);
            if (rewritten != REWRITTEN.end() && rewritten->second.contains(attribute)) {
                continue;
            }
            EXPECT_TRUE(after[j].attributes.contains(attribute))
                    << file << ": <" << tag.name << " " << attribute << "> is gone";
        }
        ++j;
    }
}
}  // namespace

TEST(XoppRoundTrip, savedXmlIsUnchangedAndLosesNoAttribute) {
    for (const auto& golden: GOLDEN) {
        const RoundTrip trip(golden.file);
        ASSERT_EQ(trip.error, "") << char_cast(golden.file);
        gchar* sum = g_compute_checksum_for_string(G_CHECKSUM_SHA256, trip.after.data(),
                                                   static_cast<gssize>(trip.after.size()));
        EXPECT_STREQ(sum, golden.sha256) << char_cast(golden.file);
        g_free(sum);
        expectNoAttributeLost(trip, char_cast(golden.file));
    }
}
