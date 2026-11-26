#ifndef APEX3_COMMON_XML_H
#define APEX3_COMMON_XML_H

#include <map>
#include <string>
#include <vector>

namespace apex3 {

// A tiny, dependency-free XML reader. It is intentionally small: Apex3 uses it
// only for `config.xml` configuration, so it supports elements, attributes,
// text content, comments and the XML declaration.
struct XmlNode {
    std::string name;
    std::string text;
    std::map<std::string, std::string> attributes;
    std::vector<XmlNode> children;

    std::string attr(const std::string& key, const std::string& fallback = std::string()) const;
    bool hasAttr(const std::string& key) const;
    const XmlNode* child(const std::string& name) const;
    const XmlNode* find(const std::string& name) const;
};

class XmlParser {
public:
    // Parses `text` into `root`. On failure returns false and sets `error`
    // to a human readable description with a line number.
    static bool parse(const std::string& text, XmlNode& root, std::string& error);

private:
    XmlParser(const std::string& text);

    bool parseDocument(XmlNode& root);
    bool skipMisc();
    bool parseElement(XmlNode& node);
    bool parseContent(XmlNode& node);
    void skipWhitespace();
    bool match(const char* literal);
    bool eof() const;
    char peek() const;
    bool fail(const std::string& message);
    int lineAt(std::size_t offset) const;

    std::string text_;
    std::size_t pos_;
    std::string error_;
};

} // namespace apex3

#endif // APEX3_COMMON_XML_H
