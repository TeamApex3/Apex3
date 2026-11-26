# Apex3 API Reference

Bu belge `packages/core/common/ApiNames.cpp` içindeki `kCanonicalNames[]` ve `kMappings[]` tablolarından üretilmiştir. Her kanonik adres `konu.eylem` kuralına uyar: kısa bir konu (namespace) ve kısa bir eylem (alan) bir noktayla ayrılır. VM (bayt kodu) ve tree (AST) motorları **her adresi aynı imza ve aynı davranışla** uygular; `docs/language.md` bölüm 5.2–5.7 ve `packages/core/interp/Interpreter.cpp` ile çapraz kontrol edilmiştir. Çalışma zamanındaki yetkili kanonik liste `apex3 help api` komutunun çıktısıdır; bu komut `kCanonicalNames[]` içindeki 310 kanonik adı ve eşleme tablosunu gösterir. Aşağıdaki 401 benzersiz adres sayısı, kanonik adlar ile eşlemelerin kanonik hedeflerinin birleşimini kapsar; şüpheye düşüldüğünde kaynak kod ve bu komut esas alınmalıdır. Eski adlar (`kMappings[]` içindeki legacy karşılıkları) çalışmaya devam eder; `apex3 lint` kanonik adresi önerir.

**Özet:** 401 benzersiz adres, 40 namespace, 173 eşleme satırı (biri öz-eşleme: `sys.version` → `sys.version`; dolayısıyla 172 gerçek eski ad). Global uyumluluk fonksiyonları (`Write`, `str`, `len`, `int`, `esc`, `now`, `gc`, `Error`, `TypeError`, `RangeError`, `setTimeout`, `setInterval`, `clearTimeout`, `clearInterval`, `header`, `query`, `body`, `status`, `cookie`, `session`, `setSession` vb.) çalışmaya devam eder; kayıt tablosunda yalnızca kanonik karşılıkları gösterilir. Global katman kaldırılmamıştır.

### Global → kanonik eşleme tablosu

| Global (eski ad) | Kanonik adres |
|---|---|
| `Write` | `io.write` |
| `str` | `conv.str` |
| `len` | `conv.len` |
| `int` | `conv.int` |
| `esc` | `html.escape` |
| `now` | `clock.now` |
| `gc` | `vm.gc` |
| `header` | `req.header` |
| `query` | `req.query` |
| `param` | `route.param` |
| `body` | `req.body` |
| `form` | `req.form` |
| `file` | `req.file` |
| `exec` | `sys.shell` |
| `status` | `res.status` |
| `setHeader` | `res.header` |
| `files` | `req.files` |
| `cookie` | `req.cookie` |
| `setCookie` | `res.cookie` |
| `session` | `sessions.get` |
| `setSession` | `sessions.set` |
| `destroySession` | `sessions.clear` |
| `session_regenerate_id` | `sessions.regenerate` |
| `session_has` | `sessions.has` |
| `session_touch` | `sessions.touch` |
| `flash_set` | `sessions.flashSet` |
| `flash_get` | `sessions.flashGet` |
| `csrf_token` | `csrf.token` |
| `csrf_verify` | `csrf.verify` |
| `redirect` | `res.redirect` |
| `Error` | `err.make` |
| `TypeError` | `err.type` |
| `RangeError` | `err.range` |
| `setTimeout` | `clock.after` |
| `setInterval` | `clock.repeat` |
| `clearTimeout` | `clock.stopAfter` |
| `clearInterval` | `clock.stopRepeat` |

| Namespace | Adres sayısı |
|---|---:|
| `app` | 6 |
| `arr` | 38 |
| `cache` | 13 |
| `check` | 13 |
| `clock` | 15 |
| `conv` | 3 |
| `cron` | 5 |
| `crypto` | 15 |
| `csrf` | 3 |
| `csv` | 4 |
| `db` | 21 |
| `enc` | 6 |
| `err` | 3 |
| `fs` | 21 |
| `html` | 3 |
| `i18n` | 5 |
| `io` | 1 |
| `json` | 12 |
| `log` | 11 |
| `mail` | 5 |
| `math` | 24 |
| `net` | 10 |
| `path` | 9 |
| `qs` | 2 |
| `rate` | 4 |
| `regex` | 4 |
| `req` | 22 |
| `res` | 13 |
| `route` | 8 |
| `sessions` | 16 |
| `sql` | 7 |
| `sys` | 14 |
| `test` | 6 |
| `text` | 26 |
| `tpl` | 5 |
| `upload` | 5 |
| `url` | 4 |
| `vm` | 2 |
| `ws` | 11 |
| `xml` | 6 |
| **Toplam** | **401** |

## Namespace referansları

### app

| Adres | İmza | Amaç | Eski ad |
|---|---|---|---|
| `app.config` | `()` | config.xml'in güvenli alt kümesini [anahtar,değer] çiftleri olarak döndürür (sırlar çıkarılır) | — |
| `app.debug` | `()` | hata ayrıntıları açık veya live modda true | — |
| `app.health` | `()` | durum, sürüm ve platform bilgisini çiftler olarak döndürür | — |
| `app.info` | `([key])` | Çalışma zamanı bilgilerini verir; anahtar verilirse tek değer, verilmezse tam bilgi sayfası | `Apex3.Info` |
| `app.metrics` | `()` | istek sayımı/error/toplam süre sayaçlarını çiftler olarak döndürür | — |
| `app.setting` | `(key)` | güvenli config değerini döndürür, bilinmeyen anahtarda nil | — |

### arr

| Adres | İmza | Amaç | Eski ad |
|---|---|---|---|
| `arr.add` | `(a, v)` | Diziye değer ekler (yerinde) ve diziyi döndürür | `array.push` |
| `arr.chunk` | `(a, n)` | Diziyi n uzunluğundaki parçalara böler | `array.chunk` |
| `arr.clear` | `(a)` | Diziyi boşaltır (yerinde) | `array.clear` |
| `arr.count` | `(a, fn)` | Geri çağrının doğru döndürdüğü öğelerin sayısını verir | — |
| `arr.del` | `(a, i)` | i indisindeki öğeyi çıkarıp döndürür (yerinde) | `array.remove` |
| `arr.diff` | `(a, b)` | a'da olup b'de olmayan benzersiz öğeleri döndürür | — |
| `arr.every` | `(a, fn)` | Tüm öğeler koşulu sağlıyorsa true döndürür (boş dizide true) | `array.every` |
| `arr.filter` | `(a, fn)` | Koşulu sağlayan öğelerle yeni dizi oluşturur (kaynağı değiştirmez) | `array.filter` |
| `arr.find` | `(a, fn)` | Koşulu sağlayan ilk öğeyi, yoksa nil döndürür | `array.find` |
| `arr.first` | `(a)` | İlk öğeyi, boş dizide nil döndürür | `array.first` |
| `arr.flatMap` | `(a, fn)` | Her öğeyi eşleyip sonuç dizilerini tek düzeye indirger | — |
| `arr.flatten` | `(a)` | İç içe dizileri tek düzeye indirger | `array.flatten` |
| `arr.groupBy` | `(a, fn)` | Geri çağrının ürettiği anahtara göre öğeleri gruplar | — |
| `arr.has` | `(a, v)` | Değer dizide var mı, bool döndürür | `array.contains` |
| `arr.indexBy` | `(rows, key)` | satırları alan değerine göre [değer,satır] çiftlerine indeksler | — |
| `arr.intersect` | `(a, b)` | İki dizinin ortak benzersiz öğelerini döndürür | — |
| `arr.join` | `(a, b)` | İki diziyi birleştirip yeni bir dizi döndürür | `array.concat` |
| `arr.last` | `(a)` | Son öğeyi, boş dizide nil döndürür | `array.last` |
| `arr.map` | `(a, fn)` | Her öğeyi geri çağrıyla dönüştürüp yeni dizi üretir | `array.map` |
| `arr.max` | `(a[, fn])` | En büyük öğeyi döndürür; fn verilirse karşılaştırma anahtarını üretir | — |
| `arr.min` | `(a[, fn])` | En küçük öğeyi döndürür; fn verilirse karşılaştırma anahtarını üretir | — |
| `arr.partition` | `(a, fn)` | Öğeleri koşula uyan ve uymayan olarak iki diziye ayırır | — |
| `arr.pluck` | `(rows, key)` | her satırda alanın değerini (yoksa nil) döndürür | — |
| `arr.pop` | `(a)` | Son öğeyi çıkarıp döndürür (yerinde) | `array.pop` |
| `arr.pos` | `(a, v)` | Değerin ilk indisini, bulunamazsa -1 döndürür | `array.indexOf` |
| `arr.put` | `(a, i, v)` | i indisine değer yerleştirir; gerekirse diziyi genişletir | `array.insert` |
| `arr.range` | `(lo, hi)` | İki tamsayı sınır arasındaki değerlerden dizi üretir | — |
| `arr.reduce` | `(a, fn[, init])` | Öğeleri (acc,item) geri çağrısıyla tek değere indirger | `array.reduce` |
| `arr.reverse` | `(a)` | Diziyi ters çevirir (yerinde) | `array.reverse` |
| `arr.shuffle` | `(a[, seed])` | Diziyi karıştırır; seed verilirse sonuç deterministiktir | — |
| `arr.slice` | `(a, start[, len])` | Dizinin belirtilen aralığından yeni dizi üretir | `array.slice` |
| `arr.some` | `(a, fn)` | En az bir öğe koşulu sağlıyorsa true döndürür | `array.some` |
| `arr.sort` | `(a)` | Sayısal veya dize öğeleri artan sırada sıralar (yerinde) | `array.sort` |
| `arr.sortBy` | `(a, fn)` | Geri çağrının ürettiği anahtara göre kararlı sıralama yapar | — |
| `arr.union` | `(a, b)` | İki dizinin benzersiz birleşimini döndürür | — |
| `arr.unique` | `(a)` | Yinelenen öğeleri kaldırılmış yeni dizi döndürür | `array.unique` |
| `arr.uniqueBy` | `(a, fn)` | Geri çağrının ürettiği anahtara göre yinelenenleri kaldırır | — |
| `arr.zip` | `(a, b)` | İki diziyi [x,y] çiftleri olarak eşleştirir | `array.zip` |

### cache

| Adres | İmza | Amaç | Eski ad |
|---|---|---|---|
| `cache.clear` | `()` | Önbellekteki tüm girişleri siler | — |
| `cache.del` | `(k)` | Anahtarı siler; silinmişse true döndürür | — |
| `cache.expire` | `(k, ttl)` | Anahtarın kalan ömrünü ttl saniyeye ayarlar; bool döndürür | — |
| `cache.get` | `(k)` | Anahtarın saklanan değerini, yoksa nil döndürür | — |
| `cache.has` | `(k)` | Anahtar önbellekte mevcut mu, bool döndürür | — |
| `cache.incr` | `(k[, delta])` | Sayısal değeri atomik olarak artırır, TTL'yi korur ve yeni değeri verir | — |
| `cache.keys` | `()` | Önbellekteki tüm anahtarları dizi olarak döndürür | — |
| `cache.load` | `(path)` | Dosyadan serileştirilmiş önbellek içeriğini yükler | — |
| `cache.remember` | `(k, ttl, fn)` | Anahtar yoksa fn sonucunu ttl saniye önbelleğe alıp dize olarak döndürür | — |
| `cache.save` | `(path)` | Önbelleğin serileştirilmiş içeriğini dosyaya yazar | — |
| `cache.set` | `(k, v, ttl)` | Değeri ttl saniyelik ömürle saklar | — |
| `cache.size` | `()` | Önbellekteki giriş sayısını döndürür | — |
| `cache.ttl` | `(k)` | Kalan TTL saniyesini döndürür: -1 süresiz, 0 süresi dolmuş veya yok | — |

### check

| Adres | İmza | Amaç | Eski ad |
|---|---|---|---|
| `check.all` | `(rules)` | Doğrulama sonuçlarının tamamı doğruysa true döndürür | `validation.all` |
| `check.any` | `(rules)` | Doğrulama sonuçlarından en az biri doğruysa true döndürür | `validation.any` |
| `check.collect` | `(v, rules)` | Metni kural listesiyle sınayıp her kuralın sonucunu dizi olarak verir | `validation.collect` |
| `check.email` | `(v)` | Değer geçerli bir e-posta adresi mi, bool döndürür | `validation.email` |
| `check.int` | `(v)` | Değer tam sayı mı, bool döndürür | `validation.int` |
| `check.max` | `(v, n)` | Değer n'den küçük veya eşit mi, bool döndürür | `validation.max` |
| `check.min` | `(v, n)` | Değer n'den büyük veya eşit mi, bool döndürür | `validation.min` |
| `check.oneOf` | `(v, options)` | Değer seçenekler dizisinde var mı, bool döndürür | `validation.oneOf` |
| `check.range` | `(v, lo, hi)` | Değer lo ile hi arasında mı, bool döndürür | `validation.range` |
| `check.regex` | `(v, pattern)` | Metin düzenli ifade desenle eşleşiyor mu, bool döndürür | `validation.regex` |
| `check.required` | `(v)` | Değer boş veya yanlış değil mi, bool döndürür | `validation.required` |
| `check.url` | `(v)` | Değer geçerli bir URL mi, bool döndürür | `validation.url` |
| `check.validate` | `(rules, values)` | doğrulama hatalarını [alan,kural] çiftleri olarak döndürür | — |

### clock

| Adres | İmza | Amaç | Eski ad |
|---|---|---|---|
| `clock.add` | `(t, n, unit)` | Zamana n birim (s/m/h/d) ekleyip biçimli dize döndürür | — |
| `clock.after` | `(fn, ms)` | fn işlevini ms milisaniye sonra bir kez çalıştırır, zamanlayıcı kimliği verir | `time.setTimeout` |
| `clock.diff` | `(a, b)` | İki zaman arasındaki farkı saniye olarak döndürür (b - a) | — |
| `clock.epoch` | `()` | Geçerli Unix epoch saniyesini döndürür | `time.epoch` |
| `clock.fmt` | `(t[, fmt])` | Zaman damgasını verilen veya öntanımlı biçimde dizeye çevirir | `time.format` |
| `clock.fromEpoch` | `(t)` | Epoch saniyesinden öntanımlı yerel tarih/saat dizesi üretir | — |
| `clock.iso` | `(t)` | Zamana UTC ISO 8601 dizesi olarak biçim verir | — |
| `clock.now` | `()` | Yerel saati YYYY-AA-GG SS:DD:SS biçiminde döndürür | `time.now` |
| `clock.parse` | `(text[, fmt])` | Tarih metnini verilen biçimle ayrıştırıp epoch saniyesi döndürür | `time.parse` |
| `clock.repeat` | `(fn, ms)` | fn işlevini her ms milisaniyede bir tekrarlar, kimlik döndürür | `time.setInterval` |
| `clock.sleep` | `(ms)` | Belirtilen milisaniye kadar çalışmayı blkoklar | `time.sleep` |
| `clock.stopAfter` | `(id)` | Bir kerelik zamanlayıcıyı iptal eder, bool döndürür | `time.clearTimeout` |
| `clock.stopRepeat` | `(id)` | Yinelenen zamanlayıcıyı iptal eder, bool döndürür | `time.clearInterval` |
| `clock.today` | `()` | Bugünün tarihini YYYY-AA-GG biçiminde döndürür | `time.today` |
| `clock.weekday` | `(t)` | Haftanın gün numarasını döndürür (0 Pazar) | — |

### conv

| Adres | İmza | Amaç | Eski ad |
|---|---|---|---|
| `conv.int` | `(v)` | Değeri tam sayıya çevirir; dönüşemiyorsa hata verir | `int` |
| `conv.len` | `(d)` | Dize veya dizinin uzunluğunu döndürür | `len` |
| `conv.str` | `(v)` | Değeri dizeye çevirir | `str` |

### cron

| Adres | İmza | Amaç | Eski ad |
|---|---|---|---|
| `cron.cancel` | `(id)` | Zamanlanmış işi iptal eder, bool döndürür | — |
| `cron.every` | `(interval, fn)` | İşlevi verilen aralıkla tekrarlar ve zamanlayıcı kimliği döndürür | — |
| `cron.list` | `()` | motorun yerel zamanlayıcılarını [id,period] çiftleri olarak listeler | — |
| `cron.once` | `(interval, fn)` | İşlevi gecikmeden sonra bir kez çalıştırır; `ms`, `500ms`, `5s`, `1m`, `1h` kabul edilir | — |
| `cron.status` | `(id)` | zamanlayıcı aktifse true | — |

### crypto

| Adres | İmza | Amaç | Eski ad |
|---|---|---|---|
| `crypto.aesDecrypt` | `(payload, keyHex)` | `IV || ciphertext || tag` hex yükünü AES-GCM ile çözümler | — |
| `crypto.aesEncrypt` | `(text, keyHex)` | AES-GCM ile şifreler; 12 bayt IV ve 16 bayt etiket içeren hex yük döndürür | — |
| `crypto.check` | `(key, msg, sig)` | HMAC imzasını sabit zamanlı olarak doğrular | — |
| `crypto.eq` | `(a, b)` | İki değeri sabit zamanlı karşılaştırır | `crypto.constantTimeEquals` |
| `crypto.hash` | `(pw)` | Parolayı PBKDF2-HMAC-SHA256 ile saklanabilir biçimde öğeler | `crypto.passwordHash` |
| `crypto.hmac` | `(key, msg)` | ANAHTAR ve ileti için HMAC-SHA256 özeti üretir | `crypto.hmacSha256` |
| `crypto.jwtSign` | `(payloadJson, key)` | HS256 base64url JWT imzalar | — |
| `crypto.jwtVerify` | `(token, key)` | imzayı doğrular ve payload JSON'unu çıkarır, geçersizse false | — |
| `crypto.pbkdf2` | `(password, salt[, iterations[, length]])` | PBKDF2-HMAC-SHA256 türetimini küçük harfli hex olarak verir (1..1000000 tur, 1..1024 bayt) | — |
| `crypto.random` | `(n)` | n adet rastgele bayt üretir | `crypto.randomBytes` |
| `crypto.randomInt` | `(max)` | [0,max) aralığında güvenli rastgele tamsayı | — |
| `crypto.sha256` | `(s)` | Metnin SHA-256 özetini döndürür | — |
| `crypto.sign` | `(key, msg)` | Küçük harfli onaltılık HMAC-SHA256 imzası üretir | — |
| `crypto.uuid` | `()` | Rastgele bir UUID dizesi üretir | — |
| `crypto.verify` | `(pw, hash)` | Parolayı saklanmış PBKDF2 özetine karşı doğrular | `crypto.passwordVerify` |

### csrf

| Adres | İmza | Amaç | Eski ad |
|---|---|---|---|
| `csrf.field` | `()` | CSRF token'ı için gizli form input HTML'i üretir | `security.csrfField` |
| `csrf.token` | `()` | Oturuma ait CSRF token'ını döndürür veya oluşturur | `security.csrfToken` |
| `csrf.verify` | `(token)` | Verilen CSRF token'ını oturumunkiyle sabit zamanlı karşılaştırır | `security.csrfVerify` |

### csv

| Adres | İmza | Amaç | Eski ad |
|---|---|---|---|
| `csv.fromObjects` | `(objs)` | [anahtar,değer] nesnelerinden CSV metni üretir | — |
| `csv.objects` | `(text)` | CSV metnini [anahtar,değer] nesneleri dizisine çevirir | — |
| `csv.parse` | `(text)` | CSV metnini satır ve hücre dizilerine ayırır | — |
| `csv.stringify` | `(rows)` | Satır dizilerinden RFC 4180 tarzı CSV metni üretir | — |

### db

| Adres | İmza | Amaç | Eski ad |
|---|---|---|---|
| `db.changes` | `(h)` | Bağlantıda son sorgunun değiştirdiği satır sayısını verir | — |
| `db.close` | `(h)` | Veritabanı bağlantısını kapatır | — |
| `db.count` | `(h, sql[, params])` | Sorgunun ilk hücresini tamsayı olarak döndürür (satır yoksa 0) | — |
| `db.driver` | `(h)` | Bağlantıda kullanılan sürücünün adını döndürür | — |
| `db.drivers` | `()` | Makinede kullanılabilir veritabanı sürücülerini listeler | — |
| `db.exec` | `(h, sql[, params])` | Parametreli SQL deyimini çalıştırır, satır döndürmez | — |
| `db.execMany` | `(conn, sql, batches)` | hazırlanmış deyimi her parametre kümesi için çalıştırır, değişen satır sayısını döndürür | — |
| `db.exists` | `(h, sql[, params])` | Sorgu en az bir satır döndürüyorsa true verir | — |
| `db.first` | `(h, sql[, params[, options]])` | Sorgunun ilk sonuç satırını veya nil döndürür | — |
| `db.lastId` | `(h)` | Son eklemenin oluşturduğu satır kimliğini verir | — |
| `db.open` | `([dsn[, user[, password]]])` | DSN veya yapılandırılmış bağlantı adıyla bağlantı açıp tamsayı tanıtıcı döndürür | — |
| `db.paginate` | `(conn, sql, page, perPage)` | toplam/sayfa üstverisi + satırları döndürür | — |
| `db.poolStats` | `()` | Bağlantı havuzunun boşta/açık/yeniden kullanılan istatistiklerini verir | — |
| `db.query` | `(h, sql[, params[, options]])` | Sorguyu çalıştırıp ilk satır başlık olmak üzere satır dizisi döndürür | — |
| `db.release` | `(h, name)` | Adlandırılmış savepoint'i serbest bırakır | — |
| `db.rollbackTo` | `(h, name)` | Veritabanını adlandırılmış savepoint'e geri alır | — |
| `db.savepoint` | `(h, name)` | İç içe işlemler için adlandırılmış savepoint oluşturur | — |
| `db.scalar` | `(h, sql[, params[, options]])` | İlk sonuç satırının ilk hücresini veya nil döndürür | — |
| `db.transaction` | `(h, fn)` | BEGIN/COMMIT çevresinde işlevi çalıştırır, hatada otomatik ROLLBACK yapar | — |
| `db.upsert` | `(h, table, pairs)` | `[[column,value],...]` çiftleriyle SQLite `INSERT OR REPLACE` çalıştırır; değişen satır sayısını verir | — |
| `db.version` | `(h)` | Bağlantının sürücü/veritabanı sürüm bilgisini döndürür | — |

### enc

| Adres | İmza | Amaç | Eski ad |
|---|---|---|---|
| `enc.b64` | `(s)` | Metni Base64 olarak kodlar | `crypto.base64Encode` |
| `enc.hex` | `(s)` | Metni onaltılık (hex) dizeye çevirir | `encoding.hex` |
| `enc.unb64` | `(s)` | Base64 dizesini çözümler | `crypto.base64Decode` |
| `enc.unhex` | `(s)` | Onaltılık dizeyi metne çevirir | `encoding.unhex` |
| `enc.unurl` | `(s)` | Yüzde ile kodlanmış URL dizesini çözümler | `encoding.urlDecode` |
| `enc.url` | `(s)` | Metni URL güvenli biçime kodlar | `encoding.urlEncode` |

### err

| Adres | İmza | Amaç | Eski ad |
|---|---|---|---|
| `err.make` | `(msg)` | `Error` örneği oluşturur (ad + message alanları) | `Error` |
| `err.range` | `(msg)` | `RangeError` örneği oluşturur | `RangeError` |
| `err.type` | `(msg)` | `TypeError` örneği oluşturur | `TypeError` |

### fs

| Adres | İmza | Amaç | Eski ad |
|---|---|---|---|
| `fs.append` | `(p, data)` | Veriyi dosyanın sonuna ekler | `fs.appendFile` |
| `fs.atomicWrite` | `(path, data)` | güvenli göreli yola geçici dosya + taşıma ile yazar | — |
| `fs.copy` | `(from, to)` | Dosyayı yeni yola kopyalar | — |
| `fs.ensureDir` | `(path)` | dizin ve üst dizinleri oluşturur | — |
| `fs.find` | `(pat)` | Glob desenle eşleşen dosya yollarını döndürür | `fs.glob` |
| `fs.glob` | `(pat)` | Glob desenle eşleşen dosya yollarını döndürür | — |
| `fs.has` | `(p)` | Dosya veya dizin mevcut mu, bool döndürür | `fs.exists` |
| `fs.list` | `(p)` | Dizin içindeki girdileri döndürür | — |
| `fs.make` | `(p)` | Dizin oluşturur | `fs.mkdir` |
| `fs.move` | `(from, to)` | Dosyayı veya dizini yeni yola taşır | — |
| `fs.read` | `(p)` | Dosyanın tüm içeriğini metin olarak okur | `fs.readFile` |
| `fs.readJson` | `(p)` | JSON dosyasını [anahtar,değer] nesnesi olarak okur | — |
| `fs.readLines` | `(p)` | Dosyayı satır dizisi olarak okur | — |
| `fs.remove` | `(p)` | Dosyayı veya dizini siler | — |
| `fs.safeWrite` | `(p, data)` | Yalnızca güvenli göreli yollara yazar; gerekli dizinleri oluşturur, aksi halde false | — |
| `fs.size` | `(path)` | dosya boyutunu, yoksa -1 döndürür | — |
| `fs.stat` | `(p)` | Dosya türü ve boyut gibi bilgileri döndürür | — |
| `fs.temp` | `([prefix])` | geçici dosya yolu üretir (dosya oluşturmaz) | — |
| `fs.write` | `(p, data)` | Veriyi dosyaya yazar (üzerine yazar) | `fs.writeFile` |
| `fs.writeJson` | `(p, v)` | Değeri JSON olarak dosyaya yazar | — |
| `fs.writeLines` | `(p, lines)` | Satır dizisini dosyaya yazar | — |

### html

| Adres | İmza | Amaç | Eski ad |
|---|---|---|---|
| `html.attr` | `(s)` | Metni HTML öznitelik değeri için kaçışlar | `string.htmlAttr` |
| `html.escape` | `(s)` | Metni HTML gövdesi için kaçışlar | `string.html` |
| `html.sanitize` | `(value)` | tüm işaretleme karakterlerini güvenli biçimde kaçırır | — |

### i18n

| Adres | İmza | Amaç | Eski ad |
|---|---|---|---|
| `i18n.formatDate` | `(epoch[, format])` | epoch'u UTC tarih biçimine dönüştürür (varsayılan %Y-%m-%d) | — |
| `i18n.has` | `(key)` | Anahtar geçerli veya yedek katalogda var mı, bool döndürür | — |
| `i18n.locale` | `()` | Etkin yerel ayar kodunu (ör. `en`) döndürür | — |
| `i18n.plural` | `(key, count)` | count=1 için tekil, diğerleri için .plural anahtarını çevirir | — |
| `i18n.t` | `(key[, vars])` | Yerel ayar kataloğundan çeviri metnini döndürür | — |

### io

| Adres | İmza | Amaç | Eski ad |
|---|---|---|---|
| `io.write` | `(v)` | Değeri ham çıktı yazar (globallerdeki `Write` ile aynı) | `Write` |

### json

| Adres | İmza | Amaç | Eski ad |
|---|---|---|---|
| `json.clone` | `(v)` | JSON uyumlu değerin (diziler dahil) derin kopyasını döndürür | — |
| `json.del` | `(o, k)` | [anahtar,değer] nesnesinden alanı siler, bool döndürür | — |
| `json.get` | `(o, k[, def])` | Alanın değerini veya verilirse varsayılanı döndürür | — |
| `json.has` | `(o, k)` | [anahtar,değer] nesnesinde alan var mı, bool döndürür | — |
| `json.keys` | `(o)` | Nesnenin tüm anahtarlarını dizi olarak döndürür | — |
| `json.merge` | `(a, b)` | İki [anahtar,değer] nesnesini tek nesnede birleştirir | — |
| `json.path` | `(text, path)` | JSON metninde nokta yoluyla değer okur, yoksa nil | — |
| `json.pretty` | `(s)` | JSON metnini iki boşluklu girintili ve okunabilir biçime getirir | — |
| `json.read` | `(s)` | JSON metnini [anahtar,değer] çiftleri yapısına çevirir | `json.parse` |
| `json.set` | `(o, k, v)` | Alana değer atar (yerinde) ve nesneyi döndürür | — |
| `json.values` | `(o)` | Nesnenin tüm değerlerini dizi olarak döndürür | — |
| `json.write` | `(v)` | Değeri JSON metnine serileştirir | `json.stringify` |

### log

| Adres | İmza | Amaç | Eski ad |
|---|---|---|---|
| `log.audit` | `(msg)` | Denetim kaydı olarak [AUDIT] satırı yazdırır, true döndürür | — |
| `log.clear` | `()` | Terminal ekranını temizleme dizisini yazdırır | `console.clear` |
| `log.debug` | `(v[, ...])` | Hata ayıklama amaclı değerleri yazdırır | `console.debug` |
| `log.error` | `(v[, ...])` | Hata mesajı olarak değerleri yazdırır | `console.error` |
| `log.info` | `(v[, ...])` | Bilgi mesajı olarak değerleri yazdırır | `console.info` |
| `log.print` | `(v[, ...])` | Verilen değerleri boşluklarla ayırıp yazdırır | `console.log` |
| `log.table` | `(a)` | Dizi öğelerini satır satır tablo biçiminde yazdırır | `console.table` |
| `log.time` | `(label)` | Verilen etiketle süre ölçümünü başlatır | — |
| `log.timeEnd` | `(label)` | Ölçümü bitirip geçen milisaniyeyi döndürür; bilinmeyen etikette -1 | — |
| `log.warn` | `(v[, ...])` | Uyarı mesajı olarak değerleri yazdırır | `console.warn` |
| `log.with` | `(context, message)` | bağlam önekli satırı günlüğe/repl çıktısına yazar | — |

### mail

| Adres | İmza | Amaç | Eski ad |
|---|---|---|---|
| `mail.attach` | `(options)` | MIME ekiyle mail gönderir, yapılandırılmamışsa false | — |
| `mail.queue` | `(options)` | mesajı sürece özel kuyruğa ekler (arka plan gönderimi yok) | — |
| `mail.send` | `(opts)` | Seçeneklerdeki alıcıya SMTP veya geliştirme spool'u ile e-posta gönderir | — |
| `mail.template` | `(name, options)` | şablonu işleyip mail gönderir, yapılandırılmamışsa false | — |
| `mail.validate` | `(address)` | Adresin geçerli e-posta biçiminde olup olmadığını bool olarak döndürür | — |

### math

| Adres | İmza | Amaç | Eski ad |
|---|---|---|---|
| `math.abs` | `(x)` | Sayının mutlak değerini döndürür | — |
| `math.avg` | `(a)` | Sayı dizisinin aritmetik ortalamasını döndürür | — |
| `math.ceil` | `(x)` | Sayıyı yukarı yuvarlar | — |
| `math.clamp` | `(x, lo, hi)` | Değeri lo ve hi sınırları arasında tutar | — |
| `math.floor` | `(x)` | Sayıyı aşağı yuvarlar | — |
| `math.gcd` | `(a, b)` | İki tam sayının en büyük ortak bölenini verir | — |
| `math.lcm` | `(a, b)` | İki tam sayının en küçük ortak katını verir | — |
| `math.lerp` | `(a, b, t)` | İki değer arasında t oranında doğrusal enterpolasyon yapar | — |
| `math.max` | `(x[, ...])` | Verilen sayıların en büyüğünü döndürür | — |
| `math.median` | `(a)` | Sayı dizisinin ortanca değerini döndürür | — |
| `math.min` | `(x[, ...])` | Verilen sayıların en küçüğünü döndürür | — |
| `math.num` | `(s)` | Metni tam sayıya veya kayan noktalı sayıya çevirir | `string.toInt`, `string.toFloat` |
| `math.percentile` | `(a, p)` | Sayı dizisinin p yüzdeliğini döndürür | — |
| `math.pow` | `(x, y)` | x'in y'inci kuvvetini döndürür | — |
| `math.rand` | `()` | 0 ile 1 arasında rastgele kayan noktalı sayı üretir | `math.random` |
| `math.randInt` | `(lo, hi)` | lo ve hi arasında rastgele tam sayı üretir | `math.randomInt` |
| `math.round` | `(x)` | Sayıyı en yakın tam sayıya yuvarlar | — |
| `math.roundTo` | `(x, digits)` | Sayıyı verilen ondalık basamağa yuvarlar | — |
| `math.sign` | `(x)` | Sayının işaretini -1, 0 veya 1 olarak döndürür | — |
| `math.sqrt` | `(x)` | Sayının karekökünü döndürür | — |
| `math.stddev` | `(a)` | Sayı dizisinin standart sapmasını döndürür | — |
| `math.sum` | `(a)` | Sayı dizisinin toplamını döndürür | — |
| `math.trunc` | `(x)` | Sayının ondalık kısmını atar | — |
| `math.variance` | `(a)` | Sayı dizisinin varyansını döndürür | — |

### net

| Adres | İmza | Amaç | Eski ad |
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
| `net.retry` | `(method, url[, body[, headers[, attempts[, backoffMs]]]])` | sınırlı HTTP yeniden denemesi, [status,body] döndürür | — |

### path

| Adres | İmza | Amaç | Eski ad |
|---|---|---|---|
| `path.abs` | `(p)` | Yolu mutlak yola çevirir | — |
| `path.base` | `(p)` | Yolun dosya adı bölümünü döndürür | `path.basename` |
| `path.dir` | `(p)` | Yolun dizin bölümünü döndürür | `path.dirname` |
| `path.ext` | `(p)` | Dosya uzantısını döndürür | — |
| `path.isAbs` | `(p)` | Yol mutlaksa true döndürür | — |
| `path.join` | `(a, b)` | İki yol bileşenini birleştirir | — |
| `path.norm` | `(p)` | Yolu standart biçime getirir | `path.normalize` |
| `path.relative` | `(from, to)` | `from` yolundan `to` yoluna göreli yol üretir | — |
| `path.sep` | `()` | Hedef platformun dizin ayırıcısını (`/` veya `\`) döndürür | — |

### qs

| Adres | İmza | Amaç | Eski ad |
|---|---|---|---|
| `qs.parse` | `(s)` | Ham sorgu dizesini [anahtar,değer] çiftlerine çevirir | — |
| `qs.stringify` | `(pairs)` | [anahtar,değer] çiftlerinden sorgu dizesi üretir | — |

### rate

| Adres | İmza | Amaç | Eski ad |
|---|---|---|---|
| `rate.clear` | `(k)` | Anahtarın sayaç kaydını siler, bool döndürür | — |
| `rate.count` | `(k, window)` | Anahtarın pencere içindeki istek sayısını döndürür | — |
| `rate.limit` | `(k, limit, window)` | Sabit pencere sınırına izin verip vermediğini bool olarak döndürür | — |
| `rate.peek` | `(k, window)` | Sayacı artırmadan geçerli istek sayısını döndürür | — |

### regex

| Adres | İmza | Amaç | Eski ad |
|---|---|---|---|
| `regex.match` | `(text, pattern)` | İlk eşleşmeyi ve yakalama gruplarını dizi olarak döndürür; eşleşme yoksa nil | — |
| `regex.replace` | `(text, pattern, replacement)` | Eşleşen tüm parçaları değiştirir | — |
| `regex.split` | `(text, pattern)` | Metni düzenli ifadeyle bölüp dizi döndürür | — |
| `regex.test` | `(text, pattern)` | Metinde desen arar, bool döndürür | — |

### req

| Adres | İmza | Amaç | Eski ad |
|---|---|---|---|
| `req.accepts` | `(mime)` | Accept başlığı verilen medya türünü kabul ediyorsa true döndürür (`*/*` ve `type/*` desteklenir; `q=0` reddedilir) | — |
| `req.all` | `()` | tüm route + form alanlarını [anahtar,değer] çiftleri olarak döndürür (form üstünlük sağlar) | — |
| `req.body` | `()` | İsteğin ham gövdesini metin olarak döndürür | — |
| `req.cookie` | `(k)` | İstek çerezinden anahtarın değerini okur | — |
| `req.cookies` | `()` | çerezleri [anahtar,değer] çiftleri olarak döndürür | — |
| `req.file` | `(k)` | Yüklenen dosya parçasının ad, tür ve veri bilgisini döndürür | — |
| `req.files` | `()` | Yüklenen tüm dosyaların dosya adlarını dizi olarak döndürür | `files` |
| `req.form` | `(k)` | Form alanının değerini okur, yoksa boş dize döndürür | — |
| `req.header` | `(k)` | İstek başlığının değerini okur (harf duyarsız) | — |
| `req.headers` | `()` | istek başlıklarını [anahtar,değer] çiftleri olarak döndürür | — |
| `req.host` | `()` | İstek sunucusunu döndürür; X-Forwarded-Host önceliklidir | — |
| `req.input` | `(key)` | form/route parametrelerinden değer döndürür; eksikse nil | — |
| `req.ip` | `()` | İstemci IP'sini döndürür; X-Forwarded-For ve X-Real-IP desteklenir | — |
| `req.isJson` | `()` | Content-Type medya türü tam olarak `application/json` veya `+json` ile bitiyorsa true döndürür | — |
| `req.json` | `()` | application/json istek gövdesini ayrıştırılmış olarak döndürür | `requests.json` |
| `req.method` | `()` | HTTP yöntemini döndürür | — |
| `req.path` | `()` | İstek yolunu döndürür | — |
| `req.protocol` | `()` | Kullanılan protokolü döndürür, X-Forwarded-Proto önceliklidir | — |
| `req.query` | `(k)` | Sorgu dizesinden anahtarın değerini okur | — |
| `req.secure` | `()` | Protokol https ise true döndürür | — |
| `req.url` | `()` | Yol ve ham sorgu dizesinden oluşan istek URL'sini döndürür | — |
| `req.userAgent` | `()` | User-Agent başlığını döndürür | — |

### res

| Adres | İmza | Amaç | Eski ad |
|---|---|---|---|
| `res.clearCookie` | `(name)` | çerezi sonlandıran Set-Cookie başlığı ekler | — |
| `res.cookie` | `(k, v)` | Yanıta çerez ayarlar | — |
| `res.download` | `(path[, name])` | Güvenli göreli dosyayı `Content-Disposition: attachment` ile ham olarak yazar; dosya adı kaçış karakterlerinden arındırılır | — |
| `res.file` | `(path)` | Güvenli göreli dosyanın içeriğini ham olarak yanıta yazar | — |
| `res.header` | `(k, v)` | Yanıta HTTP başlığı ekler | — |
| `res.json` | `(v[, status])` | Değeri JSON olarak yazıp içerik türünü ayarlar, isteğe bağlı durum kodu | `response.json` |
| `res.noCache` | `()` | önbellekleme karşıtı yanıt başlıkları ekler | — |
| `res.redirect` | `(url[, status])` | Yanıtı belirtilen URL'ye yönlendirir | — |
| `res.render` | `(name, data)` | görünümü şablon verisiyle yanıta yazar, başarılıysa true | — |
| `res.securityHeaders` | `()` | temel güvenlik yanıt başlıkları ekler | — |
| `res.send` | `(v[, status])` | Değeri ham olarak yazdırır, isteğe bağlı durum kodu | — |
| `res.status` | `(code)` | Yanıtın HTTP durum kodunu ayarlar | — |
| `res.type` | `(mime)` | Yanıtın Content-Type başlığını ayarlar | — |

### route

| Adres | İmza | Amaç | Eski ad |
|---|---|---|---|
| `route.any` | `(path, fn)` | Belirtilen yola tüm yöntemler için işleyici kaydeder | — |
| `route.delete` | `(path, fn)` | DELETE isteği için rota işleyicisi kaydeder | — |
| `route.fallback` | `(fn)` | Eşleşmeyen yollar için yedek işleyici kaydeder | — |
| `route.get` | `(path, fn)` | GET isteği için rota işleyicisi kaydeder | — |
| `route.param` | `(name)` | Rota parametresinin değerini okur | — |
| `route.patch` | `(path, fn)` | PATCH isteği için rota işleyicisi kaydeder | — |
| `route.post` | `(path, fn)` | POST isteği için rota işleyicisi kaydeder | — |
| `route.put` | `(path, fn)` | PUT isteği için rota işleyicisi kaydeder | — |

### sessions

| Adres | İmza | Amaç | Eski ad |
|---|---|---|---|
| `sessions.clear` | `()` | Oturum verilerini temizler, vardıysa true döndürür | — |
| `sessions.count` | `()` | aktif oturum sayısını döndürür | — |
| `sessions.del` | `(k)` | Oturumdan anahtarı siler, bool döndürür | — |
| `sessions.flashGet` | `(k)` | Tek kullanımlık oturum mesajını okur ve siler, yoksa boş dize | `flash_get` |
| `sessions.flashSet` | `(k, v)` | Tek kullanımlık oturum mesajı yazar | `flash_set` |
| `sessions.get` | `(k)` | Oturumdaki anahtarın değerini döndürür, yoksa boş dize | — |
| `sessions.has` | `(k)` | Oturumda anahtar var mı, bool döndürür | — |
| `sessions.id` | `()` | Geçerli oturum kimliğini döndürür | — |
| `sessions.keys` | `()` | aktif oturum kimliklerini döndürür | — |
| `sessions.regenerate` | `()` | Yeni oturum kimliği üretip oturumu ve CSRF token'ını sıfırlar | — |
| `sessions.set` | `(k, v)` | Oturuma anahtar ve değer yazar | — |
| `sessions.touch` | `()` | Son etkinlik zaman damgasını oturuma yazar | `session_touch` |
| `sessions.storeClear` | `()` | Oturum kimliğine bağlı özel depoyu temizler | — |
| `sessions.storeDel` | `(k)` | Özel depodan anahtarı siler | — |
| `sessions.storeGet` | `(k)` | Özel depodaki değeri döndürür, yoksa nil | — |
| `sessions.storeSet` | `(k, v)` | Oturum kimliğine bağlı özel depoya değer yazar | — |

### sql

| Adres | İmza | Amaç | Eski ad |
|---|---|---|---|
| `sql.changes` | `(h)` | SQLite bağlantısında son sorgunun değiştirdiği satır sayısı | `sqlite.changes` |
| `sql.close` | `(h)` | SQLite bağlantısını kapatır | `sqlite.close` |
| `sql.exec` | `(h, sql[, params])` | SQLite üzerinde parametreli deyim çalıştırır | `sqlite.exec` |
| `sql.lastId` | `(h)` | Son eklenen SQLite satırının kimliğini verir | `sqlite.lastId` |
| `sql.open` | `(p)` | SQLite veritabanı dosyasını açıp tanıtıcı döndürür | `sqlite.open` |
| `sql.query` | `(h, sql[, params])` | SQLite sorgusundan satır dizisi döndürür | `sqlite.query` |
| `sql.version` | `()` | Kullanılan SQLite sürümünü döndürür | `sqlite.version` |

### sys

| Adres | İmza | Amaç | Eski ad |
|---|---|---|---|
| `sys.arch` | `()` | Mimari/platform adını döndürür | `os.arch` |
| `sys.env` | `(name)` | Ortam değişkeninin değerini okur, yoksa boş dize | `process.env` |
| `sys.exit` | `(code)` | Belirtilen çıkış koduyla işlemi sonlandırır | `process.exit` |
| `sys.home` | `()` | Kullanıcı ana dizinini döndürür | `os.homedir` |
| `sys.kill` | `(h)` | Çalışan alt süreci sonlandırır, bool döndürür | `process.kill` |
| `sys.pid` | `()` | Geçerli süreç kimliğini döndürür | `process.pid` |
| `sys.platform` | `()` | Platform adını döndürür | `process.platform` |
| `sys.run` | `(argv[, opts])` | Argv dizisinden kabuksuz alt süreç çalıştırır | `process.run` |
| `sys.shell` | `(cmd[, opts])` | Kabuk üzerinden komut çalıştırır (policy izinliyse) | `process.shell` |
| `sys.spawn` | `(argv[, opts])` | Alt süreci başlatıp tamsayı tanıtıcı döndürür | `process.spawn` |
| `sys.tmp` | `()` | Geçici dizin yolunu döndürür | `os.tmpdir` |
| `sys.uptime` | `()` | Sürecin başlamasından bu yana geçen saniyeyi döndürür | `os.uptime` |
| `sys.version` | `()` | Apex3 sürüm dizesini döndürür | `process.version` |
| `sys.wait` | `(h)` | Alt sürecin bitmesini bekleyip [kod, stdout, stderr] döndürür | `process.wait` |

### test

| Adres | İmza | Amaç | Eski ad |
|---|---|---|---|
| `test.contains` | `(haystack, needle)` | Dizede alt dize veya dizide değer arar; yoksa test hatası verir | — |
| `test.eq` | `(actual, expected)` | İki değeri eşitlik açısından sınar, farklıysa hata verir | — |
| `test.fail` | `(message)` | Verilen mesajla koşulsuz test hatası oluşturur | — |
| `test.no` | `(value)` | Değerin yanlış (falsy) olmasını bekler | — |
| `test.ok` | `(value)` | Değerin doğru (truthy) olmasını bekler | — |
| `test.throws` | `(fn)` | Geri çağrı hata verirse true, aksi halde false döndürür | — |

### text

| Adres | İmza | Amaç | Eski ad |
|---|---|---|---|
| `text.camel` | `(s)` | Metni camelCase biçimine çevirir | `string.camel` |
| `text.count` | `(s, needle)` | Alt dizenin metinde geçme sayısını döndürür | — |
| `text.ends` | `(s, suffix)` | Metin belirtilen son ekle bitiyor mu, bool döndürür | `string.endsWith` |
| `text.format` | `(pat[, arg, ...])` | Kalıptaki yer tutucuları verilen değerlerle doldurur | `string.format` |
| `text.has` | `(s, needle)` | Metin alt dizeyi içeriyor mu, bool döndürür | `string.contains` |
| `text.join` | `(a, sep)` | Dize dizisini ayırıcı ile birleştirir | `string.join` |
| `text.lines` | `(s)` | Metni satır dizisine böler | `string.lines` |
| `text.lower` | `(s)` | Metni küçük harfe çevirir | `string.lower` |
| `text.mask` | `(value, visible)` | son `visible` karakter dışında maskeler | — |
| `text.match` | `(s, regex)` | Düzenli ifadeyle eşleşen alt dizilerin listesini döndürür | — |
| `text.normalize` | `(value)` | boşlukları tek boşluğa indirger | — |
| `text.pad` | `(s, len[, fill])` | Metni verilen uzunluğa doldurur; varsayılan dolgu boşluktur | `string.padLeft`, `string.padRight` |
| `text.pos` | `(s, needle)` | Alt dizenin ilk konumunu, yoksa -1 döndürür | `string.indexOf` |
| `text.repeat` | `(s, n)` | Metni n kez tekrarlar | `string.repeat` |
| `text.replace` | `(s, from, to)` | Tüm 'from' oluşumlarını 'to' ile değiştirir | `string.replace` |
| `text.reverse` | `(s)` | Metnin karakter sırasını ters çevirir | `string.reverse` |
| `text.slice` | `(s, start[, len])` | Metnin belirtilen aralığını döndürür | `string.slice` |
| `text.slug` | `(s)` | Metni URL dostu, küçük harfli ve tireli biçime çevirir | `string.slug` |
| `text.snake` | `(s)` | Metni snake_case biçimine çevirir | `string.snake` |
| `text.split` | `(s, sep)` | Metni ayırıcıya göre dize dizisine böler | `string.split` |
| `text.starts` | `(s, prefix)` | Metin belirtilen önekle başlıyor mu, bool döndürür | `string.startsWith` |
| `text.title` | `(s)` | Her sözcüğün ilk harfini büyütür | — |
| `text.trim` | `(s)` | Metnin başındaki ve sonundaki boşlukları kaldırır | `string.trim` |
| `text.truncate` | `(s, n)` | Metni n karakterle sınırlar, kısaltıldıysa üç nokta ekler | `string.truncate` |
| `text.upper` | `(s)` | Metni büyük harfe çevirir | `string.upper` |
| `text.words` | `(s)` | Metni sözcük dizisine böler | `string.words` |

### tpl

| Adres | İmza | Amaç | Eski ad |
|---|---|---|---|
| `tpl.exists` | `(name)` | görünümün var olup olmadığını bool döndürür | — |
| `tpl.layout` | `(name, content[, data])` | İçeriği adlandırılmış şablon yerleşimine yerleştirir | — |
| `tpl.partial` | `(name[, data])` | Adlandırılmış kısmi şablonu veriyle işler | — |
| `tpl.render` | `(source, pairs)` | Verilen `{{placeholder}}` kaynak metnini `[key,value]` çiftleriyle işler (HTML kaçışı açık) | — |
| `tpl.setGlobal` | `(key, value)` | iki motorun şablonlarına ortak global değer ekler | — |

### upload

| Adres | İmza | Amaç | Eski ad |
|---|---|---|---|
| `upload.has` | `(name)` | İsimli yüklenmiş dosya parçası var mı, bool döndürür | — |
| `upload.info` | `(name)` | Dosya adı, içerik türü ve boyut bilgisini döndürür | — |
| `upload.meta` | `(name)` | `filename`, `contentType` ve `size` çiftlerini döndürür; dosya yoksa nil | — |
| `upload.save` | `(name, dir)` | Yüklenen dosyayı güvenli yükleme dizinine kaydeder | — |
| `upload.validate` | `(name, maxBytes, extensions)` | yüklenen dosyanın boyut/uzantı kuralına uymasını denetler | — |

### url

| Adres | İmza | Amaç | Eski ad |
|---|---|---|---|
| `url.build` | `(pairs)` | [anahtar,değer] çiftlerinden URL sorgu dizesi üretir | — |
| `url.encodeQuery` | `(pairs)` | [anahtar,değer] çiftlerini yüzde kodlamalı sorgu dizesine çevirir | — |
| `url.join` | `(base, relative)` | Göreli URL'yi taban URL'ye göre çözüp normalize eder; `/` ile başlayan yol tabanın yolunu değiştirir | — |
| `url.parse` | `(s)` | URL dizesini bileşenlerine ayırır | — |

### vm

| Adres | İmza | Amaç | Eski ad |
|---|---|---|---|
| `vm.gc` | `()` | Çöp toplayıcıyı çalıştırır ve toplanan nesne sayısını döndürür | — |
| `vm.memory` | `()` | Sanal makinenin bellek kullanım bilgilerini döndürür | `vm.memoryInfo` |

### ws

| Adres | İmza | Amaç | Eski ad |
|---|---|---|---|
| `ws.broadcast` | `(text)` | Metni tüm istemcilere yayınlar, ulaşılan sayıyı döndürür | — |
| `ws.clients` | `()` | Bağlı WebSocket istemcilerinin tanıtıcı dizisini döndürür | — |
| `ws.disconnect` | `(h)` | İstemciye kapanış çerçevesi gönderip hub'dan çıkarır; bilinmeyen tanıtıcıda false | — |
| `ws.emit` | `(event, h, text)` | Kayıtlı `message` geri çağrılarını sırayla çağırır, çağrılan sayıyı döndürür | — |
| `ws.join` | `(h, room)` | İstemciyi odaya katılır, bool döndürür | — |
| `ws.leave` | `(h, room)` | İstemciyi odadan çıkarır, bool döndürür | — |
| `ws.off` | `(event)` | `message` geri çağrılarını temizler; kayıt varsa true döndürür | — |
| `ws.on` | `(event, fn)` | `message` olayı için `(h, text)` imzalı geri çağrı kaydeder, nil döndürür | — |
| `ws.room` | `(name)` | Adlandırılmış odadaki istemci tanıtıcılarını döndürür | — |
| `ws.roomClients` | `(name)` | `ws.room` ile aynı oda üyelerini döndürür (kanonik `konu.eylem` adı) | — |
| `ws.send` | `(h, text)` | Belirtilen istemciye metin gönderir, bool döndürür | — |

### xml

| Adres | İmza | Amaç | Eski ad |
|---|---|---|---|
| `xml.attr` | `(node, k)` | XML düğümünün belirtilen özniteliğini döndürür | — |
| `xml.children` | `(node)` | XML düğümünün alt düğümlerini döndürür | — |
| `xml.get` | `(node, name)` | İsimle eşleşen ilk alt düğümü döndürür, yoksa nil | — |
| `xml.name` | `(node)` | XML düğümünün etiket adını döndürür | — |
| `xml.read` | `(s)` | XML metnini ayrıştırıp düğüm yapısı döndürür | — |
| `xml.text` | `(node)` | XML düğümünün metin içeriğini döndürür | — |

## Kullanım notları

- JSON nesneleri gerçek sözlük değil, `[key,value]` çiftlerinden oluşan dizi olarak temsil edilir; `json.get/set/has/del`, `qs.*` ve `url.*` bu biçimi doğrudan kullanır.
- Dizi geri çağrıları `map`, `filter`, `find`, `some`, `every`, `groupBy`, `flatMap`, `count` ve `partition` için `(item)`, `reduce` için `(acc,item)` imzasını alır; `arr.*` ve eski `array.*` aynı işlevi görür. `arr.sortBy`, `arr.uniqueBy`, `arr.min` ve `arr.max` geri çağrıları da `(item)` alır; karşılaştırmada sayılar, dizeler ve diğer türler sırayla gruplanır, böylece karma anahtarlar iki motor da aynı sıralar.
- `cron.once`, `test.throws` ve `cache.remember` kullanıcı fonksiyonlarının yanı sıra yerleşik fonksiyonları da geri çağrı olarak kabul eder. `db.count/exists` parametre dizisi dışında bir değerle çağrılırsa her iki motor da aynı hata metnini verir.
- `cache.ttl(k)` kalan saniyeyi döndürür: `-1` süresiz (no expiry), `0` süresi dolmuş veya anahtar yok (expired/absent).
- `log.timeEnd(label)` bilinmeyen veya çalışmayan bir etiket için `-1` döndürür; etiketler süreç genelidir ve `log.timeEnd` etiketi kaldırır.
- Proxy arkasında `req.protocol()` `X-Forwarded-Proto` ilk değerini küçük harfle döndürür (yoksa `http`); `req.host()` `X-Forwarded-Host`, yoksa `Host` başlığının ilk değerini kullanır; `req.secure()` protokol `https` olduğunda `true` döndürür. Virgülle ayrılmış proxy başlıklarında ilk değer kazanır.
- `defer call(...)` yalnızca fonksiyon gövdesinde kullanılabilir; çağrılan ifade ve argümanlar `defer` anında değerlendirilir, çağrı ise fonksiyon çerçevesi LIFO sırasıyla kapanırken yapılır. `return` ve hata unwinding yollarında çalışır; `try` yakalarsa çalışmaz, fonksiyon çıkarken çalışır. `finally`'den farklı olarak `return` ile atlanmaz.
- `ws.on/emit/off` geri çağrıları motor örneğine (request scope) aittir; süreç geneli değildir. `ws.on('message', fn)` geri çağrısı `(handle, text)` alır, dönüş değeri yok sayılır. `ws.emit` kayıtlı geri çağrıları kayıt sırasında çalıştırır ve sayıyı döndürür. Canlı sunucuda, sunulan kök dizindeki `ws.apex3` dosyası her gelen metin çerçevesi için taze bir motorla çalıştırılır ve `(handle, text)` ile `ws.emit('message', ...)` çağrılır; dosya yoksa kanca hiç çalışmaz. Böylece geri çağrılar istek ömrünü aşmaz, hot-reload ve izolasyon korunur.
- `cache.save(path)` / `cache.load(path)` TTL önbelleğini deterministik JSON anlık görüntüsü olarak yazar/okur (`[["key","value",ttl],...]`). `load` bozuk dosyada mevcut girdileri değiştirmeden `false` döndürür.

