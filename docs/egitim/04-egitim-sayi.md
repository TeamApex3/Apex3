# 04 - Numbers

**Goal:** `math.*` ile temel hesaplama, istatistik ve deterministik rastgelelik.

## 1. Dönüşüm ve yuvarlama

- `math.num(s)` → metni sayıya çevirir (`string.toInt/toFloat` eski adı)
- `math.abs`, `math.sign`, `math.trunc`, `math.floor`, `math.ceil`, `math.round`
- `math.roundTo(x, digits)` → ondalık basamağa göre yuvarlar
- `math.clamp(x, lo, hi)`, `math.lerp(a, b, t)`

## 2. Toplu işlemler

`math.sum`, `math.avg`, `math.median`, `math.percentile(a, p)`, `math.variance`, `math.stddev` bir **sayı dizisi** alır.

```apex3
let notlar = [80, 90, 100];
io.write("ort=" + conv.str(math.avg(notlar)) + "\n");
io.write("med=" + conv.str(math.median(notlar)) + "\n");
```

## 3. Tam sayı ve rastgele

- `math.gcd(a,b)`, `math.lcm(a,b)` → ortak bölen/kat
- `math.pow(x,y)`, `math.sqrt(x)`
- `math.rand()` → 0–1 arası; `math.randInt(lo,hi)` → tam sayı

## 4. Tam adres listesi

#### math
| Address | Signature | Purpose | Legacy name |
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

## 5. Çalışan example

```apex3
<apex3>
let x = -3.75;
io.write("abs=" + conv.str(math.abs(x)) + "\n");
io.write("floor=" + conv.str(math.floor(x)) + "\n");
io.write("ceil=" + conv.str(math.ceil(x)) + "\n");
io.write("roundTo=" + conv.str(math.roundTo(3.14159, 2)) + "\n");
io.write("clamp=" + conv.str(math.clamp(15, 0, 10)) + "\n");
io.write("gcd=" + conv.str(math.gcd(12, 18)) + " lcm=" + conv.str(math.lcm(12, 18)) + "\n");
io.write("stddev=" + conv.str(math.stddev([2,4,4,4,5,5,7,9])) + "\n");
</apex3>
```

## 6. Exercise

`[10, 20, 30, 40]` dizisinin ortalamasını, varyansını ve `%75` yüzdeliğini yaz. Expected: `25`, `125`, `32.5` (yüzdelik yönteme göre değişebilir; `math.percentile` dokümanındaki tanıma bak).

<details>
<summary>Solution</summary>

```apex3
<apex3>
let a = [10,20,30,40];
io.write("avg=" + conv.str(math.avg(a)) + "\n");
io.write("var=" + conv.str(math.variance(a)) + "\n");
io.write("p75=" + conv.str(math.percentile(a, 75)) + "\n");
</apex3>
```

</details>

## Next lesson

[JSON, CSV, XML](05-egitim-veri.md) — veri değişimi biçimleri.
