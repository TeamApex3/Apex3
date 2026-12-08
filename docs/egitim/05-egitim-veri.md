# 05 - JSON, CSV, XML

**Goal:** yapılandırılmış veriyi okumak, yazmak ve dönüştürmek.

## 1. JSON nesnesi = `[anahtar,değer]` çiftleri

Apex3'te düz `{...}` nesne sözdizimi yok. JSON nesnesi, iki elemanlı dizilerden oluşan bir dizidir:

```apex3
let kullanici = [["ad", "Ada"], ["yas", 30]];
io.write(json.get(kullanici, "ad") + "\n");
```

Bu gösterim sayesinde `arr.*` ve `json.*` aynı veri üzerinde çalışır.

## 2. JSON adresleri

#### json
| Address | Signature | Purpose | Legacy name |
|---|---|---|---|
| `json.del` | `(o, k)` | [anahtar,değer] nesnesinden alanı siler, bool döndürür | — |
| `json.get` | `(o, k[, def])` | Alanın değerini veya verilirse defaultı döndürür | — |
| `json.has` | `(o, k)` | [anahtar,değer] nesnesinde alan var mı, bool döndürür | — |
| `json.keys` | `(o)` | Nesnenin tüm anahtarlarını dizi olarak döndürür | — |
| `json.merge` | `(a, b)` | İki [anahtar,değer] nesnesini tek nesnede birleştirir | — |
| `json.read` | `(s)` | JSON metnini [anahtar,değer] çiftleri yapısına çevirir | `json.parse` |
| `json.set` | `(o, k, v)` | Alana değer atar (yerinde) ve nesneyi döndürür | — |
| `json.values` | `(o)` | Nesnenin tüm değerlerini dizi olarak döndürür | — |
| `json.write` | `(v)` | Değeri JSON metnine serileştirir | `json.stringify` |

`json.read(s)` metni bu çift yapısına çevirir; `json.write(v)` tersini yapar. Diziyi yazdırmak için `conv.str` değil `json.write` kullan.

## 3. CSV

CSV satırları dizi dizisidir; `csv.objects` ise `[anahtar,değer]` nesneleri dizisine çevirir.

```apex3
let csv = "ad,yas\nAda,30\nAli,40";
let satirlar = csv.parse(csv);
io.write(json.write(satirlar) + "\n");
let nesneler = csv.objects(csv);
io.write(json.get(nesneler[0], "ad") + "\n");
```

#### csv
| Address | Signature | Purpose | Legacy name |
|---|---|---|---|
| `csv.fromObjects` | `(objs)` | [anahtar,değer] nesnelerinden CSV metni üretir | — |
| `csv.objects` | `(text)` | CSV metnini [anahtar,değer] nesneleri dizisine çevirir | — |
| `csv.parse` | `(text)` | CSV metnini satır ve hücre dizilerine ayırır | — |
| `csv.stringify` | `(rows)` | Satır dizilerinden RFC 4180 tarzı CSV metni üretir | — |

## 4. XML

`xml.read(s)` bir düğüm ağacı döndürür; `xml.name`, `xml.text`, `xml.attr`, `xml.children`, `xml.get` ile gezinirsin.

#### xml
| Address | Signature | Purpose | Legacy name |
|---|---|---|---|
| `xml.attr` | `(node, k)` | XML düğümünün belirtilen özniteliğini döndürür | — |
| `xml.children` | `(node)` | XML düğümünün alt düğümlerini döndürür | — |
| `xml.get` | `(node, name)` | İsimle eşleşen ilk alt düğümü döndürür, yoksa nil | — |
| `xml.name` | `(node)` | XML düğümünün etiket adını döndürür | — |
| `xml.read` | `(s)` | XML metnini ayrıştırıp düğüm yapısı döndürür | — |
| `xml.text` | `(node)` | XML düğümünün metin içeriğini döndürür | — |

## 5. Çalışan example

```apex3
<apex3>
let o = [["ad","Ada"],["yas",30]];
let o2 = json.set(o, "sehir", "Izmir");
io.write("ad=" + json.get(o2, "ad") + " sehir=" + json.get(o2, "sehir") + "\n");
io.write("var mi=" + conv.str(json.has(o2, "yas")) + "\n");
io.write(json.write(json.merge(o2, [["ad","Veli"]])) + "\n");

let x = xml.read("<kitap dil='tr'>Apex3</kitap>");
io.write(xml.name(x) + " | " + xml.text(x) + " | " + xml.attr(x, "dil") + "\n");
</apex3>
```

## 6. Exercise

Bir CSV metnini `csv.parse` ile satırlara ayır, `arr.map` ile her satırın ilk hücresini büyüt, `csv.stringify` ile geri yaz. (İpucu: `fn ilk(satir) { return text.upper(satir[0]); }`)

<details>
<summary>Solution</summary>

```apex3
<apex3>
fn ilk(satir) { return text.upper(satir[0]); }
let satirlar = csv.parse("ada,30\nali,40");
io.write(csv.stringify(arr.map(satirlar, ilk)) + "\n");
</apex3>
```

</details>

## Next lesson

[Files and paths](06-egitim-dosya.md) — `fs.*`, `path.*`, `upload.*`.
