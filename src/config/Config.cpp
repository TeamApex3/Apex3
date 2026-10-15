#include "config/Config.h"

#include <cstdlib>
#include <fstream>
#include <sstream>

#include "common/Xml.h"

namespace apex3 {

namespace {

bool parseBool(const std::string& value, bool fallback) {
    if (value == "true" || value == "1" || value == "yes" || value == "on") return true;
    if (value == "false" || value == "0" || value == "no" || value == "off") return false;
    return fallback;
}

int parseInt(const std::string& value, int fallback) {
    if (value.empty()) return fallback;
    char* end = 0;
    long parsed = std::strtol(value.c_str(), &end, 10);
    if (end == value.c_str() || *end != '\0') return fallback;
    return static_cast<int>(parsed);
}

std::vector<std::string> splitList(const std::string& value) {
    std::vector<std::string> out;
    std::string current;
    for (std::size_t i = 0; i <= value.size(); ++i) {
        char c = i < value.size() ? value[i] : ',';
        if (c == ',' || c == ' ') {
            if (!current.empty()) {
                out.push_back(current);
                current.clear();
            }
        } else {
            current += c;
        }
    }
    return out;
}

} // namespace

const char* Config::defaultFileName() {
    return "config.xml";
}

Config Config::defaults() {
    Config config;
    config.extensions.push_back(".apex3");
    config.extensions.push_back(".apx3");
    return config;
}

bool Config::loadString(const std::string& text, std::string& error) {
    XmlNode root;
    if (!XmlParser::parse(text, root, error)) return false;

    if (root.name != "config" && root.name != "apex3") {
        error = "config.xml: beklenen kok eleman <config>, bulunan <" + root.name + ">";
        return false;
    }

    if (const XmlNode* serverNode = root.child("server")) {
        if (serverNode->hasAttr("host")) server.host = serverNode->attr("host");
        if (serverNode->hasAttr("port")) server.port = parseInt(serverNode->attr("port"), server.port);
        if (serverNode->hasAttr("root")) server.root = serverNode->attr("root");
    }

    if (const XmlNode* errorsNode = root.child("errors")) {
        if (errorsNode->hasAttr("mode")) errors.mode = errorsNode->attr("mode");
        if (errorsNode->hasAttr("overlay")) errors.overlay = parseBool(errorsNode->attr("overlay"), errors.overlay);
    }

    if (const XmlNode* vmNode = root.child("vm")) {
        if (vmNode->hasAttr("enabled")) vm.enabled = parseBool(vmNode->attr("enabled"), vm.enabled);
    }

    if (const XmlNode* exts = root.child("extensions")) {
        std::vector<std::string> parsed;
        if (exts->hasAttr("list")) {
            parsed = splitList(exts->attr("list"));
        }
        for (std::size_t i = 0; i < exts->children.size(); ++i) {
            const XmlNode& child = exts->children[i];
            if (child.name == "ext" && !child.text.empty()) {
                parsed.push_back(child.text);
            }
        }
        if (!parsed.empty()) {
            std::vector<std::string> normalized;
            for (std::size_t i = 0; i < parsed.size(); ++i) {
                std::string ext = parsed[i];
                if (!ext.empty() && ext[0] != '.') ext = "." + ext;
                normalized.push_back(ext);
            }
            extensions = normalized;
        }
    }

    if (const XmlNode* deps = root.child("dependencies")) {
        for (std::size_t i = 0; i < deps->children.size(); ++i) {
            const XmlNode& child = deps->children[i];
            if (child.name != "package" && child.name != "dep") continue;
            Dependency dep;
            dep.name = child.attr("name");
            dep.version = child.attr("version");
            if (dep.name.empty() && !child.text.empty()) dep.name = child.text;
            if (!dep.name.empty()) dependencies.push_back(dep);
        }
    }

    if (const XmlNode* pkgs = root.child("packages")) {
        if (pkgs->hasAttr("install-dir")) packages.installDir = pkgs->attr("install-dir");
        if (pkgs->hasAttr("cache-dir")) packages.cacheDir = pkgs->attr("cache-dir");
        if (pkgs->hasAttr("registry")) {
            std::vector<std::string> urls = splitList(pkgs->attr("registry"));
            for (std::size_t i = 0; i < urls.size(); ++i) packages.registries.push_back(urls[i]);
        }
        for (std::size_t i = 0; i < pkgs->children.size(); ++i) {
            const XmlNode& child = pkgs->children[i];
            if (child.name == "registry" && child.hasAttr("url")) {
                packages.registries.push_back(child.attr("url"));
            } else if (child.name == "install-dir" && !child.text.empty()) {
                packages.installDir = child.text;
            } else if (child.name == "cache-dir" && !child.text.empty()) {
                packages.cacheDir = child.text;
            }
        }
    }

    return true;
}

bool Config::loadFile(const std::string& path, std::string& error) {
    std::ifstream in(path.c_str(), std::ios::binary);
    if (!in) {
        error = "cannot open config file: " + path;
        return false;
    }
    std::ostringstream buffer;
    buffer << in.rdbuf();
    return loadString(buffer.str(), error);
}

bool Config::isApex3File(const std::string& path) const {
    for (std::size_t i = 0; i < extensions.size(); ++i) {
        const std::string& ext = extensions[i];
        if (path.size() >= ext.size() &&
            path.compare(path.size() - ext.size(), ext.size(), ext) == 0) {
            return true;
        }
    }
    return false;
}

} // namespace apex3
