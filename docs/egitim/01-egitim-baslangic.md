# 01 — Başlangıç ve ilk çıktı

**Amaç:** Apex3 dosyasının yapısını, temel grameri ve ilk üç kanonik adresi (`io`, `conv`, `err`) öğrenmek.

## 1. Bir Apex3 dosyası

Apex3, HTML içine gömülen bir dildir. Kod `<apex3>` bloğuna yazılır; doğrudan tarayıcıya çıktı `io.write` ile basılır.

```html
<!DOCTYPE html>
<apex3>
    io.write("Merhaba Apex3");
</apex3>
```

Çalıştır:

```bash
apex3 run merhaba.apex3
```

Kısa çıktı sözdizimi de vardır: `<apex3= ifade >` değeri doğrudan yazar.

## 2. Gramer (API değil)

| Yapı | Örnek | Not |
|---|---|---|
| Değişken | `let ad = "Ada";` | `var` yok |
| Fonksiyon | `fn topla(a, b) { return a + b; }` | Anonim `fn` yok; ad vermelisin |
| Koşul | `if (x > 0) { ... } else { ... }` | Süslü parantez zorunlu |
| Döngü | `for (let i = 0; i < 3; i = i + 1) { ... }` | `for (let x of dizi)` de var |
| Switch | `switch (n) { case 1: ...; break; }` | `default` desteklenir |
| Temizlik | `defer io.write("bitti\n");` | Fonksiyondan **çıkarken** çalışır |
| Hata | `try { ... } catch (e) { ... }` | `throw err.make("...")` |

## 3. İlk kanonik adresler

#### io
| Adres | İmza | Amaç | Eski ad |
|---|---|---|---|
| `io.write` | `(v)` | Değeri ham çıktı yazar (globallerdeki `Write` ile aynı) | `Write` |
#### conv
| Adres | İmza | Amaç | Eski ad |
|---|---|---|---|
| `conv.int` | `(v)` | Değeri tam sayıya çevirir; dönüşemiyorsa hata verir | `int` |
| `conv.len` | `(d)` | Dize veya dizinin uzunluğunu döndürür | `len` |
| `conv.str` | `(v)` | Değeri dizeye çevirir | `str` |
#### err
| Adres | İmza | Amaç | Eski ad |
|---|---|---|---|
| `err.make` | `(msg)` | `Error` örneği oluşturur (ad + message alanları) | `Error` |
| `err.range` | `(msg)` | `RangeError` örneği oluşturur | `RangeError` |
| `err.type` | `(msg)` | `TypeError` örneği oluşturur | `TypeError` |

Dikkat:

- `conv.str(dizi)` diziyi `"Array"` olarak gösterir; diziyi metin görmek istiyorsan `json.write(dizi)` (ders 05).
- `err.new` yazılmaz; `new` ayrılmış kelimedir. Doğrusu `err.make`.
- Eski `Write`, `str`, `len`, `Error` hâlâ çalışır; sadece yeni kodda kullanma.

## 4. Çalışan örnek

```apex3
<apex3>
fn derecelendir(puan) {
    defer io.write("[defer] derecelendir bitti\n");
    if (puan >= 90) { return "A"; }
    if (puan >= 50) { return "B"; }
    return "F";
}

let not = derecelendir(72);
io.write("Not: " + not + "\n");
io.write("Uzunluk: " + conv.str(conv.len("Apex3")) + "\n");

try {
    throw err.type("puan sayı değil");
} catch (e) {
    io.write("Hata: " + e.name + " -> " + e.message + "\n");
}
</apex3>
```

Beklenen çıktı:

```text
[defer] derecelendir bitti
Not: B
Uzunluk: 5
Hata: TypeError -> puan sayı değil
```

## 5. Alıştırma

`tekrarla(s, n)` adlı bir fonksiyon yaz. İçinde `defer` ile `"tamam\n"` basınca, metni `n` kez tekrarlayıp döndürsün. Sonuç `conv.len(...)` ile yazılsın.

<details>
<summary>Çözüm</summary>

```apex3
<apex3>
fn tekrarla(s, n) {
    defer io.write("tamam\n");
    return text.repeat(s, n);
}
let out = tekrarla("ab", 3);
io.write(out + " -> " + conv.str(conv.len(out)) + "\n");
</apex3>
```

`text.repeat` ders 03'te; şimdiden çalışır. Çıktı: `ababab -> 6` ve en üstte `tamam`.

</details>

## Sıradaki ders

[Diziler ve test](02-egitim-dizi.md) — `arr.*` ile veri işleme ve `test.*` ile iddia yazma.
