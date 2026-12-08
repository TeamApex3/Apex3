# 10 - Web: Request, Response, Routing, Session

**Goal:** HTTP isteğini okumak, yanıt üretmek, rota kaydetmek ve oturum yönetmek.

## 1. İstek (`req.*`)

`req.method()`, `req.path()`, `req.url()`, `req.protocol()`, `req.host()`, `req.secure()`, `req.ip()`, `req.userAgent()` temel bilgileri verir.

`req.header(k)` başlık, `req.query(k)` sorgu parametresi (URL-decode edilmiş), `req.body()` ham gövde, `req.json()` JSON gövde, `req.form(k)` form alanı, `req.cookie(k)` çerez, `req.file(k)` / `req.files()` yüklenen dosyalar.

#### req
| Address | Signature | Purpose | Legacy name |
|---|---|---|---|
| `req.body` | `()` | İsteğin ham gövdesini metin olarak döndürür | — |
| `req.cookie` | `(k)` | İstek çerezinden anahtarın değerini okur | — |
| `req.file` | `(k)` | Yüklenen dosya parçasının ad, tür ve veri bilgisini döndürür | — |
| `req.files` | `()` | Yüklenen tüm dosyaların dosya adlarını dizi olarak döndürür | `files` |
| `req.form` | `(k)` | Form alanının değerini okur, yoksa boş dize döndürür | — |
| `req.header` | `(k)` | İstek başlığının değerini okur (harf duyarsız) | — |
| `req.host` | `()` | İstek sunucusunu döndürür; X-Forwarded-Host önceliklidir | — |
| `req.ip` | `()` | İstemci IP'sini döndürür; X-Forwarded-For ve X-Real-IP desteklenir | — |
| `req.json` | `()` | application/json istek gövdesini ayrıştırılmış olarak döndürür | `requests.json` |
| `req.method` | `()` | HTTP yöntemini döndürür | — |
| `req.path` | `()` | İstek yolunu döndürür | — |
| `req.protocol` | `()` | Kullanılan protokolü döndürür, X-Forwarded-Proto önceliklidir | — |
| `req.query` | `(k)` | Sorgu dizesinden anahtarın değerini okur | — |
| `req.secure` | `()` | Protokol https ise true döndürür | — |
| `req.url` | `()` | Yol ve ham sorgu dizesinden oluşan istek URL'sini döndürür | — |
| `req.userAgent` | `()` | User-Agent başlığını döndürür | — |

## 2. Yanıt (`res.*`)

`res.status(code)`, `res.header(k,v)`, `res.type(mime)`, `res.send(v)`, `res.json(v)`, `res.redirect(url)`, `res.cookie(k,v)`.

Sayfaya yazı basmak için `io.write` kullanılır; `res.send` rota içinde gövdeyi doğrudan döndürür.

#### res
| Address | Signature | Purpose | Legacy name |
|---|---|---|---|
| `res.cookie` | `(k, v)` | Yanıta çerez ayarlar | — |
| `res.header` | `(k, v)` | Yanıta HTTP başlığı ekler | — |
| `res.json` | `(v[, status])` | Değeri JSON olarak yazıp içerik türünü ayarlar, optional durum kodu | `response.json` |
| `res.redirect` | `(url[, status])` | Yanıtı belirtilen URL'ye yönlendirir | — |
| `res.send` | `(v[, status])` | Değeri ham olarak yazdırır, optional durum kodu | — |
| `res.status` | `(code)` | Yanıtın HTTP durum kodunu ayarlar | — |
| `res.type` | `(mime)` | Yanıtın Content-Type başlığını ayarlar | — |

## 3. Rotalar (`route.*`)

Rotalar `<root>/routes.apex3` içinde kaydedilir; her rota bir **fonksiyon adı** alır (anonim fn yok).

```apex3
fn merhaba() { io.write("Merhaba " + route.param("ad")); }
route.get("/merhaba/<ad>", merhaba);
route.post("/kayit", kayitFonksiyonu);
route.fallback(yok);
```

`route.get/post/put/patch/delete/any` ve `route.param(name)` vardır.

#### route
| Address | Signature | Purpose | Legacy name |
|---|---|---|---|
| `route.any` | `(path, fn)` | Belirtilen yola tüm yöntemler için işleyici kaydeder | — |
| `route.delete` | `(path, fn)` | DELETE isteği için rota işleyicisi kaydeder | — |
| `route.fallback` | `(fn)` | Eşleşmeyen yollar için yedek işleyici kaydeder | — |
| `route.get` | `(path, fn)` | GET isteği için rota işleyicisi kaydeder | — |
| `route.param` | `(name)` | Rota parametresinin değerini okur | — |
| `route.patch` | `(path, fn)` | PATCH isteği için rota işleyicisi kaydeder | — |
| `route.post` | `(path, fn)` | POST isteği için rota işleyicisi kaydeder | — |
| `route.put` | `(path, fn)` | PUT isteği için rota işleyicisi kaydeder | — |

## 4. Oturum (`sessions.*`)

İmzalı çerez oturumu: `sessions.get(k)`, `set(k,v)`, `has(k)`, `del(k)`, `id()`, `clear()`, `regenerate()`, `touch()`.

Tek kullanımlık mesajlar: `flashSet(k,v)` / `flashGet(k)` (okuyunca siler).

Sunucu tarafı özel depo: `storeSet/storeGet/storeDel/storeClear` — `_sid` anahtarına bağlıdır.

#### sessions
| Address | Signature | Purpose | Legacy name |
|---|---|---|---|
| `sessions.clear` | `()` | Oturum verilerini temizler, vardıysa true döndürür | — |
| `sessions.del` | `(k)` | Oturumdan anahtarı siler, bool döndürür | — |
| `sessions.flashGet` | `(k)` | Tek kullanımlık oturum mesajını okur ve siler, yoksa boş dize | `flash_get` |
| `sessions.flashSet` | `(k, v)` | Tek kullanımlık oturum mesajı yazar | `flash_set` |
| `sessions.get` | `(k)` | Oturumdaki anahtarın değerini döndürür, yoksa boş dize | — |
| `sessions.has` | `(k)` | Oturumda anahtar var mı, bool döndürür | — |
| `sessions.id` | `()` | Geçerli oturum kimliğini döndürür | — |
| `sessions.regenerate` | `()` | Yeni oturum kimliği üretip oturumu ve CSRF token'ını sıfırlar | — |
| `sessions.set` | `(k, v)` | Oturuma anahtar ve değer yazar | — |
| `sessions.touch` | `()` | Son etkinlik zaman damgasını oturuma yazar | `session_touch` |
| `sessions.storeClear` | `()` | Oturum kimliğine bağlı özel depoyu temizler | — |
| `sessions.storeDel` | `(k)` | Özel depodan anahtarı siler | — |
| `sessions.storeGet` | `(k)` | Özel depodaki değeri döndürür, yoksa nil | — |
| `sessions.storeSet` | `(k, v)` | Oturum kimliğine bağlı özel depoya değer yazar | — |

## 5. Çalışan example

```apex3
<apex3>
if (req.method() == "POST") {
    sessions.set("ad", req.form("ad"));
    res.redirect("/");
}
io.write("Yol: " + req.path() + "\n");
io.write("Ad: " + sessions.get("ad") + "\n");
io.write("q: " + req.query("q") + "\n");
io.write("Guvenli: " + conv.str(req.secure()) + "\n");
</apex3>
```

## 6. Exercise

`routes.apex3` içinde `/topla/<a>/<b>` rotası kaydet; parametreleri `conv.int` ile sayıya çevirip toplamı `res.send` ile döndür.

<details>
<summary>Solution</summary>

```apex3
<apex3>
fn toplaRota() {
    let a = conv.int(route.param("a"));
    let b = conv.int(route.param("b"));
    res.send(conv.str(a + b));
}
route.get("/topla/<a>/<b>", toplaRota);
</apex3>
```

</details>

## Next lesson

[Canlı sistem](11-egitim-canli.md) - `ws.*`, `log.*`, `rate.*`.
