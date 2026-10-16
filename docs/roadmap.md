# Apex3 Yol Haritası

## Faz 0 — İskelet  ✅
- CMake (C++14, MinGW), klasör yapısı, `git`
- `common/Source` + `common/Diagnostics` (satır/sütun hata altyapısı)
- `common/Xml` + `config/Config`
- `template/TemplateScanner` (HTML ↔ `<apex3>` ayrımı)
- CLI: `apex3 run | lint | serve | version`

## Faz 1 — Paket Yöneticisi (altyapı)  ✅
- `common/Fs` (Win32), `common/Sha256`, `common/Http` (WinINet)
- `third_party/miniz` (gömülü ZIP) → `.apackage` oku/yaz
- `packages/PackageManifest`, `Registry`, `Lockfile`, `PackageArchive`, `PackageManager`
- `config.xml` yeni şema: `<config>`, `<dependencies>`, `<packages>`
- CLI: `apex3 -i/-r/-u/-ls/search/info/pack`, `-g`
- Node.js tarzı `apex3_packages/`, npm tarzı `@Apex3/...` scope'ları
- Path-traversal koruması, sha256 doğrulaması, `apex3.lock`

## Faz 2 — Lexer & Parser  ✅
- `lexer/Token` + `lexer/Lexer` (kod tokenizer, yorum/kaydırma, hata raporlama)
- `ast/Ast` (ifade + deyim düğümleri, S-expression çıktısı)
- `parser/Parser` (özyinelemeli iniş, öncelik sırası, hata kurtarma)
- `parser/TemplateParser` (şablon blokları → tek `Program`)
- CLI: `apex3 parse <dosya>` (AST) ve `apex3 tokens <dosya>` (token akışı)

## Faz 3 — Interpreter + Canlı Hata Yönetimi  ✅
- `interp/Value` (değer modeli, callable/class/instance/env)
- `interp/Interpreter` (tree-walking evaluator; aritmetik, kısa devre, çağrı, `this`,
  `new`/`__construct`, kalıtım, `for`/`while`, kapanışlar)
- `interp/Renderer` (segment sıralı yürütme; AST'i canlı tutar, bloklar arası durum paylaşılır)
- Yerleşikler: `Write`, `str`, `len`, `int`, `now`
- Hataları yakala, raporla, süreci ayakta tut (canlı runtime)
- `apex3 run` artık ifadeleri/deyimleri çalıştırıp HTML'e basıyor

## Faz 4 — OOP & Modüller  ✅
- `class`, `new`, `this`, metotlar/kalıtım, kapanışlar (tree motoru)
- `import "path"` → `apex3_packages/`'ten runtime yükleme, `.apx3` parçaları
- UTF-8 BOM koruması, modül başına tek yükleme (`import-once`)
- CLI: `apex3 run examples\modules.apex3`

## Faz 5 — HTTP Sunucusu + Live Reload  ✅
- `src/server/`: `HttpRequest` (parse/urlDecode), `Router` (405/403/404, dizin
  index, uzantısız, statik content-type, `nearestConfig`, hata overlay), 
  `HttpServer` (WinSock, `select`, erişim logu)
- `request` / `response` + `setHeader`/`redirect` yerleşikleri, `Write()` tamponu
- Per-dizin `config.xml` (`.htaccess` mantığı), hot reload (stat-based)
- CLI: `apex3 serve [port]`; Registry E2E + `apex pack` doğrulandı

## Faz 6 — Bytecode VM + GC + Standart Kütüphane  ✅
- `src/vm/`: AST → bytecode derleyici (geri sıçramalar, upvalue'ler, sınıflar),
  yığın VM (per-statement kurtarma), mark-sweep GC (`gc()`, eşik 1024 alloc,
  kök: stack/globals/classes/frames/chunk sabitleri/pin)
- **Varsayılan motor VM**; `--tree`/`--vm` bayrakları + `<vm enabled="..."/>`
  ile ağaç yürütmeciye geri dönüş (`Renderer` engine seçimi)
- VM hata mesajları tree ile bayt-paritesinde (127 testin çoğu çift-motor
  parite testi)
- Standart kütüphane: `string/array/math/time/json/http` namespace'leri +
  çekirdekler (`Write/str/len/int/now/header/query/body/status/setHeader/
  redirect/gc`)

## Faz 7 — Canlı Hata Sayfası + `Apex3.Info()`  ✅
- Hata mesajları İngilizceye çevrildi (~120 string); iki motorda bayt-paritesi
  korundu (parite testleri genişletildi)
- CLI hataları stderr'a düz metin yazılır (`error: ... --> file:line:col` + caret);
  süreç çıkış kodu 1
- `src/server/ErrorPage.{h,cpp}`: tam ekran hata/bilgi sayfası şablonu
  (`htmlEscape`, `collectInfoRows`, `renderInfoPage`, `renderErrorPage`)
- Router: 403/404/405/500 + render hatası artık tam ekran sayfayı döndürür;
  report+overlay 2sn otomatik yenileme; throw modunda yenileme yok;
  eski `apex3-errors` overlay kaldırıldı (gövde tamamen değiştirilir)
- `Value::Namespace` (tree) + VM namespace altyapısı üzerinden `Apex3.Info()`
  iki motorda çalışır: `Info("anahtar")` → basit veri; `Info()` → tam ekran
  HTML bilgi sayfası (`Write()`/echo özel işaretli dizi tanır)
- `ArrayObj.pageData` işareti ile Write, Info() dizisini HTML sayfa olarak basar
- `test_errorpage.cpp` + genişletilmiş parite/serve testleri (135 test)

## Faz 8 — Tree Stdlib Paritesi  ✅
- Tree motoruna `string`, `array`, `math`, `time`, `json`, `http` namespace'leri
  eklendi; VM ile birebir aynı üye adları, aritelikler ve hata mesajları
- `gc()` tree'de 0 döner (ref-counting yok); VM'de toplanan nesne sayısı
- VM'de kalan Türkçe hata dizgileri İngilizceye çevrildi (time.parse, json
  derinlik, array insert/remove) — parite + tutarlılık
- `json.parse` iki motorda da nesneleri `[[k,v],...]` çift dizisi olarak
  döndürür (Instance değil) — parite düzeltildi
- Kapsamlı parite testi: tüm namespace üyeleri tek şablonla iki motorda da
  doğrulandı (aynı çıktı)

## Faz 9 — try / catch / throw  ✅
- Lexer: `try`, `catch`, `throw` anahtar sözcükleri
- AST: `ThrowStmt`, `TryStmt` (S-expression yazdırma dahil)
- Parser: `throw <ifade>;` ve `try { } catch (değişken) { }` sözdizimi
- Tree motoru: `UserThrow` sinyali (ReturnSignal gibi); `try` bloğu hem
  `UserThrow` hem `RuntimeError` yakalar — çalışma zamanı hatasında `.message`
  alanı olan `Error` nesnesi bağlanır; yakalanmayan throw hata olarak raporlanır
- VM: `OP_THROW`, `OP_PUSH_HANDLER`, `OP_POP_HANDLER` opcode'ları; handler
  stack (catchIp, stackSize, frameCount); `run()` döngüsü RuntimeError'ı
  handler varsa catch'e yönlendirir (yoksa yukarı yayar)
- Compiler: TryStmt/ThrowStmt derlemesi; handler operand'ı opcode sonrası
  emit edilir (emitJump pattern'i)
- Parite testleri: `vm_parity_try_catch_throw` (6 senaryo); win64+win32
  testler geçti

## Faz 10 — Otomatik Kaçırma (auto-escape) + `esc()`  ✅
- `<apex3= ifade >` echo çıktısı varsayılan olarak HTML ile kaçırılır
  (`<`, `>`, `&`, `"`, `'`); XSS koruması
- `Write()` ham çıktı üretir (kaçırma yok)
- `esc(değer)` iki motorda da eklenir: değeri HTML kaçırıp string döner
- `Apex3.Info()` tam HTML sayfaları kaçırılmaz (pageData işareti korunur)
- Renderer `evaluateToOutput` üzerinden echo; her iki motorda da escape uygulanır
- Parite testleri: `vm_parity_escape` (6 senaryo)

## Faz 11 — `sqlite` Namespace (Gömülü SQLite)  ✅
- `third_party/sqlite3.{c,h}` (SQLite 3.53.4 amalgamation; `-w` ile derlenir,
  miniz gibi gömülü) + `common/SqliteConn` sarmalayıcısı (hata mesajı üreten
  open/exec, prepared statement tabanlı queryHeader/queryRows)
- `sqlite` namespace iki motorda da bayt-paritesinde: `sqlite.version()`,
  `sqlite.open(path)` → 1-based integer handle (açılamazsa hata fırlatır),
  `sqlite.close(h)`, `sqlite.exec(h, sql)` (noktalı virgülle ayrılmış çoklu
  deyim destekli), `sqlite.query(h, sql)` → ilk satır başlık + veri satırları
  (array-of-arrays, `json.parse` mantığı)
- Bağlantı kayıtları motor-özel (Interpreter/Vm üyesi, global değil) — parite
  testlerinde iki motordaki handle kimlikleri birebir aynı
- `vm_parity_sqlite` + `vm_parity_sqlite_errors` (bozuk SQL, geçersiz handle,
  tip hataları dahil hata paritesi); `examples/sqlite.apex3` uçtan uca doğrulandı
- 140 test, 0 hata

## Sunucu Kimlik Görünürlüğü (ara iş)  ✅
- Her HTTP yanıtında `Server: Apex3 0.1.0` + `X-Powered-By: Apex3 0.1.0`
  header'ları (devtools Network sekmesinden görünür)
- HTML gövdelere `</body>` öncesine `window.Apex3` global'i: JS konsolunda
  `Apex3` → `{name, version, server}` (`Object.freeze`); CSS/JSON gibi non-HTML
  yanıtlara dokunulmaz, `Content-Length` enjeksiyon sonrası hesaplanır
- `server_identity_headers` + `server_console_script_injection` birim testleri;
  canlı sunucu duman testiyle doğrulandı (142 test, 0 hata)

## Faz 12 — sqlite Parametreli Sorgular + İşlem API'si  ✅
- `SqliteParam` (Null/Int/Float/Text etiketli struct — C++14, `std::variant`
  yok; bool → tam sayı 1/0, nil → NULL) + `SqliteConn` prepared statement
  katmanı: `execPrepared`/`queryPrepared` tek prepare geçişiyle çalışır;
  parametreli SQL **tek deyim** olmak zorunda (artık sondaki INSERT sessizce
  yutulmaz — `--`/`/* */` yorumları hariç), placeholder/parametre sayısı
  birebir eşleşmeli, step hataları raporlanır
- `common/SqliteConn.h` sarmalayıcısına eklenen `lastInsertId()`/`changes()`
  (`sqlite3_last_insert_rowid` / `sqlite3_changes`) — bağlantı yokken `0`
  döner (motor katmanı zaten `invalid handle` hatası verir)
- API (iki motorda bayt-paritesi): `sqlite.exec(db, sql [, params])` —3. argüman varsa prepared yol (`?` placeholder'ları; bool → 1/0, nil → NULL),
  2. argüman formu çoklu-deyim `sqlite3_exec` olarak kalır;
  `sqlite.query(db, sql [, params])` — her iki form da tek prepare geçişinde
  header+rows üretir; `sqlite.lastId(db)`, `sqlite.changes(db)`,
  `sqlite.begin(db)` / `sqlite.commit(db)` / `sqlite.rollback(db)`
- Yeni hata mesajları iki motorda birebir aynı: imza (`... has an invalid
  signature`), `expects an array of parameters`, `parameters must be scalar
  values`, `expects N parameter(s), got M`, `SQL must be a single statement`,
  `sqlite.begin() failed: ...`
- `vm_parity_sqlite_params` (tam çıktı assertion'lı: parametreli CRUD, tip
  dönüşümleri, lastId/changes, rollback/commit) + `vm_parity_sqlite_param_errors`
  (15 hata senaryosu); `examples/sqlite.apex3` parametreli INSERT'e geçirildi
  ve `apex3 run` ile uçtan uca doğrulandı
- 144 test, 0 hata

## Faz 13 — http POST/PUT/DELETE + `http.request`  ✅
- `common/Http.cpp`'ye `Http::request(method, url, body, headerLines)`:
  `InternetCrackUrlA` ile URL ayrıştırma (yalnızca http/https şeması kabul
  edilir), `InternetConnectA` + `HttpOpenRequestA` + `HttpSendRequestA` akışı —
  her HTTP metodu için tek yol; gövde varsa ve çağrı sahibi bir Content-Type
  vermemişse `application/x-www-form-urlencoded` otomatik eklenir
- API (iki motorda bayt-paritesi; tree+VM'de tek `httpCall` yardımcısı):
  `http.post(url [, body [, headers]])`, `http.put(...)` ve `http.delete(...)`
  aynı imzayla, `http.request(method, url [, body [, headers]])` düşük düzey —
  hepsi `[durum, gövde]` döndürür; başlıklar `"Ad: değer"` metin dizisidir
- Parite düzeltmesi: VM `http.get` tip mesajı tree ile hizalandı
  (`http.get() expects a string URL`); `Http.cpp` içindeki Türkçe ara mesajlar
  İngilizceye çevrildi (`HTTP status N`, `InternetOpen failed`)
- `vm_parity_http_verbs` (12 imza/tip/şema/bağlantı senaryosu — ağ erişimi yok,
  bağlantı reddi `127.0.0.1:1` üzerinden); E2E kendi sunucusuyla: POST → 200 +
  gövde aynası, PUT/DELETE metotları sunucudan 405 ile teyit edildi,
  `http.request` + özel başlık echo doğrulandı
- `docs/language.md` tablosu: `http` satırı genişletildi + unutulmuş `sqlite`
  satırı eklendi
- Not: Router yalnızca GET/HEAD/POST kabul ediyor — sunucu tarafı PUT/DELETE
  (REST için) Faz 15 kapsamı
- 145 test, 0 hata

## Faz 14 — Güvenlik Katmanı + Sunucu Sertliği  ✅

`config.xml` web kökünde açıkta servis ediliyordu; şimdi runtime varsayılan
olarak savunmaya geçti.

- **Red listesi** (`server/Security.{h,cpp}` → `isDeniedPath`): `config.xml`
  (sırları tutar), `.env*`, gizli dizinler (`.git`, `.svn`, `.htaccess`),
  `*.sql *.db *.sqlite* *.log *.lock *.key *.pem *.bak *.old *~` yedekleri ve
  `apex3_packages/` mağazası — hepsi **404** ile cevaplanır (varlığın kendisi
  bile doğrulanmaz). Proje `<security deny="*.inc, private/*"/>` ile genişletebilir,
  `hidden="false"` gizli-dosya kuralını kaldırmayı seçebilir
  (`config.xml` kuralı yine de kalır). İstek yolu içinde `..` veya `%2e%2e`
  varsa 403. Reddedilen yollar **404**, traversal **403** (ayrım kasıtlı:
  traversal ihlalidir, eksik dosya değildir).
- **Yerel dizin yapılandırması**: `Router::nearestConfig` ile `.htaccess`
  mantığı — en yakın üst dizindeki `config.xml` yalnızca **whitelist**
  alanları (`<errors>`, `<vm>`, extensions, güvenlik başlıkları) alt dizinlere
  uygulanır. `<server> <database> <session> <log> <packages>` gibi kök
  ayarları alt dizinden miras alınamaz.
- **Host başlığı allowlist** (DNS-rebinding koruması): `localhost`, `127.0.0.1`,
  `[::1]`, `*.localhost` ve `server.host` her zaman kabul edilir; proje
  `<security hosts="shop.example.com, 10.0.0.5"/>` ile liste tanımlayabilir,
  `hosts="*"` ile kapatabilir. Yetkisiz `Host:` → **403**.
- **Sertlik başlıkları** her yanıta: `X-Content-Type-Options: nosniff`,
  `X-Frame-Options` (varsayılan `SAMEORIGIN`), `Referrer-Policy:
  strict-origin-when-cross-origin`; isteğe bağlı `Content-Security-Policy`
  ve `Strict-Transport-Security` (`<security><headers .../></security>`).
  Başlık değerleri CRLF/NUL'dan arındırılır (`sanitizeHeaderValue`) —
  yanıt başlığı enjeksiyonu mümkün değil.
- **Rate limiting**: IP başına varsayılan 300 istek / 60sn, aşım sonrası 15sn
  ban (`<security rate window ban/>`, `rate="0"` ile kapatılır). Aşım → **429**
  + `Retry-After`; red listesine takılan istekler `404` sayılır (limit
  hesabı sızıntı aracı olmasın), traversal `403` sayılır.
- **Kimlik görünürlüğü (varsayılan AÇIK)**: `Server: Apex3 <sürüm>`,
  `X-Powered-By: Apex3 <sürüm>` başlıkları ve HTML'e enjekte edilen
  `window.Apex3` konsol betiği — birisi merak edip bakarsa "bu ne sunucu/dil"
  görsün. `<server identity="off"/>` ile tamamen kapatılır (başlıklar
  script'in kurduğu `Server` başlığını da siler). Daha önce konsol betiği
  her yanıta gizlice ekleniyordu; artık bu da anahtarlı.
- **gzip + ETag/304**: miniz `mz_deflateInit2(-15)` ham deflate + elle
  sarılan gzip konteyneri (CRC32 + ISIZE kuyruğu doğrulanır); yalnızca
  sıkıştırılabilir türler (`text/*`, `application/json`, JS, SVG...),
  `Accept-Encoding: gzip` varsa ve `gzip;q=0` ile vazgeçilmemişse;
  `Vary: Accept-Encoding` eklenir. ETag yalnızca **200 + Set-Cookie'siz**
  yanıtlarda üretilir; `If-None-Match` eşleşmesi **304** verir. Kişiselleştirilmiş
  yanıtta `Cache-Control: private, no-store`.
- **Erişim logu**: `<log file="access.log" format="common|combined"/>` —
  `file` yazmak loglamayı otomatik açar (`enabled="false"` geri alır);
  log dosyası otomatik olarak red listesine girer.
- **`errors detail="local|always|never"`**: kaynak/konum detayı yalnızca
  loopback (veya `always`) istemcilere gösterilir; uzak istemci "Internal
  Server Error" alır, dosya adı/satır sızmaz. `routeRequest` bilinmeyen
  istemci adresini local sayar (CLI/offline davranış değişmedi).
- **`apex3 audit`**: yapılandırmayı + servis edilen ağacı tarar (config
  kökte mi, hassas dosya var mı, `0.0.0.0` dinleme, session secret yok,
  plaintext DB şifresi, rate limit kapalı, `detail="always"`, identity durumu,
  bu derleme için mevcut sürücüler...). Çıkış kodu: `0` temiz, `1` uyarı,
  `2` kritik (CI için).
- `docs/database.md` + `docs/language.md` §5/§9 güncellendi.

**Test:** `test_server.cpp` (red listesi, globMatch, başlık CRLF, sertlik
başlıkları, rate limiter, host allowlist, ETag/304, gzip roundtrip + CRC,
identity on/off uçtan uca, `detail` geçişi), `test_config.cpp` (yeni bölümler).
- 204 test, 0 hata (win32 + win64)

## Faz 15 — `db` Namespace (PDO Benzeri) + İmzalı Session  ✅

- **`common/Db.{h,cpp}`**: soyut `DbConn` arayüzü (`open/close/exec/query/
  execPrepared/queryPrepared/lastInsertId/changes/version/isOpen/driver`),
  `DbParam`/`DbRow`/`DbResult` taşıyıcıları ve `createDbConn(driver, error)`
  fabrikası. Üç sürücü:
  - `sqlite` — mevcut gömülü SQLite (`SqliteConn` artık `DbConn`'e miras,
    `sqlite.*` namespace'i aynı implementasyonu kullanır)
  - `odbc` — Windows `odbc32.dll` (sürücü yöneticisi hazır) → **herhangi bir
    SQL sunucusuna** ODBC sürücüsü üzerinden bağlanır; metin parametreleri
    `SQL_C_CHAR`/`SQL_VARCHAR` ile bağlanır
  - `mysql`/`mariadb` — libmariadb (opsiyonel, `APEX3_WITH_MARIADB`; bulunamazsa
    derleme kırılmaz, sadece "mysql not available" hatası verir)
  - `lastInsertId()` ODBC'de taşınabilir değil → `0`; MySQL/SQLite gerçek değer
    döner.
- **DSN ayrıştırma** (`parseDbDsn`): `sqlite:./data/app.db`, `mysql:host=...;
  port=...; dbname=...; charset=...; connect_timeout=...`,
  `odbc:Driver={...};Server=...;` (ham bırakılır), `oledb:...`; `:` içermeyen
  tek argüman **connection adıdır** (config'teki `<connection name=.../>`).
- **`<database>` config**: `<database default="app">` içinde
  `<connection name driver host port dbname user password[-env|-file]
  charset timeout path dsn/>`; driver yazılmazsa `path`'ten çıkarılır.
  Sırlar için `password-env="VAR"` ve `password-file="yol"` (ilk satır);
  plaintext `password` kabul edilir ama `hasPasswordText` işaretlenir ve
  `apex3 audit` uyarır.
- **API (iki motorda bayt-paritesi)**: `db.open([ad|dsn [, kullanıcı [, şifre]]])`,
  `db.drivers()`, `db.driver(h)`, `db.version(h)`, `db.exec(h, sql [, params])`,
  `db.query(h, sql [, params])` → `[başlık_dizisi, satır_dizisi, ...]`,
  `db.close(h)`, `db.lastId(h)`, `db.changes(h)`,
  `db.begin(h)`/`db.commit(h)`/`db.rollback(h)`.
  `?` placeholder'ları `params` dizisiyle bağlanır (sql enjeksiyonuna karşı);
  parametreli SQL **tek statement** olmalıdır (sona gizli INSERT düşmesin);
  placeholder sayısı tam eşleşmelidir (eksik değer yanlışlıkla NULL bağlanmasın).
  Handle'lar `sqlite.*` ile aynı havuzda (1-tabanlı), `db.close` sonrası
  kullanım "invalid handle" hatası verir.
- **İmzalı session** (`interp/Session.{h,cpp}`): `<session secret|secret-env|
  secret-file cookie samesite secure maxage/>` — cookie değeri
  `<hmac-sha256-hex>.<percentEncodedPayload>` biçimindedir; ziyaretçi içeriği
  **kesinlikle forge edemez**. İmzalama/değişiklik/yanlış secret → oturum
  sıfırlanır. Sırrı `<session>` içinde vermek mümkün, önerilen
  `secret-env="APEX3_SESSION_SECRET"`. Sırrı olmayan projeler (geliştirme
  modu) imzasız klasik cookie ile çalışmaya devam eder — mevcut davranış
  bozulmadı. Cookie `Path/HttpOnly/SameSite/Secure/Max-Age` ayarları
  `<session>`'dan gelir; `setSession(k,v)` / `session(k)` / `destroySession()`
  iki motorda da aynı.
  Payload'daki `;`/`=`/CR/LF percent-encode edilir → `Set-Cookie` başlığı
  parçalanamaz/yeni çift sızdırılamaz.
- **`common/Hmac.{h,cpp}`**: RFC 4231 test vektörleriyle doğrulanmış
  `hmacSha256Hex` (uzun anahtar için ham 32 bayt özet kullanılır), sabit
  zamanlı karşılaştırma, rastgele hex, percent-encode.
- Yeni testler: `test_db.cpp`, `test_hmac.cpp`, `test_interp.cpp` (imzalı
  cookie), `test_vm.cpp` (`vm_parity_db_namespace`).
- Doküman: `docs/database.md`, `examples/db-*.apex3`.
- **205 test, 0 hata** (win32 + win64 derlemelerinde).

## Faz 16 — Tek Dosyalık İkili + Dağıtım Doğrulaması

- **`APEX3_STATIC_EXE` (varsayılan ON)**: MinGW'de
  `-static -static-libgcc -static-libstdc++` ile `libgcc`, `libstdc++` ve
  `libwinpthread` bağlayıcıda gömülür; `bin\` klasöründe yalnız `apex3.exe`
  (~5,6 MB) kalır ve yanında DLL taşınmaz. Dosyanın içe aktardığı tek
  DLL'ler sistem DLL'leridir (`KERNEL32`, `WS2_32`, `WININET`, `ODBC32`,
  UCRT/msvcrt) — bunlar her Windows'ta vardır. DLL kopyalama adımı statikte
  devre dışı bırakıldı (paket şişmesin); `APEX3_STATIC_EXE=OFF` verilirse
  eski davranışa dönülür.
- Doğrulama: `PATH` yalnızca `C:\Windows\system32;C:\Windows` olacak biçimde
  kısıtlanıp boş bir dizine kopyalanan tek `apex3.exe` ile
  `version/lint/run/audit` çalıştırıldı (hepsi çıkış 0), HTTP sunucusu
  18/18 duman testini geçti. Yani paket, hiçbir ek DLL olmadan kendi başına
  çalışır.
- **Betikler**: `install.ps1` artık gereklilikleri DLL dosya listesiyle
  değil, paket içinden `apex3.exe version` çalıştırarak doğrular (kesik
  arşiv veya eksik çalışma zamanı = kurulum hatası). `build-installer.ps1`
  aynı doğrulamayı stage'e uygular ve sıfır DLL'i hata saymaz.
- **Kaldırma düzeltmesi**: Windows, çalışma dizini olan (herhangi bir
  sürecin CWD'si) dizini silmeye izin vermez; kullanıcı betiği kurulum
  klasöründen çalıştırdığında klasör hiç silinmiyordu. Phase2 artık
  `-WorkingDirectory %TEMP%` ile başlar, kendi CWD'sini dışarı çeker ve
  10 denemelik tekrarla siler; `Uninstall.cmd` da önce `cd /d "%TEMP%"` yapar
  (`pause` sırasında cmd dizini kilitlemesin diye). Üç senaryo (dışarıdan
  mutlak yol, kurulum dizininden, `Uninstall.cmd` ile) da doğrulandı; geçici
  `apex3-uninstall-*.ps1` artığı kalmaz.
- Paket içeriği: `bin\apex3.exe`, `include\`, `docs\` (4 md), `examples\`
  (db örnekleri dahil), kurulum/kaldırma betikleri, README/VERSION/ARCH.
  MySQL/MariaDB native sürücüsü opsiyoneldir (`libmariadb` ile derlenir ve o
  durumda `libmariadb.dll` ister); `apex3 audit` eksik sürücüyü kritik
  raporlar, ODBC yolu ek dosya gerektirmez.

## Faz 17 — Tek Dosyalık Kurulum + Dosyaya Gömülü Dokümanlar

- **Gömülü varlıklar**: `cmake/embed_assets.cmake` aynı varlık listesinden iki
  şey üretir — derleme adiminda `.rc` (docs, examples, `include/apex3/apex3.h`
  RCDATA olarak exe'ye girer) ve yapilandirma adiminda
  `apex3_asset_names.h` (kaynak adlari C++ sabit listesi). Iki uretim de
  ayni listeden geldigi icin birbirinden kopamaz; docs/ornek eklemek icin
  CMake listesine bir satir yazmak yeterlidir.
- **`apex3 help [konu]` / `apex3 examples [ad]`**: dokumanlar ve ornek
  sayfalar calistirilabilir dosyanin icindedir; `help` konu listesini ilk
  satir aciklamalariyla basar, tek konu verilirse belgenin tamamini.
  `examples hello`, `examples hello.apex3` ve `examples parts/greeter`
  ayni dosyaya gider. `apex3 help header` herkese-acik basligi basar.
- `EnumResourceNamesA` bu aracl zincirinde (windres + GNU ld) kaynak sayimini
  yanlis donerken `FindResourceA` dogru calisiyor; bu yuzden konu listesi
  kaynak tablosundan degil, uretilen ad listesinden gelir ve her adim
  mevcutluk kontroluyle suzulur.
- **Kendini kuran kurulum**: `Apex3-Setup-<surum>-<arch>.exe` =
  `[exe][zip][16 bayt kuyruk]`. Kuyruk 8 bayt `"APX3PKG\0"` imzasi, uint32
  zip boyutu ve tamamlayicisindan olusur (rastgele veri payload sanilmaz).
  `src/packages/SelfExtract.{h,cpp}` okur/çıkarır: exe bolgesi
  `bin/apex3.exe`, ZIP bolgesi docs/examples/include/install.ps1 olarak
  hedefe yayilir; cikarma isini `PackageArchive` yapar, bu yuzden
  `..` ile disari cikma korumasi da gecerlidir.
- **Kurulum modu**: komut verilmediginde veya ilk arguman `-` ile
  basladiginda (dosya paket tasiyorsa) `selfinstall` calisir; secenekler
  `--scope user|machine`, `--install-dir`, `--no-path`, `--quiet` ve yalnizca
  dosyalari acan `--extract-to <dir>`. Kurulum `install.ps1`'i cagirir (ayni
  betik, ayni kurulum/kaldirma mantigi), gecici acma dizini sonunda temizlenir.
- `PackageArchive::extractFromMemory` eklendi; `extract` ile paylasilan
  `extractEntries` yardimcisi tek dongude toplandi.
- **Paketleme**: `build-installer.ps1` iki mimari icin de kendini acan
  kurulum dosyasini uretir ve `--extract-to` ile kendini dogrular (girdi
  listesi + cikarilan exe'nin `version` vermesi). Inno Setup ciktisinin adi
  carpismasin diye `-InnoSetup` eki aldi.
- Yeni testler: `test_embedded.cpp`, `test_selfextract.cpp` (payload
  roundtrip, bozuk/eksik kuyruk reddi, arsiv hatalisi).
- **Simge**: `Apex3_logo.ico` `.rc` icine `APEX3_ICON ICON` olarak yazilir,
  boylece exe (ve uzerine payload eklenmis kurulum dosyasi) Explorer, konsol
  penceresi ve kisayol gorunumunde ayni logoyu tasir. Logo pakete de girer;
  install.ps1 onu `Apex3`, `Apex3 Docs` ve `Uninstall Apex3` kisayollarinin
  simgesi yapar. Inno Setup tarafi icin `SetupIconFile` +
  `UninstallDisplayIcon` + `[Icons]` guncellendi.
- **Payload tam pakettir**: ZIP `bin\apex3.exe` de dahil her seyi tasir;
  dosya 7-Zip/Rar ile elle acilip `Install.cmd` calistirildiginda da kurulum
  calisir (once bin disarida birakilmisti; elle acilimda "eksik dosya
  'bin\apex3.exe'" hatasina yol aciyordu). Kendiliginden acildiginda
  `SelfExtract` ayni exe'yi zaten yazdigindan tekrar zararsizdir; ayrica
  `install.ps1` bin eksigi durumunda yan klasordeki `Apex3-Setup-*.exe`
  dosyasini gosterecek sekilde yardimci mesaj verir.
- **`apex3` argumansiz + taze konsolda** kullanim bilgisini basar ve pencerenin
  kapanmasini bekler; boylece Start Menu'deki `Apex3` kisayolu cift
  tiklandiginda cikti okunabilir.
- `apex3 audit` icinde kalmis olmus `levelRank` yardimcisi kaldirildi (her
  derlemede `-Wunused-function` uyarisi uretiyordu).
- **210 test, 0 hata** (win32 + win64); derleme uyarissiz.

## Faz 18 — Ortak Sistem/Platform/Net Katmanı + Linux (POSIX)  ✅

Aynı çekirdek kod Windows ve POSIX (Linux/macOS) için derleniyor; dallanma
yalnızca üç yerde toplandı: `common/Platform`, `net/NetSocket` ve dosya/süreç
sarıcıları. `src/` genelinde `windows.h` yalnızca `#ifdef _WIN32` arkasında.

- **`common/Platform`**: `processId`, `sleepMs`, `monotonicMilliseconds`,
  `localTime` (`localtime_s` ↔ `localtime_r`) ve `name()`
  ("win64"/"win32"/"linux"/"macos"/"msys"/"posix"). Sunucu istek süresi ve
  `Apex3 Info()` sayfası bu arayüz üzerinden çalışıyor; `platformName()`
  `ErrorPage`'ten buraya taşındı — MSYS artık `msys` raporluyor (eskisi
  `unknown` idi).
- **`net/NetSocket`**: WinSock ↔ BSD soketleri tek arayüzde: `initialize`,
  `listenTcp`, `accept`, `connectTcp`, `waitReadable`, `sendAll`, `receive`,
  `setReceiveTimeout`, `peerAddress`, `lastError`, `closeHandle`.
  `HttpServer` yalnız bu arayüz üzerinden çalışıyor; `main.cpp`'deki
  `windows.h` bağımlılığı tamamen kalktı.
- **`common/Http` iki dal**: Windows tarafı WinINet (IE proxy ayarları,
  chunked, redirect); POSIX tarafı ortak soketli istemci (HTTP/1.1,
  `Connection: close`, `Content-Length`, chunked çözümü, 5'e kadar
  redirect, göreli `Location`). TLS ortak OpenSSL olarak Faz 19'da iki
  platformu birleştirecek. `Http.h` arayüzü hiç değişmedi.
- **`common/Fs`**: `stat` / `opendir` / `realpath` / `getcwd` / `$HOME` ve
  yerel ayraç kuralları (`toNativeSlashes`, `join`, `parent`, `absolute`
  POSIX'te `/`; `absolute` "." ve "x/.." bilesenlerini temizler).
  `test_fs.cpp` ayraç beklentisi platform duyarlı hâle getirildi.
- **`packages/SelfExtract`**: `readlink("/proc/self/exe")` (macOS için
  `_NSGetExecutablePath`), `fork` + `execv("/bin/sh", "-c")`, 
  `looksInteractive` → `isatty(STDIN_FILENO)`.
- **Gömme iki mod**: Windows `.rc` (RCDATA, ham bayt) ↔ POSIX `OUT_CPP`:
  dosyalar C++ dizi literaline çevrilir (`apex3_asset_data.h` +
  `apex3_assets.cpp`) ve **tek seferlik** `apex3core`'a girer (hedef başına
  .rc gerekmez). Gömme betiği artık derleyicinin `_WIN32` tanımlayıp
  tanımlamadığını `check_cxx_source_compiles` ile soruyor; POSIX'te
  `_GNU_SOURCE` açılıyor (`-std=c++14` POSIX arayüzleri gizliyor) ve
  `unixODBC` bulunamazsa `APEX3_NO_ODBC` veriliyor.
- **Varlık bayt paritesi**: `file(READ)` satır sonlarını normalize ederken
  `.rc` ham baytı gömüyor — CRLF'li bir varlıkta iki platform farklı
  `apex3 examples` boyutu gösterirdi (iki örnek dosyada tek CR bulundu, LF'e
  normalize edildi). Betik artık CR/NUL içeren varlıkta **derlemeyi
  durdurup** ne yapması gerektiğini söylüyor; `.gitattributes` ile varlıklar
  checkout'ta LF kalıyor.
- **POSIX paketi**: `installer/build-linux.sh` → `dist/apex3-<surum>-linux-x64.tar.gz`
  (`bin/`, `include/`, `docs/`, `examples/`, `install.sh`, `uninstall.sh`,
  `README.md`, `VERSION`, `ARCH`); arşiv asılıp girdi listesi **ve** ikili
  `version` ile doğrulanıyor. `.sh` dosyaları LF zorunlu (CRLF'de kabuk
  belirsiz hata verir), `machine` kapsamı root ister, `PATH` `~/.profile`
  veya `/etc/profile.d/apex3.sh` üzerinden yazılır. `apex3 selfinstall`
  POSIX'te paket kökündeki `install.sh`'ı çalıştırır (`-InstallDir`,
  `-Scope`, `-NoPath`, `-Quiet`; `--install-dir` biçimi de kabul edilir).
- **Doğrulama**: win32 + win64 + **POSIX (MSYS2)** — üçünde de **210 test,
  0 hata**; duman testi (18 kontrol: 304/403/429/gzip/ETag/access log) hem
  Windows hem POSIX sunucusuna karşı **18/18**; `help`/`examples`/hata
  mesajları bayt bayt parite (tek fark baskı satır sonu: Windows CRLF, POSIX
  LF). Linux doğrulaması WSL/docker olmadığından MSYS2 POSIX ortamı üzerinden
  yapıldı (gcc 15.3, `_WIN32` tanımsız).

## Faz 19 — Ortak TLS (OpenSSL)  (plan)

- `net::TlsSocket` (WinSock/BSD üzerinde OpenSSL): `Http::request` https
  desteği, `serve --tls` (sunucu tarafı sertifika/anahtar), paket indirme
  `https://` için WinINet tamamen bırakılıyor.
- `APEX3_WITH_TLS` varsayılan ON, statik OpenSSL ile tek exe; kapalıysa
  açık ve anlaşılır hata ("TLS disabled by build").

## Faz 20 — Dil Özellikleri  (plan)

- Şablon sözdizimi ve standart kütüphaneye yeni yetenekler; her özellik
  şartnameye (`docs/language.md`) kayıt, test ve örnek ile gelir.
- Dil hataları "birebir hata mesajı" kuralına bağlı: Windows ve POSIX aynı
  metni üretir.

## Faz 21 — Güvenlik  (plan)

- Form/AJAX katmanının CSRF, imzalı token ve doğrulama eki; oturum sabitleme
  ve gizli bilgi sızıntısı denetimleri derinleşir.
- `apex3 audit` kapsamında makinece okunabilir denetim raporu.

## Faz 22 — Form / AJAX  (plan)

- `<form>` işleyicisi, sunucu tarafı doğrulama, dosya yükleme sınır ve tür
  denetimi; AJAX için JSON uçları ve tek yönlü veri akışı.
- Gömülü dokümanlara `forms` konusu eklenir (`apex3 help forms`).

## Faz 23 — Routing  (plan)

- `route` tabanlı yönlendirme: metot eşleşmesi, parametreler
  (`/yazi/<id>`), öncelik ve 404/405 yanıt kuralları — üç platformda aynı
  davranış.

## Faz 24 — Keep-alive + İş Parçacığı  (plan)

- HTTP/1.1 keep-alive, istek başına zamanaşırlı bağlantı ve sabit boyutlu
  iş parçacığı havuzu; `net::` katmanı `waitReadable` ile zaten hazır.
- Oran sınırlayıcı ve erişim günlüğü çoklu bağlantı altında korunmalı.

## Faz 25 — Veritabanı  (plan)

- `db`/`sqlite` üzerine hazırlanmış sorgu, eşleme ve hata raporu
  geliştirmeleri; sürücü yükleme (ODBC/MySQL) kurulum belgeleriyle
  birlikte. MariaDB native sürücü bu araç zincirinde paket olarak
  bulunamadığı için `APEX3_WITH_MARIADB` kapalı kalıyor.

## Faz 26 — DX (Geliştirici Deneyimi)  (plan)

- Hata mesajı konumu ve önerileri, `lint` uyarı sınıfları, hızlı önizleme
  modu ve düzenlenebilir çıktı biçimleri.

## Faz 27 — Vitrin  (plan)

- Paket deposuna örnek bir vitrin uygulaması (routing + form + db birlikte
  kullanılır), kurulumdan sonra `apex3 serve` ile çalışır durumda.

## Faz 28 — ASan / Fuzz / Bench  (plan)

- Adresleyici Sanitizer ile tam test koşusu, lexer/parser/ayraç için
  fuzz hedefleri, istek/sn ve bellek ölçümü; üç platformda karşılaştırmalı
  tablo.

## Kısıtlar / Notlar
- MinGW GCC 16.2.0 (32-bit): C++14 hedefi, `std::filesystem` yok.
- İki MSYS2 ortamı birlikteyken win32 derlemesi için `mingw32\bin`'in
  `ucrt64\bin`'den **önce** PATH'te olması gerekir; aksi halde 32-bit
  `cc1plus.exe` 64-bit `libstdc++-6.dll`'i yükler ve
  `STATUS_INVALID_IMAGE_FORMAT (0xC000007B)` ile sessizce 1 döner.
- miniz `MINIZ_NO_STDIO` ile bellek-tabanlı derlenir (MinGW `_wfopen_s` yok).
- Win32 API'leri ANSI (A) sürümleri kullanılır; kullanıcı adı/klasöründe non-ASCII
  karakter olan yollarda sorun çıkabilir (ileride Unicode'a geçiş hedeflenir).
- Registry kaynağı `http(s)://` olmalıdır; WinINet `file://` desteklemez.
- **Linux/POSIX (Faz 18)**: doğrulama ortamı MSYS2 POSIX katmanıdır (gcc
  15.3, `_WIN32` tanımsız) — WSL/docker kurulu değil. Gerçek Linux'ta
  derleme aynı CMake akışından geçer; `unixODBC` kurulu değilse `db` ODBC
  sürücüsü `APEX3_NO_ODBC` ile kapanır (sqlite/mysql etkilenmez).
  MariaDB native sürücü MSYS2 deposunda bulunamadığından `APEX3_WITH_MARIADB`
  kapalıdır.
- Gömülü varlıklar LF ile sınırlıdır: Windows `.rc` ham baytı gömerken POSIX
  üretici `file(READ)` ile okur ve satır sonlarını normalize eder; CRLF'li
  bir varlık iki platformda farklı boyut gösterirdi. `.gitattributes`
  checkout'u LF tutar, `cmake/embed_assets.cmake` CR/NUL görürse derlemeyi
  açıkça durdurur.
- Konsol çıktısının satır sonları platform kuralıdır (Windows metin kipi
  `\r\n`, POSIX `\n`); `help`/`examples`/hata mesajları **içerik** olarak
  bayt bayt aynıdır.
