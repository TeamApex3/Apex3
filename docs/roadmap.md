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

## Kısıtlar / Notlar
- MinGW GCC 16.2.0 (32-bit): C++14 hedefi, `std::filesystem` yok.
- miniz `MINIZ_NO_STDIO` ile bellek-tabanlı derlenir (MinGW `_wfopen_s` yok).
- Win32 API'leri ANSI (A) sürümleri kullanılır; kullanıcı adı/klasöründe non-ASCII
  karakter olan yollarda sorun çıkabilir (ileride Unicode'a geçiş hedeflenir).
- Registry kaynağı `http(s)://` olmalıdır; WinINet `file://` desteklemez.
