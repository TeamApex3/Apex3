# 11 - Live System: WebSocket, Log, Rate Limit

**Goal:** gerçek zamanlı mesajlaşma, tanılama çıktısı ve istek hızını sınırlama.

## 1. WebSocket (`ws.*`)

`ws.clients()` bağlı istemci tutamaçları döndürür; `ws.send(h, text)` tek kişiye, `ws.broadcast(text)` herkese yazar (dönen sayı teslim edilen kişi).

`ws.room(name)`, `ws.join(h, name)`, `ws.leave(h, name)` oda bazlı gruplama sağlar.

```apex3
fn onMesaj(h, metin) {
    ws.send(h, "echo: " + metin);
    ws.broadcast(metin);
}
ws.on("message", onMesaj);
```

`ws.on(event, fn)` olay kaydeder, `ws.emit(event, h, text)` tetikler, `ws.off(event)` temizler. Canlı sunucuda kök dizindeki `ws.apex3` dosyası her metin çerçevesi için çalıştırılır.

#### ws
| Address | Signature | Purpose | Legacy name |
|---|---|---|---|
| `ws.broadcast` | `(text)` | Metni tüm istemcilere yayınlar, ulaşılan sayıyı döndürür | — |
| `ws.clients` | `()` | Bağlı WebSocket istemcilerinin tanıtıcı dizisini döndürür | — |
| `ws.emit` | `(event, h, text)` | Kayıtlı `message` geri çağrılarını sırayla çağırır, çağrılan sayıyı döndürür | — |
| `ws.join` | `(h, room)` | İstemciyi odaya katılır, bool döndürür | — |
| `ws.leave` | `(h, room)` | İstemciyi odadan çıkarır, bool döndürür | — |
| `ws.off` | `(event)` | `message` geri çağrılarını temizler; kayıt varsa true döndürür | — |
| `ws.on` | `(event, fn)` | `message` olayı için `(h, text)` imzalı geri çağrı kaydeder, nil döndürür | — |
| `ws.room` | `(name)` | Adlandırılmış odadaki istemci tanıtıcılarını döndürür | — |
| `ws.send` | `(h, text)` | Belirtilen istemciye metin gönderir, bool döndürür | — |

## 2. Log (`log.*`)

`log.print/info/warn/error/debug/table/clear/audit` çıktı araçları; `log.time(label)` / `log.timeEnd(label)` süre ölçer.

`console.*` eski yazım biçimidir, çalışır ama yeni kod `log.*` kullanır.

#### log
| Address | Signature | Purpose | Legacy name |
|---|---|---|---|
| `log.audit` | `(msg)` | Denetim kaydı olarak [AUDIT] satırı yazdırır, true döndürür | — |
| `log.clear` | `()` | Terminal ekranını temizleme dizisini yazdırır | `console.clear` |
| `log.debug` | `(v[, ...])` | Hata ayıklama amaclı değerleri yazdırır | `console.debug` |
| `log.error` | `(v[, ...])` | Hata mesajı olarak değerleri yazdırır | `console.error` |
| `log.info` | `(v[, ...])` | Bilgi mesajı olarak değerleri yazdırır | `console.info` |
| `log.print` | `(v[, ...])` | Verilen değerleri boşluklarla ayırıp yazdırır | `console.log` |
| `log.table` | `(a)` | Dizi öğelerini satır satır tablo biçiminde yazdırır | `console.table` |
| `log.time` | `(label)` | Verilen etiketle süre ölçümünü başlatır | — |
| `log.timeEnd` | `(label)` | Ölçümü bitirip geçen milisaniyeyi döndürür; bilinmeyen etikette -1 | — |
| `log.warn` | `(v[, ...])` | Uyarı mesajı olarak değerleri yazdırır | `console.warn` |

## 3. Hız sınırı (`rate.*`)

`rate.limit(k, limit, window)` → izin verildiyses `true`; sayaç `rate.count(k, window)`, `rate.peek(k, window)` okur, `rate.clear(k)` sıfırlar. Süre saniyedir.

```apex3
if (!rate.limit(req.ip(), 5, 60)) {
    res.status(429);
    io.write("Cok fazla istek");
}
```

#### rate
| Address | Signature | Purpose | Legacy name |
|---|---|---|---|
| `rate.clear` | `(k)` | Anahtarın sayaç kaydını siler, bool döndürür | — |
| `rate.count` | `(k, window)` | Anahtarın pencere içindeki istek sayısını döndürür | — |
| `rate.limit` | `(k, limit, window)` | Sabit pencere sınırına izin verip vermediğini bool olarak döndürür | — |
| `rate.peek` | `(k, window)` | Sayacı artırmadan geçerli istek sayısını döndürür | — |

## 4. Çalışan example

```apex3
<apex3>
log.info("sunucu hazir");
log.time("is");
if (rate.limit("demo", 3, 60)) {
    io.write("izin var\n");
} else {
    io.write("sinir asildi\n");
}
log.timeEnd("is");
log.audit("demo istegi");
</apex3>
```

## 5. Exercise

Bir `fn yayinla(h, t)` fonksiyonu yaz; mesajı önce odanın (`ws.room("genel")`) tüm üyelerine gönderen bir `ws.emit` çağrısı kur. (İpucu: `ws.on("message", yayinla)` ve `ws.broadcast`.)

<details>
<summary>Solution</summary>

```apex3
<apex3>
fn yayinla(h, t) {
    io.write("mesaj: " + t + "\n");
    ws.broadcast(t);
}
ws.on("message", yayinla);
ws.emit("message", ws.clients()[0], "merhaba");
</apex3>
```

</details>

## Next lesson

[System and helpers](12-egitim-sistem.md) - `sys.*`, `app.*`, `vm.*`, `mail.*`, `i18n.*`, `tpl.*`.
