#include "packages/SelfExtract.h"

#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <cstdint>
#include <cstring>
#include <vector>

#include "common/Fs.h"
#include "packages/PackageArchive.h"

namespace apex3 {

const char* SelfExtract::kMagic = "APX3PKG\0";

namespace {

std::uint32_t readU32(const char* p) {
    return static_cast<std::uint32_t>(static_cast<unsigned char>(p[0])) |
           (static_cast<std::uint32_t>(static_cast<unsigned char>(p[1])) << 8) |
           (static_cast<std::uint32_t>(static_cast<unsigned char>(p[2])) << 16) |
           (static_cast<std::uint32_t>(static_cast<unsigned char>(p[3])) << 24);
}

void writeU32(std::string& out, std::uint32_t value) {
    out.push_back(static_cast<char>(value & 0xFF));
    out.push_back(static_cast<char>((value >> 8) & 0xFF));
    out.push_back(static_cast<char>((value >> 16) & 0xFF));
    out.push_back(static_cast<char>((value >> 24) & 0xFF));
}

} // namespace

bool SelfExtract::selfPath(std::string& out) {
    std::vector<char> buffer(512);
    for (;;) {
        DWORD len = GetModuleFileNameA(NULL, &buffer[0],
                                       static_cast<DWORD>(buffer.size()));
        if (len == 0) return false;
        // Dondurulen deger boyuta esitse tampon yetmemistir.
        if (len < buffer.size()) {
            out.assign(&buffer[0], static_cast<std::size_t>(len));
            return true;
        }
        buffer.resize(buffer.size() * 2);
    }
}

bool SelfExtract::hasPayload(const std::string& selfPath) {
    std::string exeBytes;
    std::string zipBytes;
    std::string error;
    return readPayload(selfPath, exeBytes, zipBytes, error);
}

bool SelfExtract::readPayload(const std::string& selfPath, std::string& exeBytes,
                              std::string& zipBytes, std::string& error) {
    std::string data;
    if (!fs::readFileBytes(selfPath, data)) {
        error = "cannot read executable: " + selfPath;
        return false;
    }
    if (data.size() < kTrailerSize) {
        error = "payload yok (dosya cok kucuk): " + selfPath;
        return false;
    }

    const char* tail = data.data() + data.size() - kTrailerSize;
    if (std::memcmp(tail, kMagic, 8) != 0) {
        error = "payload yok (kuyruk imzasi uymuyor): " + selfPath;
        return false;
    }

    std::uint32_t zipSize = readU32(tail + 8);
    std::uint32_t check = readU32(tail + 12);
    if (check != ~zipSize) {
        error = "bozuk payload (boyut dogrulamasi tutmuyor): " + selfPath;
        return false;
    }
    std::uint64_t total = static_cast<std::uint64_t>(zipSize) + kTrailerSize;
    if (static_cast<std::uint64_t>(data.size()) < total) {
        error = "bozuk payload (dosya beklenenden kucuk): " + selfPath;
        return false;
    }

    std::size_t exeSize = static_cast<std::size_t>(
        static_cast<std::uint64_t>(data.size()) - total);
    exeBytes.assign(data.data(), exeSize);
    zipBytes.assign(data.data() + exeSize, static_cast<std::size_t>(zipSize));
    return true;
}

bool SelfExtract::extract(const std::string& selfPath,
                          const std::string& destDir, std::string& error) {
    std::string exeBytes;
    std::string zipBytes;
    if (!readPayload(selfPath, exeBytes, zipBytes, error)) return false;

    std::string binDir = fs::join(destDir, "bin");
    if (!fs::createDirectories(binDir)) {
        error = "cannot create directory: " + binDir;
        return false;
    }
    std::string exeTarget = fs::join(binDir, "apex3.exe");
    if (!fs::writeFileBytes(exeTarget, exeBytes)) {
        error = "cannot write file: " + exeTarget;
        return false;
    }
    return PackageArchive::extractFromMemory(zipBytes, destDir, error);
}

int SelfExtract::run(const std::string& commandLine) {
    std::vector<char> buffer(commandLine.begin(), commandLine.end());
    buffer.push_back('\0');

    STARTUPINFOA info;
    std::memset(&info, 0, sizeof(info));
    info.cb = sizeof(info);

    PROCESS_INFORMATION process;
    std::memset(&process, 0, sizeof(process));

    if (!CreateProcessA(NULL, &buffer[0], NULL, NULL, FALSE, 0, NULL, NULL,
                        &info, &process)) {
        return -1;
    }

    CloseHandle(process.hThread);
    WaitForSingleObject(process.hProcess, INFINITE);

    DWORD code = 1;
    GetExitCodeProcess(process.hProcess, &code);
    CloseHandle(process.hProcess);
    return static_cast<int>(code);
}

bool SelfExtract::launchedInFreshConsole() {
    DWORD processes[2] = {0, 0};
    return GetConsoleProcessList(processes, 2) == 1;
}

bool SelfExtract::buildPayload(const std::string& exeBytes,
                               const std::string& zipBytes,
                               const std::string& outPath, std::string& error) {
    if (exeBytes.empty()) {
        error = "executable is empty";
        return false;
    }
    if (zipBytes.size() > 0xFFFFFFFFul) {
        error = "zip payload is too large";
        return false;
    }

    std::string out = exeBytes;
    out += zipBytes;
    out.append(kMagic, 8);
    std::uint32_t size = static_cast<std::uint32_t>(zipBytes.size());
    writeU32(out, size);
    writeU32(out, ~size);

    if (!fs::writeFileBytes(outPath, out)) {
        error = "cannot write file: " + outPath;
        return false;
    }
    return true;
}

} // namespace apex3
