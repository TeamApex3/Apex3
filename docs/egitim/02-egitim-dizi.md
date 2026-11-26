# 02 — Diziler ve test

**Amaç:** `arr.*` ile dizi dönüşümleri, `test.*` ile örnek içinde doğrulama yazmak.

## 1. Diziyi ikiye ayır: yerinde mi, yeni mi?

| Tür | Adresler | Kural |
|---|---|---|
| **Yeni dizi döndürür** | `map`, `filter`, `slice`, `unique`, `union`, `intersect`, `diff`, `flatten`, `flatMap`, `reverse`* | Kaynağı bozmaz; sonucu `let` ile al |
| **Kaynağı değiştirir** | `add`, `put`, `del`, `pop`, `clear`, `sort`, `reverse`* | Diziyi doğrudan günceller |
| **Tek değer döndürür** | `find`, `first`, `last`, `pos`, `has`, `count`, `some`, `every`, `reduce` | Koşul veya toplama |

`arr.reverse` hem yerinde çevirir hem diziyi döndürür; iki sütunda da görünür.

## 2. Geri çağrı = fonksiyon adı

Apex3'te anonim `fn` yok. Callback olarak **tanımlanmış fonksiyonun adını** verirsin:

```apex3
fn buyuk(x) { return x > 2; }
fn kare(x) { return x * x; }
fn toplam(acc, x) { return acc + x; }
```

`arr.map(dizi, kare)`, `arr.filter(dizi, buyuk)`, `arr.reduce(dizi, toplam, 0)`.

## 3. Tam adres listesi

#### arr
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
| `arr.intersect` | `(a, b)` | İki dizinin ortak benzersiz öğelerini döndürür | — |
| `arr.join` | `(a, b)` | İki diziyi birleştirip yeni bir dizi döndürür | `array.concat` |
| `arr.last` | `(a)` | Son öğeyi, boş dizide nil döndürür | `array.last` |
| `arr.map` | `(a, fn)` | Her öğeyi geri çağrıyla dönüştürüp yeni dizi üretir | `array.map` |
| `arr.partition` | `(a, fn)` | Öğeleri koşula uyan ve uymayan olarak iki diziye ayırır | — |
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
| `arr.union` | `(a, b)` | İki dizinin benzersiz birleşimini döndürür | — |
| `arr.unique` | `(a)` | Yinelenen öğeleri kaldırılmış yeni dizi döndürür | `array.unique` |
| `arr.zip` | `(a, b)` | İki diziyi [x,y] çiftleri olarak eşleştirir | `array.zip` |
#### test
| Adres | İmza | Amaç | Eski ad |
|---|---|---|---|
| `test.eq` | `(actual, expected)` | İki değeri eşitlik açısından sınar, farklıysa hata verir | — |
| `test.fail` | `(message)` | Verilen mesajla koşulsuz test hatası oluşturur | — |
| `test.no` | `(value)` | Değerin yanlış (falsy) olmasını bekler | — |
| `test.ok` | `(value)` | Değerin doğru (truthy) olmasını bekler | — |

## 4. Çalışan örnek

```apex3
<apex3>
fn cift(x) { return x % 2 == 0; }
fn kare(x) { return x * x; }
fn topla(acc, x) { return acc + x; }

let sayilar = [1, 2, 3, 4, 5, 6];
let ciftler = arr.filter(sayilar, cift);
let kareler = arr.map(ciftler, kare);

test.eq(conv.str(ciftler), "[2,4,6]");
test.eq(arr.reduce(kareler, topla, 0), 56);
test.ok(arr.has(sayilar, 6));
test.eq(arr.pos(sayilar, 9), -1);
test.no(arr.every(sayilar, cift));

io.write("ciftler=" + json.write(ciftler) + "\n");
io.write("kareler=" + json.write(kareler) + "\n");
test.ok(true);
</apex3>
```

Diziyi yazdırırken `conv.str` yerine `json.write` kullan: ilki `"Array"` verir, ikincisi gerçek içeriği.

## 5. Alıştırma

`[1,2,3,4]` dizisini `arr.chunk` ile ikişerli parçalara böl, her parçanın toplamını `arr.reduce` ile bul ve sonuçları `io.write` ile yaz. Beklenen: `[3,7]`.

<details>
<summary>Çözüm</summary>

```apex3
<apex3>
fn topla(acc, x) { return acc + x; }
fn parcaToplami(p) { return arr.reduce(p, topla, 0); }

let parcalar = arr.chunk([1,2,3,4], 2);
let toplamlar = arr.map(parcalar, parcaToplami);
io.write(json.write(toplamlar) + "\n");
</apex3>
```

</details>

## Sıradaki ders

[Metin ve HTML](03-egitim-metin.md) — `text.*` ile metin işleme, `html.*` ile güvenli çıktı.
