#include "packages/Lockfile.h"

#include <sstream>

#include "common/Fs.h"
#include "common/Xml.h"

namespace apex3 {

namespace {

std::string xmlEscape(const std::string& value) {
    std::string out;
    for (std::size_t i = 0; i < value.size(); ++i) {
        switch (value[i]) {
            case '&': out += "&amp;"; break;
            case '<': out += "&lt;"; break;
            case '>': out += "&gt;"; break;
            case '"': out += "&quot;"; break;
            default: out += value[i];
        }
    }
    return out;
}

} // namespace

bool Lockfile::parse(const std::string& xml, Lockfile& out, std::string& error) {
    XmlNode root;
    if (!XmlParser::parse(xml, root, error)) return false;
    if (root.name != "lock") {
        error = "apex3.lock: beklenen kok eleman <lock>, bulunan <" + root.name + ">";
        return false;
    }

    out = Lockfile();
    for (std::size_t i = 0; i < root.children.size(); ++i) {
        const XmlNode& node = root.children[i];
        if (node.name != "package") continue;
        LockEntry entry;
        entry.name = node.attr("name");
        entry.version = node.attr("version");
        entry.url = node.attr("url");
        entry.sha256 = node.attr("sha256");
        if (!entry.name.empty()) out.entries.push_back(entry);
    }
    return true;
}

std::string Lockfile::toXml() const {
    std::ostringstream out;
    out << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n";
    out << "<lock>\n";
    for (std::size_t i = 0; i < entries.size(); ++i) {
        out << "  <package name=\"" << xmlEscape(entries[i].name)
            << "\" version=\"" << xmlEscape(entries[i].version) << "\"";
        if (!entries[i].url.empty()) {
            out << " url=\"" << xmlEscape(entries[i].url) << "\"";
        }
        if (!entries[i].sha256.empty()) {
            out << " sha256=\"" << xmlEscape(entries[i].sha256) << "\"";
        }
        out << "/>\n";
    }
    out << "</lock>\n";
    return out.str();
}

bool Lockfile::loadFile(const std::string& path, std::string& error) {
    if (!fs::exists(path)) {
        entries.clear();
        return true;
    }
    std::string content;
    if (!fs::readFileBytes(path, content)) {
        error = "cannot read apex3.lock: " + path;
        return false;
    }
    return parse(content, *this, error);
}

bool Lockfile::saveFile(const std::string& path, std::string& error) const {
    if (!fs::writeFileBytes(path, toXml())) {
        error = "apex3.lock yazilamadi: " + path;
        return false;
    }
    return true;
}

bool Lockfile::has(const std::string& name) const {
    for (std::size_t i = 0; i < entries.size(); ++i) {
        if (entries[i].name == name) return true;
    }
    return false;
}

} // namespace apex3
