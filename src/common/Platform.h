#ifndef APEX3_COMMON_PLATFORM_H
#define APEX3_COMMON_PLATFORM_H

#include <ctime>

namespace apex3 {
namespace platform {

// Ortak sistem soyutlaması: Windows ve POSIX (Linux/macOS) kodu bu küçük
// arayüzün arkasında toplanır, böylece dil ve sunucu katmanı platformdan
// bağımsız kalır (Faz 18).

// Kendi sürecimizin kimliği (Windows: GetCurrentProcessId, POSIX: getpid).
// Geçici dizin adlarında kullanılır.
unsigned long processId();

// Verilen milisaniye kadar uyur (EINTR/Windows aralıklarına dayanıklı).
void sleepMs(int milliseconds);

// Monotonik saat, milisaniye. Kesintiye uğramaz ve saat değişikliğinden
// etkilenmez: istek süresi ve oran sınırlayıcı bunu kullanır.
// (Windows: GetTickCount64, POSIX: clock_gettime(CLOCK_MONOTONIC).)
long long monotonicMilliseconds();

// `localtime_s` (Windows) ile `localtime_r` (POSIX) arasındaki farkı kapatır.
// Başarısızsa `out` sıfırlanır.
void localTime(std::time_t now, std::tm& out);

// Derleme hedefinin adı: "win64" / "win32" / "linux" / "macos" / "msys" /
// "posix". Bilgi sayfasında (`Apex3 Info()`) gösterilir; iki platform bu
// değeri kendi adına raporlar (Faz 18).
const char* name();

} // namespace platform
} // namespace apex3

#endif // APEX3_COMMON_PLATFORM_H
