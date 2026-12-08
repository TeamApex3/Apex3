# 09 - Security and Validation

**Goal:** özet/imza üretmek, kullanıcı girdisini doğrulamak, CSRF koruması kurmak.

## 1. Özet ve imza

- `crypto.sha256(s)` → metnin özeti
- `crypto.hmac(key, msg)` / `crypto.sign(key,msg)` → HMAC-SHA256
- `crypto.check(key,msg,sig)` → sabit zamanlı doğrulama
- `crypto.eq(a,b)` → sabit zamanlı karşılaştırma
- `crypto.random(n)` → rastgele bayt, `crypto.uuid()` → UUID
- `crypto.hash(pw)` / `crypto.verify(pw, hash)` → PBKDF2 ile parola saklama

Parolaları asla düz metin saklama; `crypto.hash` çıktısını kullan.

#### crypto
| Address | Signature | Purpose | Legacy name |
|---|---|---|---|
| `crypto.check` | `(key, msg, sig)` | HMAC imzasını sabit zamanlı olarak doğrular | — |
| `crypto.eq` | `(a, b)` | İki değeri sabit zamanlı karşılaştırır | `crypto.constantTimeEquals` |
| `crypto.hash` | `(pw)` | Parolayı PBKDF2-HMAC-SHA256 ile saklanabilir biçimde öğeler | `crypto.passwordHash` |
| `crypto.hmac` | `(key, msg)` | ANAHTAR ve ileti için HMAC-SHA256 özeti üretir | `crypto.hmacSha256` |
| `crypto.random` | `(n)` | n adet rastgele bayt üretir | `crypto.randomBytes` |
| `crypto.sha256` | `(s)` | Metnin SHA-256 özetini döndürür | — |
| `crypto.sign` | `(key, msg)` | Küçük harfli onaltılık HMAC-SHA256 imzası üretir | — |
| `crypto.uuid` | `()` | Rastgele bir UUID dizesi üretir | — |
| `crypto.verify` | `(pw, hash)` | Parolayı saklanmış PBKDF2 özetine karşı doğrular | `crypto.passwordVerify` |

## 2. Doğrulama kuralları

`check.*` fonksiyonları bool döndürür: `required`, `email`, `url`, `int`, `min`, `max`, `range`, `oneOf`, `regex`.

`check.collect(metin, kurallar)` kural **adlarını** (dizeler) alıp sonuçları dizi verir; `check.all(sonuclar)` / `check.any(sonuclar)` bunları birleştirir.

```apex3
let sonuclar = check.collect("a@b.com", ["required", "email"]);
io.write(conv.str(check.all(sonuclar)) + "\n");
```

#### check
| Address | Signature | Purpose | Legacy name |
|---|---|---|---|
| `check.all` | `(rules)` | Doğrulama sonuçlarının tamamı doğruysa true döndürür | `validation.all` |
| `check.any` | `(rules)` | Doğrulama sonuçlarından en az biri doğruysa true döndürür | `validation.any` |
| `check.collect` | `(v, rules)` | Metni kural listesiyle sınayıp her kuralın sonucunu dizi olarak verir | `validation.collect` |
| `check.email` | `(v)` | Değer geçerli bir e-posta adresi mi, bool döndürür | `validation.email` |
| `check.int` | `(v)` | Değer tam sayı mı, bool döndürür | `validation.int` |
| `check.max` | `(v, n)` | Değer n'den küçük veya eşit mi, bool döndürür | `validation.max` |
| `check.min` | `(v, n)` | Değer n'den büyük veya eşit mi, bool döndürür | `validation.min` |
| `check.oneOf` | `(v, options)` | Değer seçenekler dizisinde var mı, bool döndürür | `validation.oneOf` |
| `check.range` | `(v, lo, hi)` | Değer lo ile hi arasında mı, bool döndürür | `validation.range` |
| `check.regex` | `(v, pattern)` | Metin düzenli ifade desenle eşleşiyor mu, bool döndürür | `validation.regex` |
| `check.required` | `(v)` | Değer boş veya yanlış değil mi, bool döndürür | `validation.required` |
| `check.url` | `(v)` | Değer geçerli bir URL mi, bool döndürür | `validation.url` |

## 3. CSRF

`csrf.token()` oturuma ait token'ı verir/oluşturur; `csrf.verify(t)` sabit zamanlı karşılaştırır; `csrf.field()` hazır gizli form input'u üretir.

Formda token'ı gönder, POST sırasında doğrula:

```apex3
if (req.method() == "POST") {
    if (!csrf.verify(req.form("csrf"))) {
        res.status(403);
        io.write("CSRF hatasi");
    }
} else {
    io.write("<form method='post'>" + csrf.field() + "</form>");
}
```

#### csrf
| Address | Signature | Purpose | Legacy name |
|---|---|---|---|
| `csrf.field` | `()` | CSRF token'ı için gizli form input HTML'i üretir | `security.csrfField` |
| `csrf.token` | `()` | Oturuma ait CSRF token'ını döndürür veya oluşturur | `security.csrfToken` |
| `csrf.verify` | `(token)` | Verilen CSRF token'ını oturumunkiyle sabit zamanlı karşılaştırır | `security.csrfVerify` |

## 4. Çalışan example

```apex3
<apex3>
io.write(crypto.sha256("abc") + "\n");
let imza = crypto.sign("anahtar", "mesaj");
io.write("imza=" + imza + " dogru=" + conv.str(crypto.check("anahtar","mesaj",imza)) + "\n");
let h = crypto.hash("sifre123");
io.write("parola=" + conv.str(crypto.verify("sifre123", h)) + "\n");
io.write("email=" + conv.str(check.email("ada@ornek.com")) + "\n");
</apex3>
```

## 5. Exercise

Bir e-posta ve bir yaş değerini `check.collect` ile sına; ikisi de geçerliyse `"ok"` yaz. (İpucu: `check.all(check.collect(...))`.)

<details>
<summary>Solution</summary>

```apex3
<apex3>
let sonuclar = check.collect("ada@ornek.com", ["required", "email"]);
let yas = check.range(30, 18, 65);
io.write(conv.str(check.all(sonuclar) && yas ? "ok" : "hata") + "\n");
</apex3>
```

Kurallar dize olarak verilir: `"required"`, `"email"`, `"url"`, `"int"`, `"min"`, `"max"`, `"range"`, `"oneOf"`, `"regex"`.

</details>

## Next lesson

[Veritabanı](10-egitim-veritabani.md) — `db.*`, `sql.*`.
