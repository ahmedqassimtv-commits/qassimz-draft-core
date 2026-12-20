#pragma once
// Draft Core engine (EffectDraft Space) - small XML DOM (parse + write), no external dependency.
// Enough for interchange files: elements, attributes, text, CDATA, entities, comments, PIs, DOCTYPE.
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "qd/core/Result.h"

namespace qd::xml {

struct Element {
    std::string name;
    std::vector<std::pair<std::string, std::string>> attrs;
    std::vector<std::unique_ptr<Element>> children;
    std::string text;  // concatenated character data directly inside this element
    Element* parent = nullptr;

    const std::string* attr(std::string_view key) const;
    std::string attrOr(std::string_view key, std::string def = {}) const;
    const Element* child(std::string_view name) const;               // first child with that name
    std::vector<const Element*> childrenNamed(std::string_view name) const;
    std::string childText(std::string_view name, std::string def = {}) const;  // trimmed text of a child
    // Path of child names, e.g. "media/video/format".
    const Element* path(std::string_view p) const;

    // Building
    Element& add(std::string childName);
    Element& set(std::string key, std::string value);
    Element& addText(std::string childName, std::string value);  // <childName>value</childName>
};

struct Document {
    std::unique_ptr<Element> root;
};

Result<Document> parse(std::string_view text);
Result<Document> parseFile(const std::string& path);  // handles gzip-compressed files (.prproj)
std::string write(const Element& root, bool declaration = true);
std::string escape(std::string_view s);
std::string trim(std::string_view s);

} // namespace qd::xml
