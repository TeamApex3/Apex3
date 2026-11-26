#include "common/Xml.h"

#include <sstream>

namespace apex3 {

namespace {

bool isSpace(char c) {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r';
}

bool isNameStart(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || c == ':';
}

bool isNameChar(char c) {
    return isNameStart(c) || (c >= '0' && c <= '9') || c == '-' || c == '.';
}

std::string trim(const std::string& s) {
    std::size_t a = 0;
    std::size_t b = s.size();
    while (a < b && isSpace(s[a])) ++a;
    while (b > a && isSpace(s[b - 1])) --b;
    return s.substr(a, b - a);
}

std::string decodeEntities(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (std::size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '&') {
            std::size_t semi = s.find(';', i);
            if (semi != std::string::npos && semi - i <= 8) {
                std::string name = s.substr(i + 1, semi - i - 1);
                if (name == "amp") out += '&';
                else if (name == "lt") out += '<';
                else if (name == "gt") out += '>';
                else if (name == "quot") out += '"';
                else if (name == "apos") out += '\'';
                else { out += s.substr(i, semi - i + 1); }
                i = semi;
                continue;
            }
        }
        out += s[i];
    }
    return out;
}

} // namespace

std::string XmlNode::attr(const std::string& key, const std::string& fallback) const {
    std::map<std::string, std::string>::const_iterator it = attributes.find(key);
    if (it == attributes.end()) return fallback;
    return it->second;
}

bool XmlNode::hasAttr(const std::string& key) const {
    return attributes.find(key) != attributes.end();
}

const XmlNode* XmlNode::child(const std::string& name) const {
    for (std::size_t i = 0; i < children.size(); ++i) {
        if (children[i].name == name) return &children[i];
    }
    return 0;
}

const XmlNode* XmlNode::find(const std::string& name) const {
    if (this->name == name) return this;
    for (std::size_t i = 0; i < children.size(); ++i) {
        const XmlNode* found = children[i].find(name);
        if (found) return found;
    }
    return 0;
}

XmlParser::XmlParser(const std::string& text) : text_(text), pos_(0) {}

bool XmlParser::eof() const { return pos_ >= text_.size(); }
char XmlParser::peek() const { return eof() ? '\0' : text_[pos_]; }

int XmlParser::lineAt(std::size_t offset) const {
    if (offset > text_.size()) offset = text_.size();
    int line = 1;
    for (std::size_t i = 0; i < offset; ++i) {
        if (text_[i] == '\n') ++line;
    }
    return line;
}

bool XmlParser::fail(const std::string& message) {
    if (error_.empty()) {
        std::ostringstream oss;
        oss << "XML error at line " << lineAt(pos_) << ": " << message;
        error_ = oss.str();
    }
    return false;
}

void XmlParser::skipWhitespace() {
    while (!eof() && isSpace(text_[pos_])) ++pos_;
}

bool XmlParser::match(const char* literal) {
    std::size_t len = 0;
    while (literal[len] != '\0') ++len;
    if (text_.compare(pos_, len, literal) == 0) {
        pos_ += len;
        return true;
    }
    return false;
}

bool XmlParser::skipMisc() {
    for (;;) {
        skipWhitespace();
        if (match("<?")) {
            std::size_t end = text_.find("?>", pos_);
            if (end == std::string::npos) return fail("unterminated <? ?> declaration");
            pos_ = end + 2;
        } else if (match("<!--")) {
            std::size_t end = text_.find("-->", pos_);
            if (end == std::string::npos) return fail("unterminated comment");
            pos_ = end + 3;
        } else if (match("<!")) {
            // DOCTYPE or similar: skip to the matching '>'.
            std::size_t end = text_.find('>', pos_);
            if (end == std::string::npos) return fail("unterminated <! > declaration");
            pos_ = end + 1;
        } else {
            return true;
        }
    }
}

bool XmlParser::parseElement(XmlNode& node) {
    if (!match("<")) return fail("expected '<'");
    if (eof() || !isNameStart(peek())) return fail("expected element name");

    std::string name;
    while (!eof() && isNameChar(peek())) {
        name += text_[pos_];
        ++pos_;
    }
    node.name = name;

    for (;;) {
        skipWhitespace();
        if (match("/>")) {
            return true; // self-closing, no children
        }
        if (match(">")) {
            break;
        }
        if (eof()) return fail("unterminated start tag <" + name + ">");

        if (!isNameStart(peek())) return fail("expected attribute name in <" + name + ">");
        std::string key;
        while (!eof() && isNameChar(peek())) {
            key += text_[pos_];
            ++pos_;
        }
        skipWhitespace();
        if (!match("=")) return fail("expected '=' after attribute '" + key + "'");
        skipWhitespace();

        char quote = peek();
        if (quote != '"' && quote != '\'') return fail("expected quoted attribute value");
        ++pos_;
        std::string value;
        while (!eof() && text_[pos_] != quote) {
            value += text_[pos_];
            ++pos_;
        }
        if (eof()) return fail("unterminated attribute value");
        ++pos_; // closing quote
        node.attributes[key] = decodeEntities(value);
    }

    return parseContent(node);
}

bool XmlParser::parseContent(XmlNode& node) {
    std::string text;
    for (;;) {
        if (eof()) return fail("unterminated element <" + node.name + ">");

        if (match("<!--")) {
            std::size_t end = text_.find("-->", pos_);
            if (end == std::string::npos) return fail("unterminated comment");
            pos_ = end + 3;
            continue;
        }
        if (match("<![CDATA[")) {
            std::size_t end = text_.find("]]>", pos_);
            if (end == std::string::npos) return fail("unterminated CDATA section");
            text += text_.substr(pos_, end - pos_);
            pos_ = end + 3;
            continue;
        }
        if (match("</")) {
            std::string closeName;
            while (!eof() && isNameChar(peek())) {
                closeName += text_[pos_];
                ++pos_;
            }
            skipWhitespace();
            if (!match(">")) return fail("malformed closing tag </" + closeName + ">");
            if (closeName != node.name) {
                return fail("mismatched closing tag: expected </" + node.name +
                            "> but found </" + closeName + ">");
            }
            node.text = decodeEntities(trim(text));
            return true;
        }
        if (match("<")) {
            pos_ -= 1;
            XmlNode child;
            if (!parseElement(child)) return false;
            node.children.push_back(child);
            continue;
        }

        text += text_[pos_];
        ++pos_;
    }
}

bool XmlParser::parseDocument(XmlNode& root) {
    if (!skipMisc()) return false;
    if (eof()) return fail("empty document");
    if (!parseElement(root)) return false;
    if (!skipMisc()) return false;
    if (!eof()) return fail("unexpected content after root element");
    return true;
}

bool XmlParser::parse(const std::string& text, XmlNode& root, std::string& error) {
    XmlParser parser(text);
    if (!parser.parseDocument(root)) {
        error = parser.error_;
        return false;
    }
    return true;
}

} // namespace apex3
