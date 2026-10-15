# Apex3 Dil Şartnamesi (taslak)

> Durum: **Faz 6 (bytecode VM) + canlı hata sayfası**. Kod okunur, ayrıştırılır
> ve `apex3 run` / `apex3 serve` ile çalıştırılır; hatalar raporlanır, süreç
> ayakta kalır. Varsayılan yürütme motoru bytecode VM'dir; `--tree` ile ağaç
> yürütmeciye geçilebilir. Hata mesajları İngilizcedir; iki motorda birebir
> aynıdır.

## 1. Genel Bakış

Apex3 — **A**dvanced **P**rogramming **E**xtension for **X**ML/HTML —, HTML içine
gömülen, sunucu taraflı çalışan bir dildir. PHP'nin `<?php ?>` modeline benzer;
ancak etiket sözdizimi HTML dostudur ve dil nesne tabanlıdır.

- **Dosya uzantıları:** `.apex3` (sayfa/program), `.apx3` (parça/bileşen/include).
- **Yapılandırma:** `config.xml`.
- **Çalışma biçimi:** canlı (live). Kod her çalıştırıldığında denetlenir; hata
  bulunursa raporlanır ve süreç çalışmaya devam eder.

## 2. Şablon Modeli

Bir `.apex3` dosyası iki tür içerik barındırır:

1. **Literal HTML** — olduğu gibi çıktıya gider.
2. **Apex3 kod blokları** — yalnızca sunucuda çalışır, istemciye asla gitmez.

```
<h1>Merhaba</h1>
<apex3>
    let user = new User("Ali");
    Write(user.greet());
</apex3>
<p>Şimdi: <apex3= now() ></p>
```

| Sözdizimi            | Anlamı                                   |
|----------------------|------------------------------------------|
| `<apex3> ... </apex3>` | Kod bloğu (ifade/komut dizisi)           |
| `<apex3= ifade >`     | Kısa çıktı (ifadenin sonucunu yazdırır)  |

**Otomatik kaçırma (auto-escape):** `<apex3= ifade >` etiketinin çıktısı
varsayılan olarak HTML ile kaçırılır (`<`, `>`, `&`, `"`, `'` → karşılık gelen
HTML varlıkları). Böylece kullanıcı girdisi XSS'e karşı korunur. Ham (kaçırılmamış)
çıktı için `Write()` kullanın veya `esc()` ile açıkça kaçırın:

```apex3
let name = request.query("ad") ?? "Dünya";
<apex3= name >        <!-- otomatik kaçırılır (güvenli) -->
Write(name);          <!-- ham çıktı (kaçırılmaz) -->
Write(esc(name));     <!-- açıkça kaçırılmış çıktı -->
```

- `Write()` ham çıktı üretir (kaçırma yok).
- `esc(değer)` bir değeri HTML kaçırıp string olarak döner.
- `Apex3.Info()` gibi tam HTML sayfaları kaçırılmaz (sayfa bütünlüğü korunur).

**Güvenlik kuralı:** `<apex3>`/`<apex3=>` etiketleri ve içerikleri yanıtta
üretilmez. Yalnızca üretilen çıktı istemciye gider.

Etiketler büyük/küçük harf duyarsızdır (`<APEX3>` = `<apex3>`).

## 3. Geçici Söz Dizimi (hedef)

```
fn greet(name) {
    return "Merhaba, " + name + "!";
}

class User {
    fn __construct(name) {
        this.name = name;
    }
    fn greet() {
        return "Merhaba " + this.name;
    }
}

let user = new User("Ali");
if (user.name != nil) {
    Write(greet(user.name));
}
```

- **Değer tipleri:** `nil`, `bool`, `int`, `float`, `string`, `array`, `function`, `object`.
- **Diziler:** PHP gibi sıralı anahtar-değer haritaları.
- **Kapsam:** blok bazlı; `let` ve `fn` bildirir.
- **Yorum:** `//` ve `/* ... */` (kod bloklarında).

### try / catch / throw

```apex3
try {
    throw "bir hata oluştu";
} catch (e) {
    Write(e);            // kullanıcı throw'u: doğrudan değeri bağlar
}

try {
    let x = nil;
    let y = x.field;     // çalışma zamanı hatası
} catch (err) {
    Write(err.message);  // Error nesnesi: .message alanı
}
```

- `throw <ifade>;` bir değer fırlatır ve en yakın `catch`'e kadar yayılır.
- `try` bloğunda hem kullanıcı `throw`'u hem de çalışma zamanı hataları
  yakalanır.
- Kullanıcı `throw`'unda `catch (e)` değişkeni fırlatılan değere bağlanır.
- Çalışma zamanı hatasında `e`, `.message` alanı olan bir `Error` nesnesine
  bağlanır.
- Yakalanmayan `throw`'lar hata olarak raporlanır (canlı çalışma modunda
  süreç ayakta kalır).

## 4. Canlı Çalışma Kuralları

- Parse ve statik denetim yürütmeden önce çalışır.
- Bulunan her sorun **satır/sütun** bilgisiyle raporlanır.
- Bir hata süreci sonlandırmaz; sunucu/worker ayakta kalır.
- `config.xml` içindeki `<errors mode="throw">` bu davranışı katı moda çevirir.

### 4.1 Tam Ekran Hata Sayfası

`serve` sırasında bir hata oluşursa yanıt gövdesi **tamamen** hata sayfasıyla
değiştirilir (kısmi çıktı korunmaz). Sayfa şunları gösterir:

- Hata türü rozeti (`RUNTIME ERROR`, `NOT FOUND`, ...)
- Türkçe/İngilizce hata mesajı (HTML kaçışlı)
- Dosya, satır/sütun ve kaynak satırı + imleç (`^`)
- Motor, istek, sürüm bilgileri
- **Reload** ve **Back** düğmeleri

`errors.mode="report"` + `errors.overlay="true"` (varsayılan): sayfa 2 saniyede
bir otomatik yenilenir; kaynağı kaydedip hatanın kaybolduğunu görürsünüz.
`errors.mode="throw"` veya `overlay="false"`: otomatik yenileme yok; sayfa
statiktir. 403/404/405 yanıtları da aynı şablonu kullanır (refresh'siz).

### 4.2 `Apex3.Info()` — Çalışma Zamanı Bilgisi

`Apex3` ad alanı sunucu tarafından sağlanan yerleşik bir nesnedir. `Info()`
iki biçimde çalışır:

```apex3
<!-- tek anahtar: basit veri döner -->
<apex3= Apex3.Info("version") >        <!-- 0.1.0 -->
<apex3= Apex3.Info("engine") >         <!-- vm | tree -->
<apex3= Apex3.Info("platform") >       <!-- win64 | win32 -->
<apex3= Apex3.Info("uptime") >         <!-- saniye (int) -->
<apex3= Apex3.Info("errors") >         <!-- bu istekteki hata sayısı -->
<apex3= Apex3.Info("request") >        <!-- "GET /path" veya "" -->
```

```apex3
<!-- argümansız: tam ekran bilgi sayfası (Write ile) -->
Write(Apex3.Info());
```

```apex3
<!-- atanabilir ve indekslenebilir -->
let info = Apex3.Info();
Write(info[0][0] + "=" + info[0][1]);   <!-- "version=0.1.0" -->
```

| Anahtar | Tip | Açıklama |
|---------|-----|----------|
| `version` | string | `APEX3_VERSION_STRING` (ör. `0.1.0`) |
| `engine` | string | `vm` veya `tree` |
| `platform` | string | `win64` veya `win32` |
| `uptime` | int | Statik başlangıçtan saniye |
| `request` | string | `METHOD path` veya boş |
| `errors` | int | Bu istekte raporlanan hata sayısı |

`Write(Apex3.Info())` veya `<apex3= Apex3.Info() >` çıktı, verilen tasarımdaki
tam ekran "Apex3 Runtime Info" sayfasıdır (HTML). `Info("anahtar")` her zaman
düz metin/int döner — HTML değil. `Write()` bunu özel işaretli bir dizi olarak
tanır ve HTML sayfa olarak basar; normal bir dizi değilseniz `str()` ile
düz metin alırsınız.

Bilgi sayfası `collectInfoRows()` ile üretilir; `Info("yok")` → `nil` döner.
Beklenmedik argüman sayısı: `Info() expects zero or one argument`.

## 5. `config.xml`

Her projede kök dizinde bulunur; `.htaccess` gibi davranır (bulunduğu dizine ve
alt dizinlere uygulanır).

```xml
<config>
  <server host="127.0.0.1" port="8080" root="./examples"/>
  <errors mode="report" overlay="true"/>
  <vm enabled="true"/>
  <extensions list=".apex3,.apx3"/>
  <dependencies>
    <package name="@Apex3/http-router" version="1.2.0"/>
  </dependencies>
  <packages>
    <registry url="https://ornek.com/apex3/index.xml"/>
    <install-dir>apex3_packages</install-dir>
  </packages>
</config>
```

| Alan               | Varsayılan    | Açıklama                                  |
|--------------------|---------------|-------------------------------------------|
| `server.host`      | `127.0.0.1`   | Dinlenecek adres                          |
| `server.port`      | `8080`        | Dinlenecek port                           |
| `server.root`      | `.`           | Yayın kök dizini                          |
| `errors.mode`      | `report`      | `report` (canlı) veya `throw` (katı)      |
| `errors.overlay`   | `true`        | Report modunda hata sayfasını 2sn'de bir otomatik yenile |
| `vm.enabled`       | `true`        | Bytecode VM (true) / ağaç yürütmeci (false) |
| `extensions`       | `.apex3,.apx3`  | Tanınan dosya uzantıları                  |
| `dependencies`     | —             | Paket bağımlılıkları                      |
| `packages.registry`| —             | `index.xml` kayıt defteri URL'leri        |
| `packages.install-dir` | `apex3_packages` | Kurulum dizini                       |

Paket sistemi ayrıntıları: [packages.md](packages.md).

## 6. `import` / Modüller

```apex3
import "greeter.apx3";      // göreli yol veya paket yolu
Write(hello());             // modül fonksiyonu artık erişilebilir
```

- Bir modül **yalnızca bir kez** yüklenir (aynı istekte tekrar `import`
  etkisizdir).
- Modül, kendi kaynak dosyası üzerinden derlenir/yürütülür; hataları
  **modül dosyası** konumuyla raporlanır.
- Modüller `apex3_packages/` ve proje kökü üzerinden çözümlenir.

## 7. HTTP Sunucusu: `serve`, `request`, `response`

```powershell
apex3 serve            # config.xml'deki host/port ile
apex3 serve 9000       # port ezilir
```

- Statik dosyalar aynen servis edilir; uzantısı `config.extensions` içinde
  olan dosyalar render edilir (`index.apex3` dizin varsayılanı).
- Sunucu her istekte dosyayı yeniden okur → **hot reload** (değişiklik anında
  yansır).
- Per-dizin `config.xml`: en yakın üst dizindeki yapılandırma geçerli olan
  alanlarla birleştirilir (`.htaccess` mantığı).

Yerleşik istek/değerler:

| Ad                  | Anlamı                                      |
|---------------------|---------------------------------------------|
| `request.method`    | `GET`/`POST`/...                            |
| `request.path`      | İstek yolu                                  |
| `request.query`     | Sorgu anahtarları (ad → değer)              |
| `request.body`      | Ham gövde (metin)                           |
| `request.headers`   | Başlıklar (ad → değer)                      |
| `status(kod)`       | Yanıt durum kodu (varsayılan 200)           |
| `setHeader(ad, de)` | Yanıt başlığı ekler                         |
| `redirect(url)`     | 302 yönlendirme                             |

## 8. Motor Seçimi: VM ve Ağaç Yürütmeci

| Yöntem              | Etkisi                                       |
|---------------------|----------------------------------------------|
| (varsayılan)        | Bytecode VM                                  |
| `apex3 run --tree`  | Bu komut için ağaç yürütmeci                 |
| `apex3 run --vm`    | Bu komut için VM (config'i ezer)              |
| `<vm enabled="false"/>` | Proje genelinde ağaç yürütmeci           |

Her iki motor da aynı dil semantiğini ve aynı hata mesajlarını paylaşır;
testlerin çoğu iki motor arasında **parite** (çıktı + hata) denetler.

## 9. Standart Kütüphane

Çekirdek yerleşikler:

| Ad | Anlamı |
|----|--------|
| `Write(deger)` | Değeri çıktıya yazar |
| `str(d)` / `int(d)` | Metin / tamsayıya çevir |
| `len(d)` | Metin veya dizi uzunluğu |
| `now()` | Yerel zaman damgası (`YYYY-MM-DD HH:MM:SS`) |
| `gc()` | Zorla çöp toplama; toplanan nesne sayısı |

Namespace'ler:

| Namespace | Üyeler |
|-----------|--------|
| `string`  | `upper lower trim split join replace indexOf contains startsWith endsWith slice repeat padLeft padRight toInt toFloat` |
| `array`   | `push pop insert remove indexOf contains sort reverse slice concat clear` |
| `math`    | `abs floor ceil round sign min max pow sqrt random` |
| `time`    | `now today epoch format parse` |
| `json`    | `stringify parse` (nesneler `[[anahtar,değer],...]` çift dizisi olarak) |
| `http`    | `get(url)`; `post/put/delete(url [, gövde [, başlıklar]])`; `request(yöntem, url [, gövde [, başlıklar]])` → `[durum, gövde]`; ağ/HTTP hatası çalışma zamanı hatası verir (başlıklar: `"Ad: değer"` metin dizisi) |
| `sqlite`  | `version() open(yol) close(h) exec(h, sql [, params]) query(h, sql [, params]) lastId(h) changes(h) begin(h) commit(h) rollback(h)` — `?` placeholder'ları `params` dizisiyle bağlanır (sql enjeksiyonuna karşı) |
| `Apex3`   | `Info([anahtar])` — çalışma zamanı bilgisi veya tam ekran bilgi sayfası (bkz. §4.2) |

### Çekirdek Hata Mesajları (İngilizce, parite testli)

İki motor aynı mesajları üretir (`error: <msg>` + konum + caret, CLI'da stderr):

```
error: undefined variable 'x' --> page.apex3:3:12
  <apex3= x >
            ^
```

Sık karşılaşılanlar: `undefined variable`, `division by zero`, `property '<ad>'
not found on '<Sınıf>'`, `module not found`, `Info() expects zero or one argument`.
