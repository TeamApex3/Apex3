#include "common/Embedded.h"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
// Windows disi: dosyalar derleme sirasinda C++ dizi literaline cevrilmis
// haliyle gelir (cmake/embed_assets.cmake, OUT_CPP modu); kaynak (.rc)
// gerekmez, "tek ikili" davranisi degismez.
#include "apex3_asset_data.h"
#endif

#include "apex3_asset_names.h"

#include <algorithm>
#include <cstring>

namespace apex3 {
namespace embedded {

namespace {

#ifdef _WIN32

// Kaynak adlari (kEmbeddedAssetNames) .rc ile ayni CMake listesinden uretilir;
// EnumResourceNames yerine bu liste kullanilir, cunku olusturulan kaynak
// agaci bazi araclarla uzerinde sayim yaniltici olabiliyor (bulma dogru,
// sayim yanlis donuyor). Yine de her adim mevcutluk kontrolu ile suzulur.
bool resourceExists(const std::string& name) {
    HMODULE module = GetModuleHandleA(NULL);
    if (module == NULL) return false;
    return FindResourceA(module, name.c_str(), RT_RCDATA) != NULL;
}

bool loadResource(const std::string& name, std::string& out) {
    HMODULE module = GetModuleHandleA(NULL);
    if (module == NULL) return false;

    HRSRC found = FindResourceA(module, name.c_str(), RT_RCDATA);
    if (found == NULL) return false;

    HGLOBAL loaded = LoadResource(module, found);
    if (loaded == NULL) return false;

    DWORD size = SizeofResource(module, found);
    const char* bytes = static_cast<const char*>(LockResource(loaded));
    if (bytes == NULL) {
        FreeResource(loaded);
        return false;
    }
    out.assign(bytes, static_cast<std::size_t>(size));
    FreeResource(loaded);
    return true;
}

#else // !_WIN32

const Apex3EmbeddedAsset* findAsset(const std::string& name) {
    for (int i = 0; i < kEmbeddedAssetDataCount; ++i) {
        if (name == kEmbeddedAssetData[i].name) return &kEmbeddedAssetData[i];
    }
    return nullptr;
}

bool resourceExists(const std::string& name) {
    return findAsset(name) != nullptr;
}

bool loadResource(const std::string& name, std::string& out) {
    const Apex3EmbeddedAsset* asset = findAsset(name);
    if (asset == nullptr) return false;
    out.assign(asset->data, static_cast<std::size_t>(asset->size));
    return true;
}

#endif // _WIN32

bool startsWith(const std::string& text, const std::string& prefix) {
    return text.size() >= prefix.size() &&
           text.compare(0, prefix.size(), prefix) == 0;
}

bool endsWith(const std::string& text, const std::string& suffix) {
    return text.size() >= suffix.size() &&
           text.compare(text.size() - suffix.size(), suffix.size(), suffix) == 0;
}

} // namespace

std::vector<std::string> names() {
    std::vector<std::string> found;
    for (int i = 0; i < kEmbeddedAssetCount; ++i) {
        std::string name = kEmbeddedAssetNames[i];
        if (resourceExists(name)) found.push_back(name);
    }
    std::sort(found.begin(), found.end());
    return found;
}

std::vector<std::string> docs() {
    std::vector<std::string> result;
    std::vector<std::string> all = names();
    for (std::size_t i = 0; i < all.size(); ++i) {
        // Ornek disindaki her sey bir dokumandir (doc_* ve tek baslik).
        if (!startsWith(all[i], "example_")) result.push_back(all[i]);
    }
    return result;
}

std::vector<std::string> examples() {
    std::vector<std::string> result;
    std::vector<std::string> all = names();
    for (std::size_t i = 0; i < all.size(); ++i) {
        if (startsWith(all[i], "example_")) result.push_back(all[i]);
    }
    return result;
}

std::string resolve(const std::string& topic, bool examplesOnly) {
    if (topic.empty()) return std::string();

    // "parts/greeter" veya "hello.apex3" yazimlari duzlestirilir.
    std::string flat = topic;
    std::replace(flat.begin(), flat.end(), '/', '_');
    std::replace(flat.begin(), flat.end(), '\\', '_');
    static const char* kSuffixes[] = {".apex3", ".apx3"};
    for (std::size_t i = 0; i < sizeof(kSuffixes) / sizeof(kSuffixes[0]); ++i) {
        if (endsWith(flat, kSuffixes[i])) {
            flat.erase(flat.size() - std::strlen(kSuffixes[i]));
        }
    }
    if (flat.empty()) return std::string();

    // On ek zaten verilmis olabilir ("doc_language", "example_hello").
    if (startsWith(flat, "doc_") || startsWith(flat, "header_") ||
        startsWith(flat, "example_")) {
        if (examplesOnly && !startsWith(flat, "example_")) return std::string();
        if (resourceExists(flat)) return flat;
        return std::string();
    }

    const char* prefixes[] = {"example_", "doc_", "header_"};
    std::size_t begin = examplesOnly ? 0 : 1;  // ornek: yalniz example_
    std::size_t end = examplesOnly ? 1 : 3;
    for (std::size_t i = begin; i < end; ++i) {
        std::string candidate = std::string(prefixes[i]) + flat;
        if (resourceExists(candidate)) return candidate;
    }
    // On eksiz kaynaklar da kabul edilir (ornegin baslik dosyasi "header").
    if (!examplesOnly && resourceExists(flat)) return flat;
    return std::string();
}

bool readDoc(const std::string& topic, std::string& out) {
    std::string name = resolve(topic, false);
    if (name.empty() || startsWith(name, "example_")) return false;
    return loadResource(name, out);
}

bool readExample(const std::string& name, std::string& out) {
    std::string resolved = resolve(name, true);
    if (resolved.empty()) return false;
    return loadResource(resolved, out);
}

std::string topicName(const std::string& name) {
    std::string result = name;
    if (startsWith(result, "example_")) {
        result = result.substr(std::strlen("example_"));
        std::replace(result.begin(), result.end(), '_', '/');
        return result;
    }
    if (startsWith(result, "header_")) return result.substr(std::strlen("header_"));
    if (startsWith(result, "doc_")) return result.substr(std::strlen("doc_"));
    return result;
}

} // namespace embedded
} // namespace apex3
