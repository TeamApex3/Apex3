#include <cstdlib>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

#include "common/Fs.h"
#include "apex3/apex3.h"
#include "PackageArchive.h"
#include "PackageManager.h"
#include "PackageManifest.h"

using namespace apex3;

static void printUsage() {
    std::cout << "apackage - Apex3 .apackage package tool\n\n";
    std::cout << "Usage: apackage <command> [args]\n\n";
    std::cout << "Commands:\n";
    std::cout << "  pack <dir> [output.apackage]  Pack a project into a .apackage\n";
    std::cout << "  install <file.apackage>       Install a .apackage (like apex3 -i)\n";
    std::cout << "  list <file.apackage>          Show manifest of a .apackage\n";
    std::cout << "  extract <file.apackage> [dir] Extract a .apackage to a directory\n";
    std::cout << "\nExamples:\n";
    std::cout << "  apackage pack ./myproject\n";
    std::cout << "  apackage install demo.apackage\n";
    std::cout << "  apackage list demo.apackage\n";
    std::cout << "  apackage extract demo.apackage ./out\n";
}

int main(int argc, char** argv) {
    if (argc < 2) {
        printUsage();
        return 1;
    }

    std::string command = argv[1];

    if (command == "-h" || command == "--help") {
        printUsage();
        return 0;
    }

    if (command == "pack") {
        if (argc < 3) {
            std::cerr << "apackage: pack requires a directory\n";
            return 1;
        }
        std::string dir = argv[2];
        std::string out = (argc >= 4) ? argv[3] : "package.apackage";

        std::string error;
        if (!PackageArchive::create(out, dir, error)) {
            std::cerr << "apackage: pack failed: " << error << "\n";
            return 1;
        }
        std::cout << "apackage: created " << out << "\n";
        return 0;
    }

    if (command == "install") {
        if (argc < 3) {
            std::cerr << "apackage: install requires a .apackage file\n";
            return 1;
        }
        std::string file = argv[2];

        Config config = Config::defaults();
        PackageManager manager(config, fs::currentDir(), "", false);
        std::string error;
        if (!manager.installSpec(file, true, error)) {
            std::cerr << "apackage: install failed: " << error << "\n";
            return 1;
        }
        std::cout << "apackage: installed " << file << "\n";
        return 0;
    }

    if (command == "list") {
        if (argc < 3) {
            std::cerr << "apackage: list requires a .apackage file\n";
            return 1;
        }
        std::string file = argv[2];

        PackageManifest manifest;
        std::string error;
        if (!PackageArchive::readManifest(file, manifest, error)) {
            std::cerr << "apackage: cannot read " << file << ": " << error << "\n";
            return 1;
        }
        std::cout << "apackage: " << manifest.name << " " << manifest.version << "\n";
        if (!manifest.description.empty())
            std::cout << "  " << manifest.description << "\n";
        return 0;
    }

    if (command == "extract") {
        if (argc < 3) {
            std::cerr << "apackage: extract requires a .apackage file\n";
            return 1;
        }
        std::string file = argv[2];
        std::string dir = (argc >= 4) ? argv[3] : fs::currentDir();

        std::string error;
        if (!PackageArchive::extract(file, dir, error)) {
            std::cerr << "apackage: extract failed: " << error << "\n";
            return 1;
        }
        std::cout << "apackage: extracted to " << dir << "\n";
        return 0;
    }

    std::cerr << "apackage: unknown command '" << command << "'\n";
    printUsage();
    return 1;
}
