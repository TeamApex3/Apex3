# 13 — Sistem ve yardımcılar

**Amaç:** çalışma zamanı bilgisi, süreç yönetimi, şablon/çeviri/postayı tanımak.

## 1. Sistem (`sys.*`)

Bilgi: `sys.version()`, `sys.platform()`, `sys.arch()`, `sys.pid()`, `sys.home()`, `sys.tmp()`, `sys.uptime()`, `sys.env(name)`.

Süreç: `sys.run(argv[, opts])` komutu çalıştırıp sonuç döndürür, `sys.shell(cmd[, opts])` kabuk komutu, `sys.spawn(argv[, opts])` arka planda başlatır, `sys.wait(h)` bekler, `sys.kill(h)` sonlandırır, `sys.exit(code)` script'i bitirir.

Güvenlik notu: `exec`/`sys.shell` yapılandırmada kapatılabilir; kullanıcı girdisini doğrudan kabuğa geçirme.

#### sys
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

## 2. Uygulama bilgisi (`app.*`, `vm.*`)

`app.info([key])` çalışma zamanı bilgilerini verir (eski `Apex3.Info`), `app.config()` config.xml'in sır içermeyen alt kümesini döndürür.

`vm.gc()` çöp toplayıcıyı tetikler (eski `gc`), `vm.memory()` bellek kullanımını verir.

#### app
| Adres | İmza | Amaç | Eski ad |
|---|---|---|---|
| `app.config` | `()` | config.xml'in güvenli alt kümesini [anahtar,değer] çiftleri olarak döndürür (sırlar çıkarılır) | — |
| `app.info` | `([key])` | Çalışma zamanı bilgilerini verir; anahtar verilirse tek değer, verilmezse tam bilgi sayfası | `Apex3.Info` |
#### vm
| Adres | İmza | Amaç | Eski ad |
|---|---|---|---|
| `vm.gc` | `()` | Çöp toplayıcıyı çalıştırır ve toplanan nesne sayısını döndürür | — |
| `vm.memory` | `()` | Sanal makinenin bellek kullanım bilgilerini döndürür | `vm.memoryInfo` |

## 3. Şablon, çeviri, posta

`tpl.partial(name[, data])` ve `tpl.layout(name, content[, data])` yeniden kullanılabilir parçalar üretir.

`i18n.t(key[, vars])` yerel katalogdan metin çevirir.

`mail.send(opts)` posta gönderir; seçenekler `[["to","..."],["subject","..."],["body","..."]]` biçimindedir.

#### tpl
| Adres | İmza | Amaç | Eski ad |
|---|---|---|---|
| `tpl.layout` | `(name, content[, data])` | İçeriği adlandırılmış şablon yerleşimine yerleştirir | — |
| `tpl.partial` | `(name[, data])` | Adlandırılmış kısmi şablonu veriyle işler | — |
#### i18n
| Adres | İmza | Amaç | Eski ad |
|---|---|---|---|
| `i18n.t` | `(key[, vars])` | Yerel ayar kataloğundan çeviri metnini döndürür | — |
#### mail
| Adres | İmza | Amaç | Eski ad |
|---|---|---|---|
| `mail.send` | `(opts)` | Seçeneklerdeki alıcıya SMTP veya geliştirme spool'u ile e-posta gönderir | — |

## 4. Çalışan örnek

```apex3
<apex3>
io.write("sürüm=" + sys.version() + "\n");
io.write("platform=" + sys.platform() + "/" + sys.arch() + "\n");
io.write("pid=" + conv.str(sys.pid()) + "\n");
io.write("geçici=" + sys.tmp() + "\n");
let info = app.info("version");
io.write("app=" + conv.str(info) + "\n");
</apex3>
```

## 5. Alıştırma

`sys.run` ile `["echo", "merhaba"]` çalıştır; çıktıyı `conv.str` ile yaz. Ardından `app.config()` anahtarlarını `json.keys` ile listele.

<details>
<summary>Çözüm</summary>

```apex3
<apex3>
let sonuc = sys.run(["echo", "merhaba"]);
io.write(conv.str(sonuc) + "\n");
io.write(json.write(json.keys(app.config())) + "\n");
</apex3>
```

</details>

## Eğitim tamamlandı

Artık bu 13 derste **39 namespace / 321 kanonik adresin tamamını** sırayla gördün. Phase 42 ile 40 namespace / 359 adrese ulaşıldı; Phase 44'te 42 kanonik adres daha eklendi ve toplam **40 namespace / 401 adres** oldu. Yeni ekler için [API referansına](../api-reference.md) ve [dil referansı §5.8'e](../language.md#58-extended-konueylem-helpers) bak. Tek kuralı hatırla:

```apex3
io.write(conv.str(42));   // yeni kod
Write(str(42));           // çalışır, ama eski
```

Kaynaklar:

- [Eğitim planı](00-egitim-plan.md)
- [API referansı](../api-reference.md) — tüm adresler, imzalar, eski adlar
- [Dil referansı](../language.md) — gramer ve kavramlar
- `apex3 help api` / `apex3 lint dosya.apex3` — çalışma zamanı rehberi
