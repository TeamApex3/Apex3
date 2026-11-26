#ifndef APEX3_COMMON_EMBEDDED_H
#define APEX3_COMMON_EMBEDDED_H

#include <string>
#include <vector>

namespace apex3 {
namespace embedded {

// Dosyalar (docs, ornekler, herkese-acik baslik) derleme sirasinda
// calistirilabilir dosyanin icine gomulur; kullanici tek bir `apex3.exe`
// indirip `apex3 help` ile dokumantasyonu okuyabilir. Arkasinda Win32 RCDATA
// kaynaklari vardir; calistirilabilir dosya kaynak icermiyorsa liste bos
// doner ve komutlar bunu acikca soyler.
std::vector<std::string> names();

// Gomulu dokumanlar (doc_* ve header_*).
std::vector<std::string> docs();
// Gomulu ornek dosyalar (example_*).
std::vector<std::string> examples();

// Konu adini kaynak adina cevirir: "language" -> "doc_language",
// "parts/greeter" -> "example_parts_greeter". Bulunamayan konu bos doner.
std::string resolve(const std::string& topic, bool examplesOnly);

// `topic` on eki olmadan da yazilabilir: "language" == "doc_language".
bool readDoc(const std::string& topic, std::string& out);
bool readExample(const std::string& name, std::string& out);

// "doc_language" icin "language", "example_parts_greeter" icin
// "parts/greeter".
std::string topicName(const std::string& name);

} // namespace embedded
} // namespace apex3

#endif // APEX3_COMMON_EMBEDDED_H
