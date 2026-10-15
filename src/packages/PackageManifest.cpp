#include "packages/PackageManifest.h"

#include <sstream>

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
            case '\'': out += "&apos;"; break;
            default: out += value[i];
        }
    }
    return out;
}

} // namespace

bool isValidPackageName(const std::string& name) {
    if (name.empty()) return false;
    if (name.find("..") != std::string::npos) return false;
    if (name[0] == '/' || name[name.size() - 1] == '/') return false;

    bool scoped = name[0] == '@';
    int slashCount = 0;
    for (std::size_t i = 0; i < name.size(); ++i) {
        char c = name[i];
        if (c == '/') {
            ++slashCount;
            continue;
        }
        bool allowed = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                       (c >= '0' && c <= '9') || c == '-' || c == '_' ||
                       c == '.' || c == '@';
        if (!allowed) return false;
    }
    if (scoped) return slashCount == 1;
    return slashCount == 0;
}

bool isReservedApex3Scope(const std::string& name) {
    return name.size() > 6 && name.compare(0, 6, "@Apex3") == 0;
}

bool PackageManifest::parse(const std::string& xml, PackageManifest& out, std::string& error) {
    XmlNode root;
    if (!XmlParser::parse(xml, root, error)) return false;
    if (root.name != "package") {
        error = "apex3-package.xml: beklenen kok eleman <package>, bulunan <" + root.name + ">";
        return false;
    }

    out = PackageManifest();
    out.name = root.attr("name");
    out.version = root.attr("version");
    if (out.name.empty()) {
        error = "apex3-package.xml: <package name=\"...\"> zorunlu";
        return false;
    }
    if (out.version.empty()) {
        error = "apex3-package.xml: <package version=\"...\"> zorunlu";
        return false;
    }
    if (!isValidPackageName(out.name)) {
        error = "apex3-package.xml: invalid package name '" + out.name + "'";
        return false;
    }

    if (const XmlNode* node = root.child("description")) out.description = node->text;
    if (const XmlNode* node = root.child("author")) out.author = node->text;
    if (const XmlNode* node = root.child("license")) out.license = node->text;

    if (const XmlNode* deps = root.child("dependencies")) {
        for (std::size_t i = 0; i < deps->children.size(); ++i) {
            const XmlNode& child = deps->children[i];
            if (child.name != "dep" && child.name != "package") continue;
            Dependency dep;
            dep.name = child.attr("name");
            dep.version = child.attr("version");
            if (!dep.name.empty()) out.dependencies.push_back(dep);
        }
    }

    return true;
}

std::string PackageManifest::toXml() const {
    std::ostringstream out;
    out << "<package name=\"" << xmlEscape(name) << "\" version=\"" << xmlEscape(version) << "\">\n";
    if (!description.empty()) out << "  <description>" << xmlEscape(description) << "</description>\n";
    if (!author.empty()) out << "  <author>" << xmlEscape(author) << "</author>\n";
    if (!license.empty()) out << "  <license>" << xmlEscape(license) << "</license>\n";
    if (!dependencies.empty()) {
        out << "  <dependencies>\n";
        for (std::size_t i = 0; i < dependencies.size(); ++i) {
            out << "    <dep name=\"" << xmlEscape(dependencies[i].name) << "\"";
            if (!dependencies[i].version.empty()) {
                out << " version=\"" << xmlEscape(dependencies[i].version) << "\"";
            }
            out << "/>\n";
        }
        out << "  </dependencies>\n";
    }
    out << "</package>\n";
    return out.str();
}

} // namespace apex3
