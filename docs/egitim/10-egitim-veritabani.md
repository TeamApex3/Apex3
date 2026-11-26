# 10 — Veritabanı

**Amaç:** bağlantı açmak, parametreli SQL çalıştırmak, işlem/savepoint kullanmak.

## 1. Bağlantı

`db.open(dsn[, user[, password]])` tamsayılı tanıtıcı döndürür. DSN önekleri `sqlite:`, `mysql:`, `postgres:`, `sqlsrv:`, `oracle:`, `odbc:` olabilir; SQLite gömülüdür, diğer sürücüler makinede aranır.

`db.drivers()` kullanılabilir sürücüleri listeler, `db.version(h)` sürüm bilgisi verir, `db.close(h)` kapatır.

## 2. Sorgu ve parametreler

- `db.exec(h, sql[, params])` → satır döndürmez (INSERT/UPDATE/DELETE)
- `db.query(h, sql[, params])` → **ilk satır başlık**, sonrakiler veri
- `db.first(h, sql[, params])` → ilk satır veya `nil`
- `db.scalar(h, sql[, params])` → ilk hücre
- `db.changes(h)`, `db.lastId(h)`

Parametreleri daima `?` yer tutucusuyla ver; metin birleştirmeyle SQL yazma.

```apex3
let h = db.open("sqlite::memory:");
db.exec(h, "CREATE TABLE kisi (id INTEGER PRIMARY KEY, ad TEXT)");
db.exec(h, "INSERT INTO kisi (ad) VALUES (?)", ["Ada"]);
io.write(db.scalar(h, "SELECT ad FROM kisi WHERE id = ?", [1]) + "\n");
```

## 3. İşlem ve savepoint

`db.transaction(h, fn)` fonksiyonu BEGIN/COMMIT içinde çalıştırır, hata olursa ROLLBACK yapar.

`db.savepoint(h, ad)` / `db.rollbackTo(h, ad)` / `db.release(h, ad)` iç içe geri alma sağlar.

#### db
| Adres | İmza | Amaç | Eski ad |
|---|---|---|---|
| `db.changes` | `(h)` | Bağlantıda son sorgunun değiştirdiği satır sayısını verir | — |
| `db.close` | `(h)` | Veritabanı bağlantısını kapatır | — |
| `db.driver` | `(h)` | Bağlantıda kullanılan sürücünün adını döndürür | — |
| `db.drivers` | `()` | Makinede kullanılabilir veritabanı sürücülerini listeler | — |
| `db.exec` | `(h, sql[, params])` | Parametreli SQL deyimini çalıştırır, satır döndürmez | — |
| `db.first` | `(h, sql[, params[, options]])` | Sorgunun ilk sonuç satırını veya nil döndürür | — |
| `db.lastId` | `(h)` | Son eklemenin oluşturduğu satır kimliğini verir | — |
| `db.open` | `([dsn[, user[, password]]])` | DSN veya yapılandırılmış bağlantı adıyla bağlantı açıp tamsayı tanıtıcı döndürür | — |
| `db.poolStats` | `()` | Bağlantı havuzunun boşta/açık/yeniden kullanılan istatistiklerini verir | — |
| `db.query` | `(h, sql[, params[, options]])` | Sorguyu çalıştırıp ilk satır başlık olmak üzere satır dizisi döndürür | — |
| `db.release` | `(h, name)` | Adlandırılmış savepoint'i serbest bırakır | — |
| `db.rollbackTo` | `(h, name)` | Veritabanını adlandırılmış savepoint'e geri alır | — |
| `db.savepoint` | `(h, name)` | İç içe işlemler için adlandırılmış savepoint oluşturur | — |
| `db.scalar` | `(h, sql[, params[, options]])` | İlk sonuç satırının ilk hücresini veya nil döndürür | — |
| `db.transaction` | `(h, fn)` | BEGIN/COMMIT çevresinde işlevi çalıştırır, hatada otomatik ROLLBACK yapar | — |
| `db.version` | `(h)` | Bağlantının sürücü/veritabanı sürüm bilgisini döndürür | — |

## 4. SQLite kısayolu (`sql.*`)

`sql.open(p)`, `sql.query`, `sql.exec`, `sql.changes`, `sql.lastId`, `sql.version`, `sql.close` yalnızca gömülü SQLite için kısa biçimdir.

#### sql
| Adres | İmza | Amaç | Eski ad |
|---|---|---|---|
| `sql.changes` | `(h)` | SQLite bağlantısında son sorgunun değiştirdiği satır sayısı | `sqlite.changes` |
| `sql.close` | `(h)` | SQLite bağlantısını kapatır | `sqlite.close` |
| `sql.exec` | `(h, sql[, params])` | SQLite üzerinde parametreli deyim çalıştırır | `sqlite.exec` |
| `sql.lastId` | `(h)` | Son eklenen SQLite satırının kimliğini verir | `sqlite.lastId` |
| `sql.open` | `(p)` | SQLite veritabanı dosyasını açıp tanıtıcı döndürür | `sqlite.open` |
| `sql.query` | `(h, sql[, params])` | SQLite sorgusundan satır dizisi döndürür | `sqlite.query` |
| `sql.version` | `()` | Kullanılan SQLite sürümünü döndürür | `sqlite.version` |

## 5. Çalışan örnek

```apex3
<apex3>
let h = sql.open(":memory:");
sql.exec(h, "CREATE TABLE t (id INTEGER PRIMARY KEY, ad TEXT)");
sql.exec(h, "INSERT INTO t (ad) VALUES (?)", ["Ada"]);
sql.exec(h, "INSERT INTO t (ad) VALUES (?)", ["Veli"]);

let satirlar = sql.query(h, "SELECT id, ad FROM t ORDER BY id");
io.write("baslik=" + json.write(satirlar[0]) + "\n");
io.write("ilk=" + json.write(satirlar[1]) + "\n");
io.write("degisen=" + conv.str(sql.changes(h)) + " sonid=" + conv.str(sql.lastId(h)) + "\n");
sql.close(h);
</apex3>
```

## 6. Alıştırma

`db.transaction` içinde iki satır ekle; ikinci eklemeden sonra `db.rollbackTo` ile o satırı geri al, ilki kalsın. `db.scalar` ile kayıt sayısını yaz (beklenen `1`).

<details>
<summary>Çözüm</summary>

```apex3
<apex3>
fn is(h) {
    db.exec(h, "INSERT INTO t (ad) VALUES ('bir')");
    db.savepoint(h, "sp");
    db.exec(h, "INSERT INTO t (ad) VALUES ('iki')");
    db.rollbackTo(h, "sp");
}
let h = db.open("sqlite::memory:");
db.exec(h, "CREATE TABLE t (ad TEXT)");
db.transaction(h, is);
io.write(db.scalar(h, "SELECT COUNT(*) FROM t") + "\n");
db.close(h);
</apex3>
```

</details>

## Sıradaki ders

[Web: istek, yanıt, rota, oturum](11-egitim-web.md) — `req.*`, `res.*`, `route.*`, `sessions.*`.
