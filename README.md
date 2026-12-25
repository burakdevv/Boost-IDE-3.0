# Boost IDE 3.0 & Boost Programming Ecosystem

**Saf Rust + GPUI 0.3.0** ile geliştirilmiş yeni nesil masaüstü geliştirme ortamı, **Supabase** tabanlı kimlik doğrulama / otomatik güncelleme / topluluk kütüphane kayıt defteri ve yerel **C++20 / C11 Boost** derleyici-çalışma zamanı ekosistemi.

> **Sürüm:** `3.0.0` (IDE / GPUI) • `5.5.0` (Boost Dil Çekirdeği & Çapraz Platform Ekosistemi)  
> **Platform:** Windows 10/11 Pro (x64, AVX2) — Linux ELF64 & macOS Mach-O64 çapraz derleme hedefi  
> **Donanım Profili:** AMD Ryzen 5 5600 / AMD Radeon RX 580 (8 GB VRAM, sıfır CUDA bağımlılığı) / 16 GB RAM

---

## İçindekiler

1. [Genel Mimari ve Neden Boost IDE 3.0?](#1-genel-mimari-ve-neden-boost-ide-30)
2. [Klasör Yapısı ve 6 Rust Crate'i](#2-klasör-yapısı-ve-6-rust-cratei)
3. [Boost IDE 3.0 Özellikleri](#3-boost-ide-30-özellikleri)
4. [Klavye Kısayolları ve Kod Düzenleme](#4-klavye-kısayolları-ve-kod-düzenleme)
5. [Sağ Tık Bağlam Menüleri](#5-sağ-tık-bağlam-menüleri)
6. [Supabase Sunucu Kaydı ve Admin Güncelleme Sistemi](#6-supabase-sunucu-kaydı-ve-admin-güncelleme-sistemi)
7. [Topluluk Kütüphane Alanı (.dll + README.md + rules.txt + Kaynak Linki)](#7-topluluk-kütüphane-alanı-dll--readmemd--rulestxt--kaynak-linki)
8. [Boost C++20 / C11 Derleyici ve Çekirdek Ekosistem](#8-boost-c20--c11-derleyici-ve-çekirdek-ekosistem)
9. [Güvenlik Mimarisi ve RLS Politikaları](#9-güvenlik-mimarisi-ve-rls-politikaları)
10. [Derleme, Test ve Dağıtım (Windows x64)](#10-derleme-test-ve-dağıtım-windows-x64)
11. [Sık Karşılaşılan Durumlar ve Sorun Giderme](#11-sık-karşılaşılan-durumlar-ve-sorun-giderme)

---

## 1. Genel Mimari ve Neden Boost IDE 3.0?

Boost ekosistemi iki güçlü katmanın birlikte çalışmasıyla oluşur:

1. **`boost_ide_3/` (Saf Rust + GPUI 0.3.0 Masaüstü Kabuğu):**
   - Donanım hızlandırmalı, düşük RAM tüketimli, 150–220ms `ease-out` yumuşak geçişlere sahip VS Code / Zed çizgisinde Modern Dark masaüstü IDE.
   - Harici `WebView`, `Electron` veya ağır UI çatısı içermez; tüm pencere çizimi, sözdizimi renklendirme, metin düzenleme ve geçişler doğrudan GPUI 0.3.0 üzerinde yürür.
   - Tüm disk, `cmp.exe` derleme ve Supabase ağ çağrıları arka plan iş parçacıklarında (`std::thread::spawn`) çalışır; UI iş parçacığı asla bloke edilmez.

2. **`src/` + `include/` (C++20 / C11 Boost Dil Çekirdeği & `cmp.exe`):**
   - `.bst` (uygulama mantığı), `.bsd` (görsel arayüz), `.bsa` (düşük seviye çizim/shader) ve `.bscx` (manifest) kaynak dosyalarını doğrudan PE64 `.exe`, `.dll`, `BOOSTBIB2` `.bib`, Linux `ELF64` ve macOS `Mach-O64` ikililerine derler.
   - 1.005 standart fonksiyon (`boost_c_core.dll` + `boost_stdlib.dll`), 45 yerleşik paket (`BoostPackages.dll`) ve `BCFMLZU` bütünlük motorunu barındırır.

```text
+----------------------------------------------------------------------+
|                          Boost IDE 3.0 (GPUI)                        |
|  TopBar | Explorer | Editor (Ctrl+A/C/X/V/Z/Y/5) | Inspector | Term |
+-----------------------+---------------------------+------------------+
                        |                           |
          std::thread   |                           |   std::thread
                        v                           v
        +-------------------------------+   +--------------------------+
        |     boost_updater (ureq)      |   |    cmp.exe & DLL'ler     |
        |  Auth / Releases / Libraries  |   |  EXE / DLL / BIB / GUI   |
        +---------------+---------------+   +--------------------------+
                        |
                        v (HTTPS + RLS + SHA-256)
        +--------------------------------------------------------------+
        |                 Supabase (wenitor-ecosystem)                 |
        |  Tables: boost_profiles, boost_ide_releases,                 |
        |          boost_ide_files, boost_libraries,                   |
        |          boost_library_downloads                             |
        |  Buckets: boost-updates (Admin), boost-libraries (Community) |
        +--------------------------------------------------------------+
```

---

## 2. Klasör Yapısı ve 6 Rust Crate'i

```text
Boost-IDE-3.0/
├── README.md                          # Bu kapsamlı ana dokümantasyon
├── LIBRARY_AUTHOR_GUIDE.md            # Topluluk kütüphanesi yazma ve yükleme rehberi
├── RELEASE_NOTES.md                   # Boost v0.1.0 -> v5.5.0 sürüm notları
├── CMakeLists.txt                     # C++20/C11 Boost çekirdek derleme yapılandırması
├── BCFMLZU.ini                        # BCFMLZU bütünlük profili
├── boost_ide_3/                       # Saf Rust + GPUI 0.3.0 workspace
│   ├── Cargo.toml                     # 6 üyeli Cargo workspace
│   ├── config/
│   │   └── supabase_config.json       # İstemci publishable yapılandırması (secret içermez)
│   └── crates/
│       ├── boost_security32/          # x86/32-bit CRC32, FNV1a, HMAC-SHA256, CSPRNG, PE kontrol
│       ├── boost_security64/          # x64 CRC64-ECMA, PBKDF2, SHA-256, mühürleme, PE64 doğrulama
│       ├── boost_win32_cw2/           # Win32 yardımcı çekirdek (DPI, atomik dosya değişimi, sistem bilgisi)
│       ├── boost_updater/             # Supabase Auth, profil kaydı, admin güncelleme, topluluk kütüphaneleri
│       ├── boost_ide_gpui/            # Ana GPUI 0.3.0 masaüstü IDE (editör, sağ tık, geçişler, modallar)
│       └── boost_installer_3/         # Kurulum, ortam doğrulama, manifest ve temiz kaldırma sihirbazı
├── src/                               # C++20 / C11 Boost derleyici, VM, stdlib ve DLL kaynakları
├── include/                           # Boost C-ABI başlık dosyaları
├── tests/                             # Boost dil, derleyici ve paket testleri
└── yeni_proje/                        # Örnek Boost Pulse Studio projesi (.bst, .bsd, .bsa)
```

---

## 3. Boost IDE 3.0 Özellikleri

- **Gerçek Çok Sekmeli Kod Editörü:**
  - `.bst`, `.bsd`, `.bsa`, `.bscx`, `.json`, `.ini`, `.txt`, `.md`, `.toml` dosyalarını açma, düzenleme, yeni dosya oluşturma ve kaydetme.
  - Sözdizimi renklendirme (3 ön ayar: `Modern Dark`, `Yüksek Kontrast`, `Yumuşak Slate`).
  - İmleç stili seçimi (`Çubuk`, `Blok`, `Alt Çizgi`).
  - Sağ Denetçi (Inspector) panelinde canlı sembol ağacı (`screen`, `panel`, `button`, `task`, `when`, `buffer`, `shader`) — tıklayınca ilgili satıra atlar.
- **Yumuşak Geçişler (`transitions.rs`):**
  - Kübik `ease-out` eğrisi (`1.0 - (1.0 - t)^3`).
  - Yan paneller (`Explorer`, `Denetçi`, `Terminal`) 180ms içinde yumuşak açılır/kapanır.
  - Modallar 160ms, bağlam menüleri 120ms, bildirim (toast) kapsülleri fade-in/out ile görünür.
  - Aktif animasyon varken `16ms` (60 FPS), boştayken `80ms` zamanlayıcı kullanılarak CPU kullanımı minimumda tutulur.
- **Güvenlik DLL Denetimi:**
  - Açılışta `security32.dll`, `security64.dll` ve `windows32-cw2-boost.dll` dosyalarının diskteki varlığı ve boyutu otomatik doğrulanır.
- **Canlı Derleme ve Çıktı Paneli:**
  - `Start (Ctrl+5)`, `EXE Derle`, `DLL Derle`, `BIB Derle`, `GUI Çalıştır` ve `BCFMLZU İncele` komutları `cmp.exe` üzerinden arka planda çalıştırılır; tüm stdout/stderr çıktıları anlık loglanır.

---

## 4. Klavye Kısayolları ve Kod Düzenleme

| Kısayol | İşlev | Açıklama |
| :--- | :--- | :--- |
| **`Ctrl + A`** | Tümünü Seç | Aktif editör sekmesindeki tüm metni seçer. |
| **`Ctrl + C`** | Kopyala | Seçili metni (seçim yoksa aktif satırı) Windows panosuna kopyalar. |
| **`Ctrl + X`** | Kes | Seçili metni Windows panosuna keser ve undo geçmişine kaydeder. |
| **`Ctrl + V`** | Yapıştır | Windows panosundaki metni imleç konumuna veya aktif form alanına yapıştırır. |
| **`Ctrl + Z`** | Geri Al | Son düzenlemeyi geri alır (150 adımlı undo yığını). |
| **`Ctrl + Y` / `Ctrl + Shift + Z`** | Yinele | Geri alınan düzenlemeyi yeniden uygular. |
| **`Ctrl + B`** | Gezgini Aç/Kapat | Sol Explorer panelini yumuşak geçişle açar veya kapatır. |
| **`Ctrl + Shift + B`** | EXE Derle | Aktif projeyi `cmp.exe` ile Windows PE64 `.exe` olarak derler. |
| **`Ctrl + 5`** | Derle ve Çalıştır | Değişiklik varsa kaydeder, EXE derler ve **yalnızca derleme başarılıysa** uygulamayı sıralı çalıştırır. |
| **`Ctrl + S`** | Kaydet | Aktif sekmeyi diske kaydeder. |
| **`Ctrl + N`** | Yeni Dosya | Explorer içinde yeni dosya oluşturma çubuğunu açar. |
| **`Ctrl + L`** | Kütüphaneler | Topluluk Kütüphane Alanı modalını açar ve listeyi yeniler. |
| **`Ctrl + I`** | Denetçiyi Aç/Kapat | Sağ Inspector panelini yumuşak geçişle açar/kapatır. |
| **``Ctrl + ` ``** | Terminali Aç/Kapat | Alt Çıktı / Terminal panelini yumuşak geçişle açar/kapatır. |
| **`F5`** | GUI Çalıştır | Mevcut derlenmiş EXE'yi başlatır. |
| **`F6`** | Yenile | Çalışma alanı dosya listesini ve DLL durumlarını yeniler. |
| **`Shift + Ok Tuşları`** | Seçim Genişlet | Karakter veya satır bazlı seçim yapar (Türkçe UTF-8 tam güvenli). |
| **`Home` / `End` / `Tab`** | Gezinme / Girinti | Satır başına/sonuna gider veya 4 boşluk ekler. |
| **`Esc`** | Kapat | Açık modalı veya sağ tık bağlam menüsünü kapatır. |

---

## 5. Sağ Tık Bağlam Menüleri

Boost IDE 3.0'da pencere sınırına taşmayı önleyen (`clamped`) bağlam menüleri 4 ana alanda aktiftir:

1. **Explorer (Dosya Listesi):**
   - `Aç` / `Bilgiyi Göster`, `EXE Derle`, `DLL Derle`, `BIB Derle`, `GUI Çalıştır`, `Tam Yolu Kopyala`, `Yeni Dosya (Ctrl+N)`, `Yenile (F6)`
2. **Kod Editörü:**
   - `Tümünü Seç (Ctrl+A)`, `Kopyala (Ctrl+C)`, `Kes (Ctrl+X)`, `Yapıştır (Ctrl+V)`, `Geri Al (Ctrl+Z)`, `Yinele (Ctrl+Y)`, `Kaydet (Ctrl+S)`, `Derle ve Çalıştır (Ctrl+5)`
3. **Sekme Çubuğu:**
   - `Sekmeyi Kaydet`, `Dosya Yolunu Kopyala`, `Diğer Sekmeleri Kapat`, `Sekmeyi Kapat`
4. **Çıktı / Terminal Paneli:**
   - `Son Logu Kopyala`, `Tüm Logları Kopyala`, `BCFMLZU İncele`, `Terminali Temizle`

---

## 6. Supabase Sunucu Kaydı ve Admin Güncelleme Sistemi

Boost IDE 3.0, **Supabase (`pgfojjiqwneyyxkhchvm`)** sunucusuna doğrudan bağlanır:

- **Kullanıcı Kaydı (`Sunucuya Kaydol`):**
  - E-posta, parola ve görünen ad ile `auth.users` kaydı açılır.
  - Veritabanı trigger'ı (`private.handle_new_boost_user`) otomatik olarak `public.boost_profiles` tablosuna kullanıcı profilini yazar.
  - E-posta onayı açıksa kullanıcıya net biçimde `"E-posta onay bağlantısına tıkla ve giriş yap"` mesajı gösterilir.
- **Admin Tam Güncelleme Yetkisi:**
  - **Yalnızca doğrulanmış** `bro635756@gmail.com` ve `wenitorsoftware@gmail.com` hesapları tam IDE güncellemesi yayınlayabilir, düzenleyebilir veya silebilir.
  - Bu kısıtlama **istemci tarafında değil, doğrudan PostgreSQL `RESTRICTIVE` RLS politikaları ve `private.is_boost_admin()`** ile sunucuda zorunlu tutulur (`email_confirmed_at IS NOT NULL` şartıyla).
  - Admin giriş yaptığında `Admin Güncelle` sekmesi aktifleşir; `BoostIDE-3.0.exe`, `BoostInstaller-3.0.exe`, `security32.dll`, `security64.dll`, `windows32-cw2-boost.dll` ve `cmp.exe` dosyaları SHA-256 özetleriyle `boost-updates` kovasına yüklenir ve `boost_ide_releases` / `boost_ide_files` tablolarına kaydedilir.
- **İstemci Otomatik Güncelleme:**
  - IDE açılışında arka planda en son sürümü kontrol eder (`SemVer` karşılaştırması).
  - Yeni sürüm varsa `"Yeni sürüm mevcut — Güncellensinmi?"` penceresi açılır; onaylanınca tüm dosyalar `.part` olarak indirilir, SHA-256 ve boyut doğrulanır, ardından Windows kilitli `.exe`/`.dll` kurallarına uygun `.old` yedekli atomik değişim uygulanır.

> **Google OAuth Kurulum Notu:** E-posta + parola kaydı/girişi hemen aktiftir. Google ile tek tık giriş için Supabase Dashboard → Authentication → Providers → Google ekranına Google Cloud Console'dan alınan OAuth Client ID ve Secret girilip callback URL (`https://pgfojjiqwneyyxkhchvm.supabase.co/auth/v1/callback`) eklenmelidir.

---

## 7. Topluluk Kütüphane Alanı (`.dll` + `README.md` + `rules.txt` + Kaynak Linki)

Üst araç çubuğundaki **`Kütüphaneler`** düğmesi veya **`Ctrl + L`** ile açılır. **Sunucuya kayıtlı her geliştirici** kendi Boost veya C++ kütüphanesini yayınlayabilir; yayınlanan her paket anında herkesin görebileceği ve indirebileceği alanda listelenir.

### Zorunlu Yayınlama Kuralları (İstemci + Sunucu DB `CHECK` & Trigger)

Bir kütüphanenin kabul edilmesi için **4 şartın tamamı zorunludur**:

1. **1 adet `.dll` dosyası:** Boş olmayan (`> 0` bayt), geçerli Windows DLL dosyası. Yükleme sırasında akışlı SHA-256 özeti hesaplanır.
2. **1 adet `README.md` dosyası:** Dosya adı tam olarak `README.md` olmalı ve en az 10 karakter açıklama içermelidir.
3. **1 adet `rules.txt` dosyası:** Dosya adı tam olarak `rules.txt` olmalı ve en az 10 karakter kural/kullanım/API bilgisi içermelidir.
4. **Kaynak Kodu Bağlantısı:** Geçerli `https://` veya `http://` ile başlayan **Boost kaynak kodu linki** **VEYA** **C++ kaynak kodu linkinden** en az biri zorunludur (ikisi birden de verilebilir).

Ayrıntılı şablonlar ve C-ABI örnekleri için [`LIBRARY_AUTHOR_GUIDE.md`](LIBRARY_AUTHOR_GUIDE.md) dosyasını incele.

---

## 8. Boost C++20 / C11 Derleyici ve Çekirdek Ekosistem

- **`.bst`**: Uygulama mantığı (`make`, `lock`, `task`, `give`, `when`/`otherwise`, `repeat ... in a..b`, `animate`, `!paket_adi`, `$pack_*`)
- **`.bsd`**: Görsel tasarım (`screen`, `panel`, `button`, `label`, koordinat & 8px grid)
- **`.bsa`**: Düşük seviye çizim / GPU tampon ve shader tanımları (`buffer`, `shader`, D3D11/AVX2)
- **`.bscx`**: JSON/XML proje manifesti
- **Derleme komutları (`cmp.exe`):**
  ```powershell
  .\cmp.exe yeni_proje\yeni.bst              # Windows PE64 .exe
  .\cmp.exe yeni_proje\yeni.bst --dll        # Windows x64 .dll
  .\cmp.exe yeni_proje\yeni.bst --bib        # BOOSTBIB2 .bib
  .\cmp.exe yeni_proje\yeni.bst --target-linux   # Linux ELF64
  .\cmp.exe yeni_proje\yeni.bst --target-macos   # macOS Mach-O64
  .\cmp.exe --inspect-bib yeni_proje\boostcode.bib
  ```

---

## 9. Güvenlik Mimarisi ve RLS Politikaları

- İstemci ikilileri ve `config/supabase_config.json` **ASLA `service_role` veya `sb_secret_` anahtarı içermez**; yalnızca Supabase RLS ile korunan `publishable` anahtar kullanılır.
- `boost_updater::config::SupabaseConfig::validate()` yanlışlıkla `service_role` / `sb_secret_` verilmesini çalışma zamanında reddeder.
- Tüm tablolarda (`boost_profiles`, `boost_ide_releases`, `boost_ide_files`, `boost_libraries`, `boost_library_downloads`) Row-Level Security (RLS) aktiftir.
- `private.is_boost_admin()` erişime kapalı `private` şemada `SECURITY DEFINER` + `SET search_path = ''` ile çalışır ve **`auth.users.email_confirmed_at IS NOT NULL`** koşulunu zorlar (kullanıcı tarafından değiştirilebilir `user_metadata` **kullanılmaz**).
- `boost_libraries` tablosunda 19 sunucu tarafı `CHECK` kısıtı ve 3 dosyanın `storage.objects` üzerinde gerçekten var olduğunu doğrulayan `trg_verify_boost_library_artifacts` trigger'ı bulunur.
- `boost-libraries` Storage klasörleri `<owner_id>/<slug>/<version>/...` biçiminde izole edilir; başka bir kullanıcının dosyasını üzerine yazmak engellenir.
- Supabase Security Advisors sonucu: **0 uyarı / 0 hata (`lints: []`)**.

---

## 10. Derleme, Test ve Dağıtım (Windows x64)

### Gereksinimler
- Windows 10/11 Pro (x64)
- Rust `1.101.0+` (`cargo`, `rustc`) — MSVC Build Tools ile
- C++20/C11 çekirdek derlemesi için isteğe bağlı CMake 3.24+ & MSVC

### Rust Çalışma Alanını Test Etme ve Derleme

```powershell
# Tüm 6 crate birim testleri (68 test)
cargo test --manifest-path boost_ide_3\Cargo.toml --workspace

# Release (optimize + LTO + strip) derleme
cargo build --manifest-path boost_ide_3\Cargo.toml --release --workspace

# Başsız (headless) öz-testler
.\dist\win-x64\BoostIDE-3.0.exe --self-test
.\dist\win-x64\BoostInstaller-3.0.exe --self-test
```

### Dağıtım Paketi (`dist/win-x64/` ve GitHub Release)
- `BoostIDE-3.0.exe` — Saf Rust + GPUI 0.3.0 masaüstü IDE
- `BoostInstaller-3.0.exe` — Kurulum ve doğrulama sihirbazı
- `security32.dll` — 32-bit güvenlik ve bütünlük DLL'i
- `security64.dll` — 64-bit güvenlik ve bütünlük DLL'i
- `windows32-cw2-boost.dll` — Win32 yardımcı DLL'i
- `config\supabase_config.json` — İstemci yapılandırması

---

## 11. Sık Karşılaşılan Durumlar ve Sorun Giderme

- **`Giriş Yap` sırasında HTTP 400 (`Invalid login credentials`):** Önce `Sunucuya Kaydol` sekmesinden hesabını oluştur ve gerekiyorsa e-postadaki onay linkine tıkla.
- **`Tam Güncelleme Yayınla` kilitli görünüyor:** Yalnızca onaylı `bro635756@gmail.com` veya `wenitorsoftware@gmail.com` hesapları admin güncelleme yetkisine sahiptir.
- **Kütüphane yükleme reddediliyor:** 4 zorunlu şarttan biri eksiktir: (1) boş olmayan `.dll`, (2) adı tam `README.md`, (3) adı tam `rules.txt`, (4) geçerli `https://` veya `http://` Boost ya da C++ kaynak kodu linki.
- **Editörde `Ctrl+5` derleyici bulamıyor:** `cmp.exe` dosyasının `C:\Boost\dist\win-x64\cmp.exe` veya `C:\Boost\build-release\cmp.exe` konumunda bulunduğunu doğrula.
