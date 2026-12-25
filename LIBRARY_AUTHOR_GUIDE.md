# Boost IDE 3.0 — Topluluk Kütüphanesi Yazma ve Yükleme Rehberi

Bu rehber, herkesin kendi Boost veya C++ kütüphanesini yazıp Boost IDE 3.0 içindeki **Topluluk Kütüphane Alanı**na (`Kütüphaneler` / `Ctrl+L`) yükleyebilmesi için tüm zorunlu kuralları, dosya şablonlarını ve C-ABI örneklerini adım adım anlatır.

---

## 1. Zorunlu 4 Şart (İstemci + Sunucu Doğrulamalı)

Yüklenen her kütüphane paketi şu 4 şartı **eksiksiz** karşılamak zorundadır:

| # | Gereksinim | Kural |
| :-: | :--- | :--- |
| **1** | **`.dll` Dosyası** | Boş olmayan (`> 0` bayt), geçerli Windows `.dll` ikili dosyası. Yükleme sırasında SHA-256 özeti otomatik hesaplanır. |
| **2** | **`README.md`** | Dosya adı **tam olarak `README.md`** olmalı (en az 10 karakter). Kurulum, amaç ve kullanım örneklerini içerir. |
| **3** | **`rules.txt`** | Dosya adı **tam olarak `rules.txt`** olmalı (en az 10 karakter). Lisans, güvenlik sınırları, fonksiyon kuralları ve bağımlılık notlarını içerir. |
| **4** | **Kaynak Kodu Linki** | Geçerli `https://` veya `http://` ile başlayan **Boost kaynak kodu linki** **VEYA** **C++ kaynak kodu linki** (ikisi birden de girilebilir). |

> **Not:** Bu 4 kural hem IDE arayüzünde (`boost_updater::validate_library_submission`) hem de Supabase PostgreSQL sunucusunda (`CHECK` kısıtları + `trg_verify_boost_library_artifacts` trigger'ı) zorunlu tutulur. Eksik veya sahte dosya yolu ile yükleme yapılamaz.

---

## 2. Örnek C++20 C-ABI Kütüphane Şablonu

```cpp
// my_boost_math.cpp — MSVC ile derleme:
// cl /LD /O2 /std:c++20 my_boost_math.cpp /Fe:my_boost_math.dll

#include <cstdint>
#include <cmath>

extern "C" {
    __declspec(dllexport) const char* boost_lib_name() {
        return "MyBoostMath";
    }

    __declspec(dllexport) const char* boost_lib_version() {
        return "1.0.0";
    }

    __declspec(dllexport) double boost_math_lerp(double a, double b, double t) {
        return a + (b - a) * t;
    }

    __declspec(dllexport) uint32_t boost_math_clamp_u32(uint32_t v, uint32_t lo, uint32_t hi) {
        if (v < lo) return lo;
        if (v > hi) return hi;
        return v;
    }
}
```

## 3. Örnek Boost Dilinden DLL Derleme

```powershell
C:\Boost\dist\win-x64\cmp.exe benim_kutuphanem.bst --dll
```

---

## 4. Zorunlu `README.md` Şablonu

```markdown
# MyBoostMath v1.0.0

Boost IDE 3.0 için hızlı doğrusal interpolasyon (lerp) ve sınırlandırma (clamp) yardımcı kütüphanesi.

## Özellikler
- `boost_math_lerp(a, b, t)` -> `double`
- `boost_math_clamp_u32(v, lo, hi)` -> `uint32_t`

## Kaynak Kodu
- C++ Kaynak: https://github.com/kullanici/my-boost-math
```

## 5. Zorunlu `rules.txt` Şablonu

```text
KULLANIM KURALLARI VE GUVENLIK SINIRLARI (MyBoostMath v1.0.0)
- Tum fonksiyonlar saf (pure) ve thread-safe calisir.
- Dis ag erisimi, dosya sistemi yazma veya dinamik bellek tahsisi yapmaz.
- Yalnizca C-ABI (`extern "C"`) uzerinden cagrilmalidir.
- Lisans: MIT (kaynak kodu linki zorunludur).
```

---

## 6. Boost IDE 3.0 İçinden Yükleme Adımları

1. Üst çubuktan **`Giriş / Kaydol`** düğmesine tıkla ve Supabase hesabınla oturum aç (ilk kez geliyorsan **`Sunucuya Kaydol`** sekmesinden kaydol).
2. Üst çubuktan **`Kütüphaneler`** düğmesine tıkla (veya **`Ctrl + L`**).
3. **`Kütüphane Yükle (+)`** sekmesine geç.
4. Alanları doldur:
   - Kütüphane Adı, Sürüm (`1.0.0`), Yazar, Kısa Açıklama
   - `.dll` tam yolu (örnek: `C:\proje\my_boost_math.dll`)
   - `README.md` tam yolu (örnek: `C:\proje\README.md`)
   - `rules.txt` tam yolu (örnek: `C:\proje\rules.txt`)
   - Boost kaynak kodu URL **veya** C++ kaynak kodu URL
5. Üstteki 4 zorunlu rozet yeşil **`✓`** olduğunda **`Kütüphaneyi Doğrula ve Yayınla`** düğmesine tıkla.
6. Kütüphane otomatik olarak `boost-libraries` Storage kovasına yüklenir, veritabanında doğrulanır ve tüm kullanıcıların **`Kütüphaneler`** listesinde görünür!

---

## 7. Başka Bir Geliştiricinin Kütüphanesini İndirme

1. **`Kütüphaneler`** (`Ctrl + L`) sekmesinde istediğin kütüphane kartını bul.
2. İstersen önce **`README.md`**, **`rules.txt`**, **`Boost Kaynak Linkini Kopyala`** veya **`C++ Kaynak Linkini Kopyala`** butonlarıyla incele.
3. **`İndir / Kur`** düğmesine tıkladığında:
   - `.dll` indirilir ve **SHA-256** + boyut doğrulaması yapılır.
   - `README.md`, `rules.txt` ve `library_manifest.json` proje klasöründeki `libraries/<slug>/` dizinine kaydedilir.
