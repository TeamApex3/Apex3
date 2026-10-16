#ifndef APEX3_NET_NETSOCKET_H
#define APEX3_NET_NETSOCKET_H

#include <cstddef>
#include <string>

namespace apex3 {
namespace net {

// Ortak soket katmanı (Faz 18): hem `apex3 serve` sunucusu hem ilerideki
// ortak HTTP istemcisi aynı arayüzü kullanır. Arkasında Windows'ta WinSock,
// POSIX'te BSD soketleri vardır; farklar yalnızca bu dosyada bilinir.

#ifdef _WIN32
typedef unsigned long long Handle;
const Handle kInvalid = static_cast<Handle>(~0ULL); // INVALID_SOCKET
#else
typedef int Handle;
const Handle kInvalid = -1;
#endif

// Windows'ta WSAStartup; diğer platformlarda etkisiz. Birden çok kez
// çağrılabilir, ilk hatada `error` doldurur.
bool initialize(std::string& error);

// Dinleyen (listen) bir TCP soketi kurar. `port` 0 ise işletim sistemi
// serbest bir port seçer ve `boundPort` üzerinden döner.
Handle listenTcp(const std::string& host, int port, int& boundPort,
                 std::string& error);

// `timeoutMs` boyunca okunabilirlik bekleme; veri varsa true. Süre dolarsa
// false döner (döngünün 250ms'de bir `stop()`'u görmesini sağlar).
bool waitReadable(Handle handle, int timeoutMs);

// Yeni bağlantı kabul eder; başarısızsa kInvalid döner.
Handle accept(Handle listener, std::string& error);

// Bağlanan (istemci) bir TCP soketi kurur; başarısızsa kInvalid ve `error`.
Handle connectTcp(const std::string& host, int port, std::string& error);

// Bağlantının eş tarafının IP adresi (IPv4 nokta-dörtlü; alınamazsa boş).
std::string peerAddress(Handle handle);

// Son ağ hatasının kodu (Windows'ta WSAGetLastError, POSIX'te errno).
int lastError();

// Alma zaman aşımı (milisaniye); sıfır beklemez.
void setReceiveTimeout(Handle handle, int milliseconds);

// Tüm veriyi yazar; bağlantıyı yitirirse false.
bool sendAll(Handle handle, const char* data, std::size_t length);

// Tampona okur: >0 okunan bayt, 0 bağlantı kapandı, <0 hata.
int receive(Handle handle, char* buffer, int capacity);

// Kapatır ve geçersiz yapar; tekrar çağrıya dayanıklıdır.
void closeHandle(Handle handle);

} // namespace net
} // namespace apex3

#endif // APEX3_NET_NETSOCKET_H
