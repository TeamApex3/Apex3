# Apex3 Eğitim Planı

Bu klasör Apex3'ü **sırayla** öğreten dersleri içerir. Her ders bir öncekinin üzerine kurulur; son derste küçük bir uygulama yazarsın. Referans için [api-reference.md](../api-reference.md) ve [language.md](../language.md) durur; eğitim dosyaları ise "hangi adres, ne zaman, neden" sorusunu cevaplar.

## Nasıl çalışılır

1. Dersi baştan sona oku.
2. Örnek kodu `<apex3>...</apex3>` içine kopyalayıp `apex3 run dosya.apex3` ile çalıştır.
3. Alıştırmayı **kendin yaz**, sonra çözüme bak.
4. Takılırsan `apex3 help api` (401 adres) ve `apex3 lint dosya.apex3` (kanonik öneri) kullan.

Bu dersler **yalnızca `docs/egitim/` klasöründeki `.md` dosyalarıdır**; `apex3 help` konu listesine girmez, CLI'ya gömülmez. Normal yardım olduğu gibi kalır.

## Dersler

| # | Ders | Namespace'ler | Adres |
|---:|---|---|---:|
| 01 | [Başlangıç ve ilk çıktı](01-egitim-baslangic.md) | `io`, `conv`, `err` + gramer | 7 |
| 02 | [Diziler ve test](02-egitim-dizi.md) | `arr`, `test` | 36 |
| 03 | [Metin ve HTML](03-egitim-metin.md) | `text`, `html` | 26 |
| 04 | [Sayılar](04-egitim-sayi.md) | `math` | 24 |
| 05 | [JSON, CSV, XML](05-egitim-veri.md) | `json`, `csv`, `xml` | 19 |
| 06 | [Dosya ve yol](06-egitim-dosya.md) | `fs`, `path`, `upload` | 24 |
| 07 | [Zaman, zamanlayıcı, önbellek](07-egitim-zaman.md) | `clock`, `cron`, `cache` | 29 |
| 08 | [Ağ ve URL](08-egitim-ag.md) | `net`, `url`, `qs`, `enc` | 19 |
| 09 | [Güvenlik ve doğrulama](09-egitim-guvenlik.md) | `crypto`, `check`, `csrf` | 24 |
| 10 | [Veritabanı](10-egitim-veritabani.md) | `db`, `sql` | 23 |
| 11 | [Web: istek, yanıt, rota, oturum](11-egitim-web.md) | `req`, `res`, `route`, `sessions` | 45 |
| 12 | [Canlı sistem: WebSocket, log, hız sınırı](12-egitim-canli.md) | `ws`, `log`, `rate` | 23 |
| 13 | [Sistem ve yardımcılar](13-egitim-sistem.md) | `sys`, `app`, `vm`, `mail`, `i18n`, `tpl` | 22 |
| | **Toplam** | **39 namespace** | **321** |

> **Phase 42 eki:** 38 yeni kanonik adres (`regex.*`, AES-GCM/PBKDF2, URL/yol/JSON
> yardımcıları, güvenli dosya yazımı, DB upsert/count/exists ve istek/yanıt
> yardımcıları) bu 13 derse eklenmedi; imza ve örnekler için
> [API referansına](../api-reference.md) ve [dil referansı §5.8'e](../language.md#58-extended-konueylem-helpers)
> bak. **Phase 44 eki:** 42 kanonik adres daha eklendi (eski ad yok); çalışma
> zamanındaki güncel liste 40 namespace / 401 adrestir.

## Üç altın kural

1. **Çağrılabilir her şey `konu.eylem`**: `io.write`, `conv.len`, `req.query`.
2. **Gramer API değil**: `if`, `for`, `return`, `defer`, `try/catch` anahtar kelimedir.
3. **Eski adlar uyumluluk içindir**: `Write`, `str`, `len` çalışır ama yeni kod kanonik olur. `apex3 lint` hatırlatır.

## İki motor kuralı

Apex3'te tree (AST) ve VM (bayt kodu) motoru vardır. Bir API eklediğinde veya değiştirdiğinde **ikisi de aynı çıktıyı ve aynı hata metnini** vermek zorundadır. Testler bunu zaten denetler (**348 test, 0 hata**).
