#include "cli_common.h"

namespace apex3cli {
using namespace apex3;

int cmdInstall(const Config& config, bool global, const std::string& foundPath,
               const std::string& spec, bool frozen) {
    PackageManager manager = makeManager(config, global, foundPath, frozen);
    std::string error;
    bool ok;
    if (spec.empty()) {
        ok = manager.installFromConfig(error);
    } else {
        ok = manager.installSpec(spec, true, error);
    }
    if (!ok) {
        std::cerr << "apex3: " << error << "\n";
        return 1;
    }
    std::cout << "apex3: installed (" << (global ? "global" : "local") << ")\n";
    return 0;
}

int cmdRemove(const Config& config, bool global, const std::string& foundPath,
              const std::string& name, bool frozen) {
    if (name.empty()) {
        std::cerr << "apex3: -r requires a package name\n";
        return 1;
    }
    PackageManager manager = makeManager(config, global, foundPath, frozen);
    std::string error;
    if (!manager.remove(name, error)) {
        std::cerr << "apex3: " << error << "\n";
        return 1;
    }
    std::cout << "apex3: removed: " << name << "\n";
    return 0;
}

int cmdUpdate(const Config& config, bool global, const std::string& foundPath,
              const std::string& name, bool frozen) {
    PackageManager manager = makeManager(config, global, foundPath, frozen);
    std::string error;
    if (!manager.update(name, error)) {
        std::cerr << "apex3: " << error << "\n";
        return 1;
    }
    std::cout << "apex3: updated\n";
    return 0;
}

int cmdList(const Config& config, bool global, const std::string& foundPath) {
    PackageManager manager = makeManager(config, global, foundPath);
    std::vector<InstalledPackage> list = manager.installed();
    if (list.empty()) {
        std::cout << "apex3: no installed packages (" << manager.installDir() << ")\n";
        return 0;
    }
    std::cout << "apex3: " << manager.installDir() << "\n";
    for (std::size_t i = 0; i < list.size(); ++i) {
        std::cout << "  " << list[i].name << " " << list[i].version << "\n";
    }
    return 0;
}

int cmdSearch(const Config& config, bool global, const std::string& foundPath,
              const std::string& term) {
    PackageManager manager = makeManager(config, global, foundPath);
    std::string error;
    if (!manager.search(term, std::cout, error)) {
        std::cerr << "apex3: " << error << "\n";
        return 1;
    }
    return 0;
}

int cmdInfo(const Config& config, bool global, const std::string& foundPath,
            const std::string& name) {
    PackageManager manager = makeManager(config, global, foundPath);
    std::string error;
    if (!manager.info(name, std::cout, error)) {
        std::cerr << "apex3: " << error << "\n";
        return 1;
    }
    return 0;
}

int cmdPack(const Config& config, bool global, const std::string& foundPath,
            const std::string& outFile) {
    PackageManager manager = makeManager(config, global, foundPath);
    std::string output = outFile;
    if (output.empty()) output = "package.apackage";
    std::string error;
    if (!manager.pack(output, error)) {
        std::cerr << "apex3: " << error << "\n";
        return 1;
    }
    std::cout << "apex3: created: " << output << "\n";
    return 0;
}

} // namespace apex3cli
