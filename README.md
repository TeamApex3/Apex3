# Apex3

> **A**dvanced **P**rogramming **E**xtension for **X**ML/HTML

HTML içine gömülen, sunucu taraflı ve **canlı** çalışan bir programlama dili ve
runtime'ı. PHP'nin şablon modeline benzer, nesne tabanlı bir dile yönelir; paket
sistemi Node.js'i andırır; yapılandırma XML tabanlıdır.

```
<h1>Merhaba, Apex3!</h1>
<apex3>
    let user = new User("Ali");
    Write(user.greet());
</apex3>
```

`<apex3> ... </apex3>` ve `<apex3= ifade >` blokları **yalnızca sunucuda** çalışır;
ham kaynak istemciye asla gönderilmez.

## Durum

- **Faz 0 — İskelet:** ✅ şablon tarama, yapılandırma, hata raporlama
- **Faz 1 — Paket Yöneticisi:** ✅ `apex3 -i/-r/-u/-ls/search/info/pack`
- **Faz 2 — Lexer & Parser:** ✅ `apex3 parse` / `apex3 tokens` (AST üretimi)
- **Faz 3 — Interpreter:** ✅ `apex3 run` kodu çalıştırır, hataları raporlar
- **Faz 4 — Modüller:** ✅ `import`, `.apx3` parçaları, import-once
- **Faz 5 — HTTP Sunucusu:** ✅ `apex3 serve`, `request`/`response`, hot reload
- **Faz 6 — Bytecode VM:** ✅ Varsayılan motor bytecode VM + GC +
  stdlib; `--tree` ile ağaç yürütmeci (`<vm enabled>`)
- **Faz 7 — Canlı Hata Sayfası + Info():** ✅ İngilizce hata mesajları,
  tam ekran hata/bilgi sayfası, `Apex3.Info()` (iki motorda parite)
- **Faz 8–10 — Stdlib paritesi, try/catch, auto-escape:** ✅
- **Faz 11–12 — `sqlite` namespace + parametreli sorgular:** ✅
- **Faz 13 — `http.post/put/delete` + `http.request`:** ✅
- **Faz 14 — Güvenlik katmanı + sunucu sertliği:** ✅ red listesi (404),
  host allowlist, sertlik başlıkları, rate limit (429), gzip + ETag/304,
  erişim logu, `errors detail`, kimlik anahtarı, `apex3 audit`
- **Faz 15 — `db` namespace + imzalı session:** ✅ sqlite/odbc/mysql
  (PDO benzeri), HMAC-SHA256 imzalı cookie
- **Faz 16–17 — Tek dosyalık ikili + kendini kuran kurulum:** ✅
  `Apex3-Setup-<surum>-<arch>.exe` paketi kendi kendine açar; dokümanlar ve
  örnekler ikilinin içindedir (`apex3 help` / `apex3 examples`)
- **Faz 18 — Ortak sistem/soket katmanı + Linux (POSIX):** ✅ aynı çekirdek
  win32/win64/**POSIX** için derlenir; `platform`, `net` soyutlamaları,
  POSIX `Fs`/`Http`/`SelfExtract` dalları, C++ dizisiyle gömme, Linux
  paketi (`installer/build-linux.sh`)

**210 birim testi, 0 hata** (win32 + win64 + POSIX derlemelerinde); motor
paritesi (VM ≡ ağaç) dahil.

Ayrıntılar: [docs/roadmap.md](docs/roadmap.md), [docs/language.md](docs/language.md),
[docs/database.md](docs/database.md), [docs/packages.md](docs/packages.md).

## Gereksinimler

- Windows 10+ (win64 paketi için; win32 paketi eski Windows'larda da çalışır)
  veya Linux (POSIX) — kaynak aynıdır, yalnız derleyici `_WIN32` tanımlamıyor
- Derleme için MSYS2 (UCRT64 + i686 mingw-w64 toolchain) ve CMake 3.10+;
  POSIX derlemesi için MSYS2 `usr` ortamı (`pacman -S msys2-devel make cmake`)
  ya da gerçek Linux'ta gcc + make + cmake
- PowerShell önerilir (yalnızca Windows betikleri için)

## Derleme

Toolchain MSYS2 üzerinden; iki mimari için de:

```powershell
# win64 (varsayılan)
cmake -S . -B build64 -G Ninja -DCMAKE_BUILD_TYPE=Release `
  -DCMAKE_C_COMPILER=D:/PROJELER/tools/msys64/ucrt64/bin/gcc.exe `
  -DCMAKE_CXX_COMPILER=D:/PROJELER/tools/msys64/ucrt64/bin/g++.exe `
  -DCMAKE_MAKE_PROGRAM=D:/PROJELER/tools/msys64/ucrt64/bin/ninja.exe
cmake --build build64

# win32
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release `
  -DCMAKE_C_COMPILER=D:/PROJELER/tools/msys64/mingw32/bin/gcc.exe `
  -DCMAKE_CXX_COMPILER=D:/PROJELER/tools/msys64/mingw32/bin/g++.exe `
  -DCMAKE_MAKE_PROGRAM=D:/PROJELER/tools/msys64/ucrt64/bin/ninja.exe
cmake --build build
```

Gerekli MSYS2 paketleri: `mingw-w64-ucrt-x86_64-{gcc,cmake,ninja}`,
`mingw-w64-i686-gcc`.

> **İki MSYS2 ortamı birlikteyken** win32 derlemesi için
> `mingw32\bin`'in `ucrt64\bin`'den **önce** PATH'te olması gerekir: aksi
> halde 32-bit `cc1plus.exe`, 64-bit `libstdc++-6.dll`'i yükler ve hiçbir
> hata mesajı olmadan `1` ile çıkar (`STATUS_INVALID_IMAGE_FORMAT`,
> `0xC000007B`).
>
> ```powershell
> $env:PATH = "D:\PROJELER\tools\msys64\mingw32\bin;" + $env:PATH
> cmake --build build
> ```

MinGW derlemelerinde `APEX3_STATIC_EXE` (varsayılan **açık**) `libgcc`,
`libstdc++` ve `libwinpthread`'i bağlayıcıda statik gömer: çıktı **tek
`apex3.exe`** dosyasıdır, yanında DLL taşımaz, PATH'te eski/uyumsuz bir
`libstdc++-6.dll` bulunsa bile gölgeden etkilenmez. Dosyanın içe aktardığı
tek DLL'ler Windows'un kendisininkilerdir (`KERNEL32`, `WS2_32`, `WININET`,
`ODBC32`, UCRT/msvcrt) — bunlar her makinede vardır. `APEX3_STATIC_EXE=OFF`
verilirse eski davranışına dönülür ve CMake runtime DLL'lerini çıktı dizinine
kopyalar.

### Linux / POSIX derlemesi

Hedef platform derleyicinin `_WIN32` tanımlayıp tanımlamadığına göre
belirlenir; CMake tarafında ek bir seçenek gerekmez:

```sh
cmake -S . -B build-linux -DCMAKE_BUILD_TYPE=Release
cmake --build build-linux -j"$(nproc)"
./build-linux/bin/apex3_tests        # 210 test, 0 hata
./build-linux/bin/apex3 help
```

- `unixODBC` kurulu değilse ODBC sürücüsü kapanır (`APEX3_NO_ODBC`); sqlite
  ve mysql (MariaDB connector varsa) etkilenmez.
- Paketleme: `sh installer/build-linux.sh -BuildDir build-linux`
  → `dist/apex3-<surum>-linux-x64.tar.gz` (arch'leri `uname -m`'ye göre
  `-Arch linux-aarch64` gibi verilebilir).
- Windows tarafında olduğu gibi dokümanlar ve örnekler ikilinin içindedir
  (POSIX'te C++ dizisi olarak gömülür, `.rc` değil).

## Kullanım

```powershell
build\bin\apex3.exe version
build\bin\apex3.exe lint examples\hello.apex3
build\bin\apex3.exe parse examples\hello.apex3   # AST dump
build\bin\apex3.exe tokens examples\hello.apex3  # token stream
build\bin\apex3.exe run  examples\hello.apex3    # bytecode VM ile
build\bin\apex3.exe run  examples\hello.apex3 --tree  # ağaç yürütmeci ile
build\bin\apex3.exe serve 8080                  # canlı HTTP sunucusu
build\bin\apex3.exe help                       # gömülü doküman listesi
build\bin\apex3.exe help language              # gömülü dil şartnamesi
build\bin\apex3.exe help database              # gömülü veritabanı rehberi
build\bin\apex3.exe examples hello             # gömülü örnek sayfayı basar
```

`docs/` ve `examples/` klasörleri derlemede dosyanın **kendisine gömülür**
(Win32 RCDATA kaynağı). Kullanıcının eline yalnız `apex3.exe` geçmiş olsa
bile `apex3 help` dokümantasyona, `apex3 examples` örnek sayfalara erişir;
`apex3 help header` herkese açlık `include/apex3/apex3.h` dosyasını basar.

Canlı çalışma zamanı bilgisi (`serve` sırasında veya `run` ile):

```apex3
<!-- tek anahtar: düz veri -->
<apex3= Apex3.Info("version") >

<!-- argümansız: tam ekran "Apex3 Runtime Info" sayfası -->
<apex3> Write(Apex3.Info()); </apex3>
```

Hatalar tam ekran bir sayfada gösterilir (kaynak satır + imleç + Reload);
`report` modunda 2sn'de bir otomatik yenilenir.

```powershell
build\bin\apex3.exe -i .\demo.apackage     # yerel kur
build\bin\apex3.exe -i demo                # kayit defterinden kur
build\bin\apex3.exe -ls                    # kurulu paketler
build\bin\apex3.exe -r demo                # kaldir
build\bin\apex3.exe pack proje.apackage    # paketle
```

Paket düzeni ve format: [docs/packages.md](docs/packages.md).

### Veritabanı + oturum

```powershell
build\bin\apex3.exe audit      # güvenlik denetimi (0 temiz / 1 uyarı / 2 kritik)
```

```apex3
<apex3>
    let conn = db.open();                                  // config.xml bağlantısı
    // let conn = db.open("mysql:host=127.0.0.1;dbname=app", "root", "pw");
    db.exec(conn, "INSERT INTO post (title) VALUES (?)", [request.query.title]);
    let rows = db.query(conn, "SELECT id, title FROM post");
    setSession("lastView", str(now()));                    // imzalı oturum
</apex3>
```

Ayrıntılar: [docs/database.md](docs/database.md) (sqlite/odbc/mysql DSN'leri,
sır yönetimi), [docs/language.md](docs/language.md) §9.1 (imzalı cookie).

### Güvenlik (varsayılan açık)

- `config.xml`, `.env*`, `*.sql`, `*.db`, `*.log`, `*.key`, `.git` ve
  yedekler **asla** servis edilmez (404); yolda `..` varsa 403
- `Host:` başlığı allowlist'i (DNS-rebinding); `X-Content-Type-Options`,
  `X-Frame-Options`, `Referrer-Policy` her yanıta eklenir
- IP başına 300 istek/60sn → `429 + Retry-After`
- gzip + `ETag`/`304` (kişiselleştirilmiş yanıt cache'lenmez)
- `<server identity="off"/>` ile `Server`/`X-Powered-By`/konsol betiği
  tamamen kapatılır (varsayılan: açık — sunucu kendini tanıtır)
- `<errors detail="local"/>` ile kaynak detayı yalnızca loopback'e
- `<session secret-env="APEX3_SESSION_SECRET"/>` → HMAC-SHA256 imzalı cookie
- `<log file="access.log"/>` → erişim logu (log dosyası kendisi red listesinde)

## Kurulum

Kurulum paketi üretmek için (Release ikili + belgeler):

```powershell
cmake --build build --target apex3      # win32
cmake --build build64                   # win64 (varsa)
powershell -ExecutionPolicy Bypass -File installer\build-installer.ps1
# tek mimari: -Arch win32  veya  -Arch win64
```

Çıktılar `dist/` altına düşer:

- `Apex3-Setup-<surum>-<arch>.exe` — **tek dosyalık kurulum**: çift tıklayınca
  kendini kurar (`%LOCALAPPDATA%\Programs\Apex3`, isteğe bağlı PATH girişi).
  İstenirse `Apex3-Setup-*.exe --install-dir D:\Apex3 --scope machine
  --no-path --quiet` gibi seçeneklerle de çağrılabilir, ya da
  `--extract-to <klasör>` ile yalnızca dosyaları açar.
- `Apex3-<surum>-win32.zip` / `Apex3-<surum>-win64.zip` — taşınabilir arsiv;
  çıkarıp `install.ps1` çalıştırın
- Inno Setup 6 kurulu ise ek olarak `Apex3-Setup-<surum>-<arch>-InnoSetup.exe`
  (GUI) da üretilir

Kurulum dosyası, exe'nin sonuna eklenen bir ZIP ve 16 baytlık kuyruktan
ibarettir (`[exe][zip][imza + boyut]`); kendi kendini açar: exe çalışırken
ZIP tüm paketi (`bin` dahil) olarak yanına yayılır. Yani indirilen **tek
dosya** kurulmaya yeter — ister çift tıklansın, ister 7-Zip ile elle açılıp
`Install.cmd` çalıştırılsın. ZIP hâlâ alternatif olarak paketin içindedir.

Kurulum Başlat menüsüne `Apex3` (komut satırı), `Apex3 Docs` ve
`Uninstall Apex3` kısayollarını ekler; üçü de projenin logosunu
(`Apex3_logo.ico`) kullanır. Logo ayrıca EXE'ye gömülüdür: Explorer, konsol
penceresi ve kendini açan kurulum dosyası aynı simgeyi gösterir.

Arşivdeki `bin\` klasöründe **yalnız `apex3.exe`** vardır; her şey dosyanın
içindedir: SQLite, gzip, imzalı session, rate limit, denetim. Veritabanına
ODBC üzerinden bağlanmak da ek dosya gerektirmez (Windows'un `ODBC32.dll`'si
sistemin parçasıdır), yani MySQL/PostgreSQL/SQL Server'a native sürücüsüz
ulaşılır. MySQL/MariaDB native sürücüsü istenirse opsiyonel olarak
`libmariadb` ile derlenir ve o durumda yanında `libmariadb.dll` taşır
(`apex3 audit` bu eksikliği kritik olarak raporlar).

Kullanıcıya yaygın yol (ZIP):

```powershell
Expand-Archive Apex3-0.1.0-win32.zip -DestinationPath .
powershell -ExecutionPolicy Bypass -File Apex3-0.1.0-win32\install.ps1
# opsiyonel: -InstallDir "D:\Apex3"  -Scope Machine  -NoPath  -Quiet
apex3 version    # yeni terminal penceresinde
```

Kaldırma:

```powershell
powershell -ExecutionPolicy Bypass -File "$env:LOCALAPPDATA\Programs\Apex3\uninstall.ps1"
```

Kurulum; dosyaları hedef dize kopyalar, `bin`'i PATH'e ekler (User veya
Machine), Başlat menüsü kısayolları ve kayıt defteri kaldırma kaydı oluşturur.

### Linux paketi

```sh
tar -xzf apex3-0.1.0-linux-x64.tar.gz
sh apex3-0.1.0-linux-x64/install.sh            # --install-dir /opt/apex3 --scope machine vb.
apex3 version      # yeni oturumda (PATH ~/.profile'a yazılır)
```

Kaldırma: `sh ~/.local/opt/apex3/uninstall.sh` (kullanıcı kapsamı) veya
`sudo sh /opt/apex3/uninstall.sh` (machine kapsamı). `install.sh`/`uninstall.sh`
`-InstallDir`, `-Scope user|machine`, `-NoPath` ve `-Quiet` bayraklarını
`install.ps1` ile aynı adlarla kabul eder.

## Testler

```powershell
cmake --build build
build\bin\apex3_tests.exe
ctest --test-dir build --output-on-failure
```

POSIX tarafında aynı test ikili çalışır:

```sh
cmake --build build-linux && ./build-linux/bin/apex3_tests
```

## Proje Yapısı

```
src/common/     Kaynak, diagnostik, XML, Fs, Sha256, Hmac, Db, Http, Platform
src/net/        Ortak soket katmanı (WinSock <-> BSD): dinle/kabul et/bağlan
src/config/     config.xml yapılandırması
src/template/   HTML <-> <apex3> şablon tarayıcı
src/lexer/      Kod tokenizer (Token, Lexer)
src/ast/        Soyut sözdizimi ağacı düğümleri
src/parser/     Özyinelemeli iniş parser + şablon->program
src/interp/     Tree-walking interpreter + Renderer + Session (canlı runtime)
src/vm/         Bytecode derleyici, yığın VM, GC, stdlib (varsayılan motor)
src/server/     HTTP sunucusu (net katmanı üzerinde), router, Security
src/packages/   Paket yöneticisi (manifest, registry, lock, arşiv, manager)
src/runtime/    Public C ABI (include/apex3/apex3.h)
third_party/miniz/   Gömülü ZIP
tests/unit/     Birim testleri
docs/           Yol haritası, dil, veritabanı, paketler
examples/       Örnek .apex3 dosyaları
```
