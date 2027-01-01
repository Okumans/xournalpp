/*
 * Xournal++
 *
 * An import format as a plugin would add it: the test decides when it is done, and with what
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "control/importformat/ImportFormat.h"
#include "model/Document.h"
#include "model/DocumentHandler.h"
#include "model/XojPage.h"

#include "DocumentEdit.h"

namespace xoj::test {

class MadeUpFormat final: public xoj::importing::ImportFormat {
public:
    explicit MadeUpFormat(std::string id, std::vector<std::string> extensions = {"md"}, std::string name = "Markdown"):
            id(std::move(id)), extensions(std::move(extensions)), name(std::move(name)) {}

    std::string getId() const override { return id; }
    std::string getName() const override { return name; }
    std::string getPlugin() const override { return "Plugin of " + id; }
    std::vector<std::string> getExtensions() const override { return extensions; }

    void start(const fs::path& file, xoj::importing::ImportDone callback) override {
        started.push_back(file);
        done = std::move(callback);
        if (atOnce) {
            atOnce();
        }
    }
    void cancel() override {
        ++cancelled;
        if (atCancel) {
            atCancel();
        }
        if (done && notebookAtCancel) {
            finish(3);
        } else if (done && answersCancel) {
            finish(xoj::importing::ImportCancelled{});
        }
    }

    bool isReading() const { return static_cast<bool>(done); }
    void finish(xoj::importing::ImportResult result) {
        auto callback = std::exchange(done, nullptr);
        callback(std::move(result));
    }
    /// With a notebook of so many pages
    void finish(size_t pages, const fs::path& madeFrom = {}) {
        auto doc = std::make_unique<Document>(&handler);
        for (size_t i = 0; i < pages; ++i) {
            doc->addPage(writeTo(*doc), std::make_shared<XojPage>(300, 400));
        }
        doc->setMadeFrom(madeFrom);
        finish(xoj::importing::ImportedNotebook{std::move(doc), [this] { ++opened; }});
    }

    const std::string id;
    const std::vector<std::string> extensions;
    const std::string name;
    std::function<void()> atOnce;    ///< Called by start()
    std::function<void()> atCancel;  ///< Called by cancel()
    bool answersCancel = true;
    bool notebookAtCancel = false;  ///< A fault of the format: it has nothing to deliver any more
    std::vector<fs::path> started;
    int cancelled = 0;
    int opened = 0;
    xoj::importing::ImportDone done;

private:
    DocumentHandler handler;
};

}  // namespace xoj::test
