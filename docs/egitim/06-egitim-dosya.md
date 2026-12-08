# 06 - Files and Paths

**Goal:** yerel dosya sistemi üzerinde okuma/yazma, yol birleştirme ve yüklenen dosyaları işleme.

## 1. Okuma ve yazma

```apex3
fs.write("not.txt", "Merhaba");
io.write(fs.read("not.txt") + "\n");
fs.append("not.txt", "\nIkinci satir");
io.write(json.write(fs.readLines("not.txt")) + "\n");
```

`fs.write` üzerine yazar, `fs.append` sona ekler. `fs.readLines` satır dizisi döndürür.

## 2. Varlık, dizin, listeleme

`fs.has(p)` var mı, `fs.make(p)` dizin oluşturur, `fs.list(p)` girdileri verir, `fs.stat(p)` tür/boyut bilgisi verir, `fs.find(pat)` / `fs.glob(pat)` desenle eşleşen yolları bulur, `fs.remove(p)` siler, `fs.move(from,to)` ve `fs.copy(from,to)` taşı/kopyalar.

## 3. JSON dosyaları

`fs.readJson(p)` ve `fs.writeJson(p, v)` doğrudan `[anahtar,değer]` yapısıyla çalışır (ders 05).

#### fs
| Address | Signature | Purpose | Legacy name |
|---|---|---|---|
| `fs.append` | `(p, data)` | Veriyi dosyanın sonuna ekler | `fs.appendFile` |
| `fs.copy` | `(from, to)` | Dosyayı yeni yola kopyalar | — |
| `fs.find` | `(pat)` | Glob desenle eşleşen dosya yollarını döndürür | `fs.glob` |
| `fs.glob` | `(pat)` | Glob desenle eşleşen dosya yollarını döndürür | — |
| `fs.has` | `(p)` | Dosya veya dizin mevcut mu, bool döndürür | `fs.exists` |
| `fs.list` | `(p)` | Dizin içindeki girdileri döndürür | — |
| `fs.make` | `(p)` | Dizin oluşturur | `fs.mkdir` |
| `fs.move` | `(from, to)` | Dosyayı veya dizini yeni yola taşır | — |
| `fs.read` | `(p)` | Dosyanın tüm içeriğini metin olarak okur | `fs.readFile` |
| `fs.readJson` | `(p)` | JSON dosyasını [anahtar,değer] nesnesi olarak okur | — |
| `fs.readLines` | `(p)` | Dosyayı satır dizisi olarak okur | — |
| `fs.remove` | `(p)` | Dosyayı veya dizini siler | — |
| `fs.stat` | `(p)` | Dosya türü ve boyut gibi bilgileri döndürür | — |
| `fs.write` | `(p, data)` | Veriyi dosyaya yazar (üzerine yazar) | `fs.writeFile` |
| `fs.writeJson` | `(p, v)` | Değeri JSON olarak dosyaya yazar | — |
| `fs.writeLines` | `(p, lines)` | Satır dizisini dosyaya yazar | — |

## 4. Yollar

`path.join(a,b)` ayırıcıyı doğru koyar; `path.dir`, `path.base`, `path.ext`, `path.norm` parçaları ayıklar/normalleştirir.

#### path
| Address | Signature | Purpose | Legacy name |
|---|---|---|---|
| `path.base` | `(p)` | Yolun dosya adı bölümünü döndürür | `path.basename` |
| `path.dir` | `(p)` | Yolun dizin bölümünü döndürür | `path.dirname` |
| `path.ext` | `(p)` | Dosya uzantısını döndürür | — |
| `path.join` | `(a, b)` | İki yol bileşenini birleştirir | — |
| `path.norm` | `(p)` | Yolu standart biçime getirir | `path.normalize` |

## 5. Yüklenen dosyalar

Multipart form alanları için `upload.has(name)`, `upload.info(name)`, `upload.save(name, dir)` kullanılır. Sunucu tarafında `req.file(k)` veri parçasını, `req.files()` tüm dosya adlarını verir (ders 11).

#### upload
| Address | Signature | Purpose | Legacy name |
|---|---|---|---|
| `upload.has` | `(name)` | İsimli yüklenmiş dosya parçası var mı, bool döndürür | — |
| `upload.info` | `(name)` | Dosya adı, içerik türü ve boyut bilgisini döndürür | — |
| `upload.save` | `(name, dir)` | Yüklenen dosyayı güvenli yükleme dizinine kaydeder | — |

## 6. Çalışan example

```apex3
<apex3>
let dir = path.join(sys.tmp(), "apex3_egitim");
fs.make(dir);
let dosya = path.join(dir, "veri.json");
fs.writeJson(dosya, [["ad","Ada"],["yas",30]]);
io.write("var=" + conv.str(fs.has(dosya)) + "\n");
io.write(fs.read(dosya) + "\n");
io.write("uzanti=" + path.ext(dosya) + " ad=" + path.base(dosya) + "\n");
fs.remove(dosya);
</apex3>
```

## 7. Exercise

Geçici dizinde `gunluk.txt` oluştur; üç satır yaz (`fs.writeLines`), geri oku, satır sayısını `conv.len` ile yaz.

<details>
<summary>Solution</summary>

```apex3
<apex3>
let p = path.join(sys.tmp(), "apex3_gunluk.txt");
fs.writeLines(p, ["bir","iki","uc"]);
io.write("satir=" + conv.str(conv.len(fs.readLines(p))) + "\n");
fs.remove(p);
</apex3>
```

</details>

## Next lesson

[Time, scheduler, cache](07-egitim-zaman.md) — `clock.*`, `cron.*`, `cache.*`.
