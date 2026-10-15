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

## Kısıtlar / Notlar
- MinGW GCC 16.2.0 (32-bit): C++14 hedefi, `std::filesystem` yok.
- miniz `MINIZ_NO_STDIO` ile bellek-tabanlı derlenir (MinGW `_wfopen_s` yok).
- Win32 API'leri ANSI (A) sürümleri kullanılır; kullanıcı adı/klasöründe non-ASCII
  karakter olan yollarda sorun çıkabilir (ileride Unicode'a geçiş hedeflenir).
- Registry kaynağı `http(s)://` olmalıdır; WinINet `file://` desteklemez.
