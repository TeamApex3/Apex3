#ifndef APEX3_PACKAGES_SELF_EXTRACT_H
#define APEX3_PACKAGES_SELF_EXTRACT_H

#include <cstddef>
#include <string>

namespace apex3 {

// Dagitim surumunde `apex3.exe` dosyasinin sonuna bir ZIP arsivi ve onu
// tanimlayan 16 baytlik bir kuyruk eklenir:
//
//     [ exe ][ zip ][ "APX3PKG\0" ][ uint32 zipBoyut ][ uint32 ~zipBoyut ]
//
// Boylece tek bir indirilen `Apex3-Setup-<surum>-<arch>.exe` dosyasi
// kendini bir dizine kurar: exe bolgesi `bin/apex3.exe` olur, ZIP bolgesi
// docs/ornekler/betikler olarak yanina acilir.
class SelfExtract {
public:
    static const std::size_t kTrailerSize = 16;
    // 7 karakter + sonlandirici sifir; kuyrugun ilk 8 bayti.
    static const char* kMagic;

    // Calistirilabilir dosyanin mutlak yolu.
    static bool selfPath(std::string& out);

    static bool hasPayload(const std::string& selfPath);

    static bool readPayload(const std::string& selfPath, std::string& exeBytes,
                            std::string& zipBytes, std::string& error);

    // `destDir` icine acar: `destDir/bin/apex3.exe` kendisi olur, arsivin
    // geri kalani (install.ps1, docs, examples, include) yanina yayilir.
    // Arsiv girdileri `..` ile disari cikamaz.
    static bool extract(const std::string& selfPath, const std::string& destDir,
                        std::string& error);

    // Verilen komut satirini calistirir (cikarilan install.ps1'i PowerShell
    // uzerinden) ve cikis kodunu dondurur; baslatilamazsa -1.
    static int run(const std::string& commandLine);

    // stdin bir konsola bagli mi? Bu, kullanici dosyaya cift tiklamis olmasinin
    // en basit gostergesidir. `GetConsoleProcessList`'a guvenilmez: conhost.exe
    // de surec sayisina girer ve sayim ortama gore 2 ile 3 arasinda oynar.
    // Kullanimi daima "hic secenek verilmemis" birlesimiyle yapilir; kabuktan
    // cagrilan kurulum yada secenek tasir ya da CI'da stdin'i konsol olmaz,
    // boylece otomasyon beklemez.
    static bool looksInteractive();

    // Bir exe ve ZIP arsivinden kurulum dosyasi uretir (paketleme adimi ve
    // testler bu yolu kullanir).
    static bool buildPayload(const std::string& exeBytes,
                             const std::string& zipBytes,
                             const std::string& outPath, std::string& error);
};

} // namespace apex3

#endif // APEX3_PACKAGES_SELF_EXTRACT_H
