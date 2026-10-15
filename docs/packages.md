# Apex3 Paket Yöneticisi

Node.js ruhunda, XML tabanlı bir paket sistemi. Paketler `.apackage` (ZIP) olarak
dağıtılır; proje bağımlılıkları `config.xml` içinde bildirilir.

## Kavramlar

| Kavram            | Karşılık                                            |
|-------------------|-----------------------------------------------------|
| `.apackage`       | ZIP arşivi (manifest + kaynak)                      |
| `apex3-package.xml`| Paket manifesti (Node'daki `package.json`)          |
| `config.xml`      | Proje yapılandırması + bağımlılıklar (`.htaccess`)  |
| `apex3_packages/`  | Kurulu paketler (Node'daki `node_modules`)          |
| `apex3.lock`       | Çözülen sürümler + kaynak + sha256                  |
| `index.xml`       | Statik kayıt defteri (herhangi bir URL'de)          |

## Komutlar

```
apex3 -i [@scope/ad | ad | url | dosya]   # kur (argumansiz: config.xml'den)
apex3 -r <ad>                              # kaldir
apex3 -u [ad]                              # guncelle (bos: hepsi)
apex3 -ls                                  # kurulu paketleri listele
apex3 search <terim>                       # kayit defterinde ara
apex3 info <ad>                            # paket detaylari
apex3 pack [cikti.apackage]                # projeyi paketle
apex3 -g ...                               # global islem (yedek: -g bayragi)
```

## Kurulum kaynak sırası

1. **Yerel dosya** — `apex3 -i .\demo.apackage`
2. **URL** — `apex3 -i https://ornek.com/demo-1.0.0.apackage`
3. **Kayıt defteri** — `apex3 -i demo` (veya `@Apex3/http-router`)
4. Zaten kuruluysa atlanır.

Kurulumda **kod çalıştırılmaz** (post-install script yoktur).

## `config.xml`

```xml
<?xml version="1.0" encoding="UTF-8"?>
<config>
  <server host="127.0.0.1" port="8080" root="."/>
  <errors mode="report" overlay="true"/>

  <dependencies>
    <package name="@Apex3/http-router" version="1.2.0"/>
    <package name="json" version="latest"/>
  </dependencies>

  <packages>
    <registry url="https://ornek.com/apex3/index.xml"/>
    <install-dir>apex3_packages</install-dir>
    <!-- <cache-dir>%USERPROFILE%/.apex3/cache</cache-dir> -->
  </packages>
</config>
```

- `apex3 -i` (argümansız) → `<dependencies>` içindekileri kurar.
- `apex3 -i demo` → kurar ve `config.xml` `<dependencies>` bölümüne ekler.

## `apex3-package.xml` (paket manifesti)

```xml
<package name="@Apex3/http-router" version="1.2.0">
  <description>Basit HTTP yonlendirici</description>
  <author>apex3 team</author>
  <license>MIT</license>
  <dependencies>
    <dep name="json" version=">=1.0.0"/>
  </dependencies>
</package>
```

## `index.xml` (kayıt defteri)

Statik bir dosyadır; GitHub raw, release, gist veya herhangi bir web sunucusunda
barındırılabilir. Merkezî bir sunucu gerekmez.

```xml
<registry>
  <package name="demo" latest="1.0.0">
    <description>Ornek paket</description>
    <version value="0.9.0" url="https://.../demo-0.9.0.apackage"/>
    <version value="1.0.0" url="https://.../demo-1.0.0.apackage" sha256="..."/>
  </package>
</registry>
```

`sha256` verilirse indirilen arşiv doğrulanır.

## `apex3.lock`

```xml
<lock>
  <package name="demo" version="1.0.0"
           url="https://.../demo-1.0.0.apackage" sha256="..."/>
</lock>
```

`apex3.lock` tekrarlanabilir kurulum sağlar ve kaldırma/güncellemede güncellenir.

## Yerleşim

```
proje/
├─ config.xml
├─ apex3.lock
└─ apex3_packages/
   ├─ demo/
   │  ├─ apex3-package.xml
   │  └─ src/...
   └─ @Apex3/
      └─ http-router/
         ├─ apex3-package.xml
         └─ src/...
```

- Yerel kurulum: `./apex3_packages/`
- Global kurulum (`-g`): `%USERPROFILE%\.apex3\apex3_packages\`
- İndirme önbelleği: `%USERPROFILE%\.apex3\cache\`

`@Apex3` scope'u resmi/çekirdek paketlere ayrılmıştır.

## Güvenlik

- Arşiv açılırken path-traversal girdileri (`..`, mutlak yol) reddedilir.
- `sha256` doğrulaması (registry sağlıyorsa).
- Kurulum anında kod çalıştırılmaz.
