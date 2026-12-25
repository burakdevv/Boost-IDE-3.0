# Release Notes: 5.5.0

**Boost Programming Language & Visual Design Ecosystem — v5.5.0**  
Platform: Windows 11 Pro (x64, AVX2), Linux x86-64 (ELF64), macOS x86-64 (Mach-O64)

---

## v5.5.0 — Çapraz Platform, 45 Paketlik Ekosistem, Boost Rules (AI) ve 6 Dil

### Öne Çıkan Yenilikler
- **45 Yerleşik Paketlik Boost Paket Ekosistemi (`BoostPackages.dll`):**
  - **AI & Dil Kılavuzu (1):** `boost-rules-ai` (**Boost Rules (AI Release)**) kurulduğunda proje klasörüne eksiksiz `rules.txt` dil ve AI kılavuzunu otomatik yazar.
  - **Tasarım & UI (10):** `ui_kit`, `ui_cards`, `ui_forms`, `ui_charts`, `ui_icons`, `ui_motion`, `ui_layout`, `ui_theme_dark`, `ui_theme_light`, `ui_typography`.
  - **GUI & Pencere (8):** `gui_windows`, `gui_dialogs`, `gui_menus`, `gui_docking`, `gui_canvas`, `gui_tray`, `gui_notifications`, `gui_accessibility`.
  - **Çapraz Platform Derleme (6):** `win_pe64_pack`, `linux_elf64_pack`, `macos_macho64_pack`, `bcfmlzu_pack`, `bib_runtime_pack`, `wasm_bridge_pack`.
  - **2D/3D & Shader (6):** `gfx_d3d11`, `gfx_d2d_vector`, `gfx_sdf_shaders`, `gfx_3d_mesh`, `gfx_camera`, `gfx_particles` (AMD RX 580 uyumlu, sıfır CUDA bağımlılığı).
  - **Kripto, Güvenlik & Ağ (6):** `sec_hash_bcfmlzu`, `sec_chacha20`, `sec_sandbox`, `net_http`, `net_https_tls`, `net_wwwroot`.
  - **Veri, Ses, Fizik & Araçlar (8):** `data_json`, `data_csv`, `data_ini`, `data_sqlite_bridge`, `audio_core`, `phys_2d_aabb`, `dev_profiler`, `dev_unit_test`.
- **Yerel Üçlü Eklenti Formatı (`.bpack` + `.bpackext` + `.b7zip`):**
  - Geliştiriciler kendi Boost eklentilerini JSON manifest (`.bpack`), CRC-64-ECMA doğrulamalı kaynak/IR bloğu (`.bpackext`) ve RLE + SHA-256 doğrulamalı arşiv (`.b7zip`) olarak üretip IDE'ye yerel olarak kurabilir.
- **Doğrudan Paket İçe Aktarma Sözdizimi (`!paket_adi` ve `$pack_paketadi`):**
  - `.bst` kaynak dosyalarında `!ui_kit` ve `$pack_linux_elf64_pack` direktifleri Lexer -> Parser -> Boost IR (`IMPORT_PKG`) -> Transpiler -> `boostmain.dll` VM hattında tam desteklenir.
- **Gerçek Çapraz Platform Hedef Üreticileri (`BoostCrossTarget.dll` & `cmp.exe`):**
  - `cmp.exe <dosya.bst> --target-linux` -> Gerçek 64-bit x86-64 **Linux ELF64** (`\x7FELF`, `ET_EXEC`, `EM_X86_64`, 2 `PT_LOAD` program header, x86-64 `sys_exit(0)` stub + gömülü `boostcode.bib`).
  - `cmp.exe <dosya.bst> --target-macos` -> Gerçek 64-bit x86-64 **macOS Mach-O64** (`0xFEEDFACF`, `CPU_TYPE_X86_64`, `MH_EXECUTE`, `LC_SEGMENT_64` `__TEXT` + `__BOOST` + gömülü `boostcode.bib`).
  - `boost_cross_verify_binary` ile **PE64**, **ELF64** ve **MACH-O64** başlık doğrulaması.
- **6 Tam Dil Desteği (`multi_lang.cpp`):**
  - Türkçe (`TR`), İngilizce (`EN`), İspanyolca (`ES`), Rusça (`RU`), Almanca (`DE`) ve Afrikanca (`AF`) için sıfır heap tahsisli, atomik dil geçişli tam arayüz çevirisi.
- **VS Code Modern Dark IDE & BoostInstaller:**
  - 4px/8px ızgara disiplinli Modern Dark IDE kabuğu, Eklentiler (Extensions) yan paneli, Eklenti Oluşturucu (Author Plugin) sekmesi ve eklenti seçimli BoostInstaller kurulum sihirbazı.

---

## v5.0.0 — Sıfır `cl.exe` Yerel PE64 Derleyici ve `BOOSTBIB2` VM

- `exe.dll`, `boostmain.dll`, `boost45.dll` ve `boostwindowshybrid.dll` ile C++'a çevirmeden ve harici `cl.exe` çağırmadan doğrudan Windows x64 **PE64** `.exe` / `.dll` üretimi.
- **1.005 Standart Fonksiyon:** Saf C11 `boost_c_core.dll` ve C++20 `boost_stdlib.dll` ile matematik, UTF-8 metin, sözlük (`dict`), dosya sistemi, GUI, girdi, grafik, kripto ve ağ fonksiyonları.
- **BOOSTBIB2 (`.bib`) Kapsayıcı:** Zero-Unit `'0'`/`'1'` bit akışı, x64 makine kodu, CRC-64-ECMA ve SHA-256 doğrulama (`cmp.exe --inspect-bib`).

---

## v4.0.0 — BCFMLZU Bütünlük Motoru ve Kriptografik Güvenlik

- `BCFMLZU.dll` ve `hash-bcfmlzu.dll` ile uzantısız `_bin_`, `_hash_` ve `w11` dağıtım paketleme hattı.
- SHA-256, SHA-512, HMAC, PBKDF2 ve `BCFMLZU.ini` yapılandırma profili (`cmp.exe --inspect-bcfmlzu`).
- Yerel ağ katmanı: `http.dll`, `https.dll` ve statik `wwwroot.dll` sunucusu.

---

## v3.0.0 — Görsel Tasarımcı (`.bsd`), 60 FPS Animasyon ve Monolitik Kabuk

- `BoostDesigner.dll` ile çift yönlü `.bsd` görsel tasarım tuvali, 8 tutamaçlı boyutlandırma, 8px ızgaraya yapıştırma ve Undo/Redo yığını.
- `animate <widget>.at / .size / .fill -> <hedef> in <ms>` sözdizimi ile 150–250ms ease-out 60 FPS animasyonlar.
- `compiler-wgui.dll` ile pencereli Windows GUI uygulamaları ve `bash-ide.dll` monolitik paketleme desteği.

---

## v2.0.0 — Boost IDE, `CodeText.dll` ve 4 Kaynak Dosyası Ekosistemi

- `.bst` (mantık), `.bsd` (arayüz), `.bsa` (düşük seviye donanım/çizim) ve `.bscx` (JSON/XML manifest) için tam Lexer, `_mym.dll` arena tabanlı AST Parser ve Boost IR üreticisi.
- `CodeText.dll` ile satır bazlı sözdizimi renklendirme, kod katlama (folding) ve otomatik tamamlama.
- `WindowsBoost.dll`, `shader.dll`, `LowWindows10.dll` ve `LowWindows11.dll` (Mica/DWM) grafik ve OS köprüleri.

---

## v1.0.0 — Özgün Boost Sözdizimi ve Modüler C-ABI Çekirdeği

- `make`, `lock`, `task`, `give`, `when`/`otherwise`, `repeat ... in a..b`, `keep`, `show`, `wait`, `use`, `on` sözdiziminin tamamlanması.
- `UTF.dll` (RFC 3629 UTF-8/UTF-16), `_mym.dll` (sıfır sızıntılı arena bellek yöneticisi) ve `_frameworkboost.dll` çekirdek C-ABI sözleşmelerinin sabitlenmesi.

---

## v0.1.0 — İlk Çekirdek Prototip

- Temel `.bst` sözcüksel çözümleyici, C++20 transpiler prototipi ve ilk `cmp.exe` komut satırı derleyicisi.
