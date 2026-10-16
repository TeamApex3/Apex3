# Veritabanı — `db` namespace

Apex3, **herhangi bir SQL sunucusuna** bağlanabilen PDO benzeri, sürücü tabanlı
bir veritabanı katmanı sunar. Tek bir API ile:

| Sürüçü | Bağlantı | Ne için |
|--------|----------|---------|
| `sqlite` | gömülü (bağımlılık yok) | yerel/tek dosya, test, küçük siteler |
| `odbc` | Windows `odbc32.dll` | **herhangi bir** SQL sunucusu (MySQL, MSSQL, Postgres, Oracle, Access...) — sistemde ODBC sürücüsü kurulu olsun yeterli |
| `mysql` / `mariadb` | libmariadb (opsiyonel) | native MySQL/MariaDB; derleme sırasında bulunamazsa `APEX3_WITH_MARIADB` ile açılabilir |

Kurulum gerektirmez: ODBC sürücü yöneticisi Windows'un kendisinde, SQLite
gömülüdür. Hangi sürücülerin bu derlemede olduğunu `apex3 audit` yazar.

## 1. `config.xml` — adlandırılmış bağlantılar

```xml
<config>
  <database default="app">
    <!-- en kolay: gömülü SQLite -->
    <connection name="app" driver="sqlite" path="./data/app.db"/>

    <!-- MySQL/MariaDB, parola ortam değişkeninden -->
    <connection name="reports" driver="mysql"
                host="db.internal" port="3307" dbname="reports"
                user="reader" password-env="REPORTS_PW"
                charset="utf8mb4" connect-timeout="9"/>

    <!-- herhangi bir sunucu: tam ODBC bağlantı dizesi -->
    <connection name="warehouse" driver="odbc"
                dsn="Driver={MariaDB ODBC 3.1 Driver};Server=wh;Database=stock;Uid=ro;"/>

    <!-- driver yazılmazsa path'ten çıkarılır -->
    <connection name="legacy" path="./old.db"/>
  </database>
</config>
```

| Öznitelik | Açıklama |
|-----------|----------|
| `name` | `db.open("<name>")` ile çağrılan ad |
| `driver` | `sqlite` \| `mysql` \| `mariadb` \| `odbc` (yazılmazsa `path`'ten çıkarılır) |
| `path` | sqlite veritabanı dosyası (`:memory:` desteklenir) |
| `host`, `port`, `dbname`, `user` | MySQL/ODBC sunucu bilgileri (port yazılmazsa sürücünün varsayılanı) |
| `dsn` | ham ODBC bağlantı dizesi (anahtarlar aynen korunur) |
| `charset` | varsayılan `utf8mb4` |
| `connect-timeout` | saniye, varsayılan `5` |

### Sırları config.xml dışında tutun

| Yöntem | Ne yapar |
|--------|----------|
| `password-env="VAR"` | Şifreyi ortam değişkeninden okur (önerilen) |
| `password-file="yol"` | Dosyanın **ilk satırını** okur |
| `password="açık metin"` | Çalışır ama **`apex3 audit` uyarı verir** (`hasPasswordText`) |

Aynı üç seçenek `<session>` için de geçerlidir (`secret` / `secret-env` /
`secret-file`).

## 2. Kullanım (dil)

```apex3
<apex3>
    // Handle'a "db" demeyin — namespace adını gölgeler. "conn" gibi bir ad kullanın.
    let conn = db.open("app");                  // config.xml'deki connection
    // veya tek seferlik DSN:
    // let conn = db.open("sqlite:./data/blog.db");
    // let conn = db.open("mysql:host=127.0.0.1;dbname=app", "root", "pw");

    db.exec(conn, "CREATE TABLE IF NOT EXISTS post (" +
                  "id INTEGER PRIMARY KEY, title TEXT NOT NULL)");

    db.exec(conn, "INSERT INTO post (title) VALUES (?)", [request.query.title]);

    let rows = db.query(conn, "SELECT id, title FROM post ORDER BY id");
    // rows = [ [başlıklar], [satır], [satır], ... ]

    db.close(conn);
</apex3>
```

### API

| Çağrı | Dönüş | Açıklama |
|-------|-------|----------|
| `db.open([ad \| dsn [, kullanıcı [, şifre]]])` | handle (int) | `:` yoksa config'teki connection adı, varsa DSN. Başarısızsa **çalışma zamanı hatası** |
| `db.open()` | handle | `<database default=.../>` bağlantısı |
| `db.drivers()` | `[ad, ...]` | Bu derlemede mevcut sürücüler |
| `db.driver(h)` | `"sqlite"` vb. | Bağlantının sürücüsü |
| `db.version(h)` | metin | Sürücü/sunucu sürümü (SQLite: `"3.x.y"`) |
| `db.exec(h, sql [, params])` | — | Parametre **yoksa** `;` ile ayrılmış birden çok statement çalıştırılabilir |
| `db.query(h, sql [, params])` | dizi | `[başlık_dizisi, satır_dizisi, ...]` |
| `db.close(h)` | — | Handle kapanır; tekrar kullanım `invalid handle` hatası |
| `db.lastId(h)` | int | Son eklenen kimlik (ODBC'de taşınabilir değil → `0`) |
| `db.changes(h)` | int | Son statement'ın etkilediği satır sayısı |
| `db.begin(h)` / `db.commit(h)` / `db.rollback(h)` | — | İşlem yönetimi (sürücü işlemsizse hata) |

### Parametre bağlama (SQL enjeksiyonuna karşı)

`?` yer tutucuları **gerçek prepare edilmiş ifadelerle** bağlanır; kullanıcı
girdisi asla SQL metnine eklenmez:

```apex3
db.exec(conn, "INSERT INTO post (title) VALUES (?)", [request.query.title]);
```

Kurallar (iki motorda aynı, hatası birebir):

1. Parametreli SQL **tek statement** olmalıdır —
   `"SELECT 1; INSERT ..."` reddedilir (`SQL must be a single statement`),
   sona gizli bir INSERT sessizce düşmesin.
2. `?` sayısı **tam olarak** eşleşmelidir —
   `expects 2 parameter(s), got 1`. Eksik değer yanlışlıkla `NULL`
   bağlanmaz.
3. `params` bir **dizi** olmalıdır; `string`/`int` verilirse tip hatası.
4. Diziler nesne olarak bağlanamaz (`SELECT ?` + `[[1]]` → hata).

### Değer tipleri

| Apex3 | SQL |
|-------|-----|
| sayı (int) | tam sayı |
| sayı (float) | gerçek |
| metin | metin |
| `nil` | `NULL` |
| `true` / `false` | `1` / `0` |

## 3. DSN biçimi (tek argüman)

```text
sqlite:./data/app.db                         # dosya
sqlite:                                      # bellek içi (:memory:)
mysql:host=db.internal;port=3307;dbname=reports;charset=utf8mb4;connect_timeout=9
mariadb:host=...;dbname=...
odbc:Driver={MariaDB ODBC 3.1 Driver};Server=wh;Database=stock;
oledb:Provider=SQLOLEDB;Data Source=...
```

- `:` içermeyen tek argüman bir **bağlantı adıdır** (yukarıdaki
  `<connection name="app"/>`); tanım yoksa hata alınır —
  `connection 'app' is not defined in config.xml`.
- Anahtar adları büyük/küçük harf duyarsızdır; bilinmeyen anahtarlar
  sürücüye aynen aktarılır (`odbc:` dizesi olduğu gibi korunur).
- `driver` etiketi bilinmiyorsa hata: `unknown database driver 'x'
  (available: sqlite, odbc)`.

## 4. Sürücü notları

**sqlite** — gömülü; `sqlite.*` namespace'i de aynı implementasyonu kullanır,
handle'lar tek havuzda paylaşılır (`db.open` ile `sqlite.open` aynı diziden
numara alır). `lastId()` gerçek değer döner.

**odbc** — Windows ODBC sürücü yöneticisi (`odbc32.dll`) üzerinden çalışır.
`apex3 audit` bu derleme için mevcut sürücüleri listeler; DSN'deki
`Driver={...}` adı sistemde kurulu olmalıdır. Metin parametreleri
`SQL_C_CHAR` / `SQL_VARCHAR` ile bağlanır (UTF-8). `lastId()` **0** döner —
ODBC'de taşınabilir bir karşılığı yoktur; kimlik için
`OUTPUT IDENT_VALUE`/`SCOPE_IDENTITY()` gibi sürücüye özel çözüm gerekir.

**mysql** — libmariadb ile native bağlantı. Kütüphane yoksa derleme
**kırılmaz**: bağlantı denemesi `mysql driver is not available in this build
(build with APEX3_WITH_MARIADB, or use driver="odbc")` hatası verir ve
`apex3 audit` bunu **kritik** bulur.

## 5. Örnekler

- `examples/db-sqlite.apex3` — SQLite üzerinde liste + form ekleme
- `examples/db-config.apex3` — adlandırılmış bağlantı + transaction
