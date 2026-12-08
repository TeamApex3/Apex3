# 03 - Text and HTML

**Goal:** `text.*` ile metin parçalama/dönüştürme, `html.*` ile çıktıyı güvenli hale getirme.

## 1. Metin = dizi değil, ama dizi gibi davranır

`text.split(s, sep)` metni diziye çevirir; `text.join(a, sep)` diziyi metne çevirir. Bu ikisi, dizi dersindeki `arr.*` ile metin arasındaki köprüdür.

```apex3
fn buyut(s) { return text.upper(s); }

let parcalar = text.split("ali,veli,ayse", ",");
let buyukler = arr.map(parcalar, buyut);
io.write(text.join(buyukler, "-") + "\n");   // ALI-VELI-AYSE
```

## 2. Arama ve doğrulama

- `text.has(s, needle)` → bool
- `text.pos(s, needle)` → ilk indeks veya `-1`
- `text.count(s, needle)` → geçme sayısı
- `text.starts`, `text.ends` → önek/sonek
- `text.match(s, regex)` → düzenli ifade eşleşmesi

## 3. Biçimlendirme

- `text.trim`, `text.upper`, `text.lower`, `text.title`
- `text.pad(s, len[, fill])`, `text.repeat(s, n)`, `text.reverse(s)`
- `text.slice(s, start[, len])`, `text.truncate(s, n)`
- `text.slug`, `text.camel`, `text.snake` → URL/kod adı üretimi
- `text.format(pat[, arg, ...])`, `text.lines(s)`, `text.words(s)`

## 4. Tam adres listesi

#### text
| Address | Signature | Purpose | Legacy name |
|---|---|---|---|
| `text.camel` | `(s)` | Metni camelCase biçimine çevirir | `string.camel` |
| `text.count` | `(s, needle)` | Alt dizenin metinde geçme sayısını döndürür | — |
| `text.ends` | `(s, suffix)` | Metin belirtilen son ekle bitiyor mu, bool döndürür | `string.endsWith` |
| `text.format` | `(pat[, arg, ...])` | Kalıptaki yer tutucuları verilen değerlerle doldurur | `string.format` |
| `text.has` | `(s, needle)` | Metin alt dizeyi içeriyor mu, bool döndürür | `string.contains` |
| `text.join` | `(a, sep)` | Dize dizisini ayırıcı ile birleştirir | `string.join` |
| `text.lines` | `(s)` | Metni satır dizisine böler | `string.lines` |
| `text.lower` | `(s)` | Metni küçük harfe çevirir | `string.lower` |
| `text.match` | `(s, regex)` | Düzenli ifadeyle eşleşen alt dizilerin listesini döndürür | — |
| `text.pad` | `(s, len[, fill])` | Metni verilen uzunluğa doldurur; default dolgu boşluktur | `string.padLeft`, `string.padRight` |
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
#### html
| Address | Signature | Purpose | Legacy name |
|---|---|---|---|
| `html.attr` | `(s)` | Metni HTML öznitelik değeri için kaçışlar | `string.htmlAttr` |
| `html.escape` | `(s)` | Metni HTML gövdesi için kaçışlar | `string.html` |

## 5. HTML kaçırma neden önemli

Kullanıcıdan gelen metni doğrudan yazarsan `<script>` çalışabilir. `html.escape` gövde için, `html.attr` öznitelik için kullan:

```apex3
<apex3>
let adi = req.query("ad");
io.write("<p>Merhaba " + html.escape(adi) + "</p>");
io.write("<input value='" + html.attr(adi) + "'>");
</apex3>
```

## 6. Çalışan example

```apex3
<apex3>
fn buyut(s) { return text.upper(s); }

let cumle = "  apex3 dilini ogren  ";
io.write("[" + text.trim(cumle) + "]\n");
io.write(text.title("merhaba dunya") + "\n");
io.write(text.slug("Apex3 ile Web!") + "\n");
io.write(text.format("{0} + {1} = {2}", 2, 3, 5) + "\n");
io.write(json.write(text.words("bir iki uc")) + "\n");
io.write(html.escape("<b>x</b>") + "\n");
</apex3>
```

## 7. Exercise

`"a,b,c"` metnini parçala, `arr.map` ile her parçayı büyüt, `text.join` ile `-` ayıracıyla birleştir. Expected: `A-B-C`.

<details>
<summary>Solution</summary>

```apex3
<apex3>
fn buyut(s) { return text.upper(s); }
io.write(text.join(arr.map(text.split("a,b,c", ","), buyut), "-") + "\n");
</apex3>
```

</details>

## Next lesson

[Numbers](04-egitim-sayi.md) — `math.*` ile hesaplama, istatistik ve rastgelelik.
