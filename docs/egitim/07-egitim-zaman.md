# 07 - Time, Scheduler, Cache

**Goal:** tarih/saat üretmek, gecikmeli ve yinelenen iş kurmak, süreli veri saklamak.

## 1. Zamanı okumak ve biçimlendirmek

- `clock.now()` → `YYYY-AA-GG SS:DD:SS`
- `clock.today()` → `YYYY-AA-GG`
- `clock.epoch()` → Unix saniyesi
- `clock.fmt(t[, fmt])`, `clock.iso(t)`, `clock.fromEpoch(t)`
- `clock.parse(text[, fmt])` metni epoch'a çevirir
- `clock.add(t, n, unit)` birim `s/m/h/d`
- `clock.diff(a,b)` → `b - a` saniye
- `clock.weekday(t)` → 0 Pazar

## 2. Zamanlayıcılar

```apex3
fn tik() { io.write("tik\n"); }
let id = clock.after(tik, 100);      // bir kez
let tekrar = clock.repeat(tik, 1000); // her saniye
clock.stopAfter(id);
clock.stopRepeat(tekrar);
```

`cron.every(interval, fn)` / `cron.cancel(id)` aynı olay döngüsünü kullanan kısa biçimdir. Aralık `"5s"` metni veya `5000` milisaniye olabilir.

`clock.sleep(ms)` ise bloke eder; sunucu içinde kullanma.

#### clock
| Address | Signature | Purpose | Legacy name |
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
#### cron
| Address | Signature | Purpose | Legacy name |
|---|---|---|---|
| `cron.cancel` | `(id)` | Zamanlanmış işi iptal eder, bool döndürür | — |
| `cron.every` | `(interval, fn)` | İşlevi verilen aralıkla tekrarlar ve zamanlayıcı kimliği döndürür | — |

## 3. Önbellek

`cache.set(k, v, ttl)` süreli saklar; `cache.get`, `cache.has`, `cache.del`, `cache.clear`, `cache.keys`, `cache.size`, `cache.ttl` ( `-1` sonsuz, `0` dolmuş/yok ). `cache.incr` atomiktir ve TTL'yi korur.

`cache.save(path)` / `cache.load(path)` anlık görüntüyü diske yazar/yükler; `load` bozuk dosyada mevcut veriye dokunmaz.

#### cache
| Address | Signature | Purpose | Legacy name |
|---|---|---|---|
| `cache.clear` | `()` | Önbellekteki tüm girişleri siler | — |
| `cache.del` | `(k)` | Anahtarı siler; silinmişse true döndürür | — |
| `cache.expire` | `(k, ttl)` | Anahtarın kalan ömrünü ttl saniyeye ayarlar; bool döndürür | — |
| `cache.get` | `(k)` | Anahtarın saklanan değerini, yoksa nil döndürür | — |
| `cache.has` | `(k)` | Anahtar önbellekte mevcut mu, bool döndürür | — |
| `cache.incr` | `(k[, delta])` | Sayısal değeri atomik olarak artırır, TTL'yi korur ve yeni değeri verir | — |
| `cache.keys` | `()` | Önbellekteki tüm anahtarları dizi olarak döndürür | — |
| `cache.load` | `(path)` | Dosyadan serileştirilmiş önbellek içeriğini yükler | — |
| `cache.save` | `(path)` | Önbelleğin serileştirilmiş içeriğini dosyaya yazar | — |
| `cache.set` | `(k, v, ttl)` | Değeri ttl saniyelik ömürle saklar | — |
| `cache.size` | `()` | Önbellekteki giriş sayısını döndürür | — |
| `cache.ttl` | `(k)` | Kalan TTL saniyesini döndürür: -1 süresiz, 0 süresi dolmuş veya yok | — |

## 4. Çalışan example

```apex3
<apex3>
io.write("bugun=" + clock.today() + "\n");
io.write("epoch=" + conv.str(clock.epoch()) + "\n");

cache.set("sayac", 1, 60);
io.write(conv.str(cache.incr("sayac")) + "\n");
io.write("ttl=" + conv.str(cache.ttl("sayac")) + "\n");
cache.expire("sayac", 10);
io.write("yeni ttl=" + conv.str(cache.ttl("sayac")) + "\n");
</apex3>
```

## 5. Exercise

Bir anahtarı TTL'siz (`-1`) sakla, `cache.save` ile geçici dizine kaydet, `cache.clear` yapıp `cache.load` ile geri yükle ve değeri yaz.

<details>
<summary>Solution</summary>

```apex3
<apex3>
let p = path.join(sys.tmp(), "apex3_cache.json");
cache.set("mesaj", "merhaba", -1);
cache.save(p);
cache.clear();
cache.load(p);
io.write(cache.get("mesaj") + "\n");
fs.remove(p);
</apex3>
```

</details>

## Next lesson

[Network and URL](08-egitim-ag.md) — `net.*`, `url.*`, `qs.*`, `enc.*`.
