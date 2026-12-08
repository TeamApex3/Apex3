# 08 - Network and URL

**Goal:** HTTP isteği yapmak, URL/sorgu dizesi kurmak, veriyi kodlamak.

## 1. HTTP

`net.get(url)` en basit çağrıdır; diğer fiiller `net.post`, `net.put`, `net.patch`, `net.del`, `net.head` gövde ve başlık dizileri de alabilir. `net.request(method, url, body, headers)` genel biçimdir.

`net.json(url[, body[, headers]])` yanıtı doğrudan JSON çift yapısına çevirir; `net.download(url, path)` dosyaya yazar.

Başlıklar `[["Ad", "Değer"], ...]` biçimindedir — tıpkı JSON nesnesi gibi.

#### net
| Address | Signature | Purpose | Legacy name |
|---|---|---|---|
| `net.del` | `(url[, body[, headers]])` | DELETE isteği gönderip [durum, gövde] döndürür | `http.delete` |
| `net.download` | `(url, path)` | URL içeriğini belirtilen dosyaya indirir | — |
| `net.get` | `(url)` | GET isteği gönderip [durum, gövde] döndürür | `http.get` |
| `net.head` | `(url[, body[, headers]])` | HEAD isteği gönderip [durum, gövde] döndürür | — |
| `net.json` | `(url[, body[, headers]])` | HTTP isteği yapıp JSON yanıtını ayrıştırılmış olarak döndürür | — |
| `net.patch` | `(url[, body[, headers]])` | PATCH isteği gönderip [durum, gövde] döndürür | — |
| `net.post` | `(url[, body[, headers]])` | POST isteği gönderip [durum, gövde] döndürür | `http.post` |
| `net.put` | `(url[, body[, headers]])` | PUT isteği gönderip [durum, gövde] döndürür | `http.put` |
| `net.request` | `(method, url[, body[, headers]])` | Belirtilen HTTP yöntemiyle istek gönderir | `http.request` |

## 2. URL ve sorgu dizesi

`url.parse(s)` ve `qs.parse(s)` `[anahtar,değer]` çiftleri üretir; `url.build(pairs)` / `qs.stringify(pairs)` tersini yapar.

```apex3
let p = qs.parse("ad=Ada&yas=30");
io.write(json.get(p, "ad") + "\n");
io.write(qs.stringify(p) + "\n");
```

Notes: `req.query(k)` (ders 11) değeri URL-decode ederek verir; bu, `qs.parse` ile aynı kuraldır.

#### url
| Address | Signature | Purpose | Legacy name |
|---|---|---|---|
| `url.build` | `(pairs)` | [anahtar,değer] çiftlerinden URL sorgu dizesi üretir | — |
| `url.parse` | `(s)` | URL dizesini bileşenlerine ayırır | — |
#### qs
| Address | Signature | Purpose | Legacy name |
|---|---|---|---|
| `qs.parse` | `(s)` | Ham sorgu dizesini [anahtar,değer] çiftlerine çevirir | — |
| `qs.stringify` | `(pairs)` | [anahtar,değer] çiftlerinden sorgu dizesi üretir | — |

## 3. Kodlama

`enc.url` / `enc.unurl` yüzde kodlama, `enc.b64` / `enc.unb64` Base64, `enc.hex` / `enc.unhex` onaltılık dönüşüm yapar.

#### enc
| Address | Signature | Purpose | Legacy name |
|---|---|---|---|
| `enc.b64` | `(s)` | Metni Base64 olarak kodlar | `crypto.base64Encode` |
| `enc.hex` | `(s)` | Metni onaltılık (hex) dizeye çevirir | `encoding.hex` |
| `enc.unb64` | `(s)` | Base64 dizesini çözümler | `crypto.base64Decode` |
| `enc.unhex` | `(s)` | Onaltılık dizeyi metne çevirir | `encoding.unhex` |
| `enc.unurl` | `(s)` | Yüzde ile kodlanmış URL dizesini çözümler | `encoding.urlDecode` |
| `enc.url` | `(s)` | Metni URL güvenli biçime kodlar | `encoding.urlEncode` |

## 4. Çalışan example

```apex3
<apex3>
let p = [["q", "apex3 dili"], ["sayfa", 2]];
let s = qs.stringify(p);
io.write(s + "\n");
io.write(json.get(qs.parse(s), "q") + "\n");
io.write(enc.b64("merhaba") + "\n");
io.write(enc.unb64(enc.b64("merhaba")) + "\n");
</apex3>
```

## 5. Exercise

`"a=1&b=2&a=3"` sorgusunu `qs.parse` ile çöz, `json.keys` ile anahtarları yaz, `url.build` ile geri kur.

<details>
<summary>Solution</summary>

```apex3
<apex3>
let p = qs.parse("a=1&b=2&a=3");
io.write(json.write(json.keys(p)) + "\n");
io.write(url.build(p) + "\n");
</apex3>
```

</details>

## Next lesson

[Security and validation](09-egitim-guvenlik.md) — `crypto.*`, `check.*`, `csrf.*`.
