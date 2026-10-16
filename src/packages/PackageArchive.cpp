#include "packages/PackageArchive.h"

#include <cstring>
#include <vector>

#include "common/Fs.h"

#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#endif
#include "miniz.h"
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

namespace apex3 {

namespace {

const char* kManifestEntry = "apex3-package.xml";

bool shouldSkipDir(const std::string& name) {
    return name == ".git" || name == "apex3_packages" || name == "build" ||
           name == ".apex3-cache" || name == ".svn";
}

bool walkAndAdd(mz_zip_archive& zip, const std::string& currentDir,
                const std::string& prefix, const std::string& outputAbsolute,
                std::string& error) {
    std::vector<fs::DirEntry> entries = fs::listDirectory(currentDir);
    for (std::size_t i = 0; i < entries.size(); ++i) {
        const fs::DirEntry& entry = entries[i];
        std::string diskPath = fs::join(currentDir, entry.name);
        std::string entryName = prefix.empty() ? entry.name : prefix + "/" + entry.name;

        if (entry.isDirectory) {
            if (shouldSkipDir(entry.name)) continue;
            if (!walkAndAdd(zip, diskPath, entryName, outputAbsolute, error)) return false;
        } else {
            if (fs::absolute(diskPath) == outputAbsolute) continue; // don't pack ourselves
            std::string bytes;
            if (!fs::readFileBytes(diskPath, bytes)) {
                error = "cannot read: " + diskPath;
                return false;
            }
            if (!mz_zip_writer_add_mem(&zip, entryName.c_str(), bytes.data(),
                                       bytes.size(), MZ_DEFAULT_COMPRESSION)) {
                error = "arsive eklenemedi: " + entryName;
                return false;
            }
        }
    }
    return true;
}

bool openMem(const std::string& archivePath, std::string& data, mz_zip_archive& zip,
             std::string& error) {
    if (!fs::readFileBytes(archivePath, data)) {
        error = "cannot read archive: " + archivePath;
        return false;
    }
    std::memset(&zip, 0, sizeof(zip));
    if (!mz_zip_reader_init_mem(&zip, data.data(), data.size(), 0)) {
        error = "cannot open archive (invalid .apackage?): " + archivePath;
        return false;
    }
    return true;
}

// Ortak cikarma dongusu: hem dosya yoluyla hem bellekteki arsivle kullanilir.
// Her hata yolunda arsiv kapatilir.
bool extractEntries(mz_zip_archive& zip, const std::string& destDir,
                    std::string& error) {
    if (!fs::createDirectories(destDir)) {
        error = "cannot create target directory: " + destDir;
        mz_zip_reader_end(&zip);
        return false;
    }

    mz_uint count = mz_zip_reader_get_num_files(&zip);
    for (mz_uint i = 0; i < count; ++i) {
        mz_zip_archive_file_stat stat;
        if (!mz_zip_reader_file_stat(&zip, i, &stat)) {
            error = "cannot read archive entry";
            mz_zip_reader_end(&zip);
            return false;
        }

        std::string entryName = fs::toForwardSlashes(stat.m_filename);
        if (!fs::isSafeRelativePath(entryName)) {
            error = "guvensiz arsiv girdisi reddedildi: " + entryName;
            mz_zip_reader_end(&zip);
            return false;
        }

        std::string target = fs::join(destDir, fs::toNativeSlashes(entryName));
        if (stat.m_is_directory) {
            fs::createDirectories(target);
            continue;
        }

        std::string content;
        content.resize(static_cast<std::size_t>(stat.m_uncomp_size));
        if (stat.m_uncomp_size > 0 &&
            !mz_zip_reader_extract_to_mem(&zip, i, &content[0], content.size(), 0)) {
            error = "girdi cikarilamadi: " + entryName;
            mz_zip_reader_end(&zip);
            return false;
        }
        if (!fs::writeFileBytes(target, content)) {
            error = "cannot write file: " + target;
            mz_zip_reader_end(&zip);
            return false;
        }
    }

    mz_zip_reader_end(&zip);
    return true;
}

} // namespace

bool PackageArchive::extract(const std::string& archivePath,
                             const std::string& destDir, std::string& error) {
    std::string data;
    mz_zip_archive zip;
    if (!openMem(archivePath, data, zip, error)) return false;
    return extractEntries(zip, destDir, error);
}

bool PackageArchive::extractFromMemory(const std::string& bytes,
                                       const std::string& destDir,
                                       std::string& error) {
    mz_zip_archive zip;
    std::memset(&zip, 0, sizeof(zip));
    if (!mz_zip_reader_init_mem(&zip, bytes.data(), bytes.size(), 0)) {
        error = "cannot open archive (invalid zip payload?)";
        return false;
    }
    return extractEntries(zip, destDir, error);
}

bool PackageArchive::readEntry(const std::string& archivePath,
                               const std::string& entryName, std::string& out,
                               std::string& error) {
    std::string data;
    mz_zip_archive zip;
    if (!openMem(archivePath, data, zip, error)) return false;

    int index = mz_zip_reader_locate_file(&zip, entryName.c_str(), 0, 0);
    if (index < 0) {
        error = "arsivde girdi yok: " + entryName;
        mz_zip_reader_end(&zip);
        return false;
    }

    mz_zip_archive_file_stat stat;
    if (!mz_zip_reader_file_stat(&zip, static_cast<mz_uint>(index), &stat)) {
        error = "cannot read entry: " + entryName;
        mz_zip_reader_end(&zip);
        return false;
    }

    out.resize(static_cast<std::size_t>(stat.m_uncomp_size));
    if (stat.m_uncomp_size > 0 &&
        !mz_zip_reader_extract_to_mem(&zip, static_cast<mz_uint>(index),
                                      &out[0], out.size(), 0)) {
        error = "girdi cikarilamadi: " + entryName;
        mz_zip_reader_end(&zip);
        return false;
    }

    mz_zip_reader_end(&zip);
    return true;
}

bool PackageArchive::readManifest(const std::string& archivePath,
                                  PackageManifest& out, std::string& error) {
    std::string xml;
    if (!readEntry(archivePath, kManifestEntry, xml, error)) return false;
    return PackageManifest::parse(xml, out, error);
}

bool PackageArchive::create(const std::string& archivePath,
                            const std::string& sourceDir, std::string& error) {
    if (!fs::isDirectory(sourceDir)) {
        error = "source directory does not exist: " + sourceDir;
        return false;
    }

    mz_zip_archive zip;
    std::memset(&zip, 0, sizeof(zip));
    if (!mz_zip_writer_init_heap(&zip, 0, 0)) {
        error = "cannot create archive: " + archivePath;
        return false;
    }

    std::string outputAbsolute = fs::absolute(archivePath);
    if (!walkAndAdd(zip, sourceDir, "", outputAbsolute, error)) {
        mz_zip_writer_end(&zip);
        return false;
    }

    void* buffer = 0;
    size_t size = 0;
    if (!mz_zip_writer_finalize_heap_archive(&zip, &buffer, &size)) {
        error = "arsiv sonlandirilamadi";
        mz_zip_writer_end(&zip);
        return false;
    }

    bool ok = fs::writeFileBytes(archivePath,
                                 std::string(static_cast<const char*>(buffer), size));
    mz_free(buffer);
    mz_zip_writer_end(&zip);

    if (!ok) {
        error = "arsiv yazilamadi: " + archivePath;
        return false;
    }
    return true;
}

} // namespace apex3
