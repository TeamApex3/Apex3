#include "packages/Registry.h"

#include "common/Xml.h"

namespace apex3 {

bool RegistryIndex::parse(const std::string& xml, RegistryIndex& out, std::string& error) {
    XmlNode root;
    if (!XmlParser::parse(xml, root, error)) return false;
    if (root.name != "registry") {
        error = "index.xml: expected root element <registry>, found <" + root.name + ">";
        return false;
    }

    out = RegistryIndex();
    for (std::size_t i = 0; i < root.children.size(); ++i) {
        const XmlNode& node = root.children[i];
        if (node.name != "package") continue;

        RegistryPackage pkg;
        pkg.name = node.attr("name");
        pkg.latest = node.attr("latest");
        if (pkg.name.empty()) continue;

        if (const XmlNode* desc = node.child("description")) pkg.description = desc->text;

        for (std::size_t j = 0; j < node.children.size(); ++j) {
            const XmlNode& v = node.children[j];
            if (v.name != "version") continue;
            RegistryVersion version;
            version.version = v.attr("value");
            version.url = v.attr("url");
            version.sha256 = v.attr("sha256");
            if (version.version.empty() && !v.text.empty()) version.version = v.text;
            if (!version.version.empty()) pkg.versions.push_back(version);
        }

        if (pkg.latest.empty() && !pkg.versions.empty()) {
            pkg.latest = pkg.versions.front().version;
        }
        out.packages.push_back(pkg);
    }

    return true;
}

const RegistryPackage* RegistryIndex::find(const std::string& name) const {
    for (std::size_t i = 0; i < packages.size(); ++i) {
        if (packages[i].name == name) return &packages[i];
    }
    return 0;
}

const RegistryVersion* RegistryIndex::resolve(const std::string& name,
                                              const std::string& version) const {
    const RegistryPackage* pkg = find(name);
    if (!pkg) return 0;

    bool wantLatest = version.empty() || version == "latest";
    if (wantLatest) {
        for (std::size_t i = 0; i < pkg->versions.size(); ++i) {
            if (pkg->versions[i].version == pkg->latest) return &pkg->versions[i];
        }
        if (!pkg->versions.empty()) return &pkg->versions.front();
        return 0;
    }

    for (std::size_t i = 0; i < pkg->versions.size(); ++i) {
        if (pkg->versions[i].version == version) return &pkg->versions[i];
    }
    return 0;
}

} // namespace apex3
