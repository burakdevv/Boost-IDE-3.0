# Boost 6.0 — CMD Compiler, Lua-Style Runtime & Package Manager

IDE'siz, sıfır harici bağımlılıklı, yüksek performanslı (C++20 / x64 AVX2) CMD tabanlı Boost derleyici, Lua mantığında betik/HTTP motoru, kendi kendini derleyebilen (self-hosting) sistem ve entegre paket kurucu.

## Release Çıktısı (`dist/win-x64/`) — 2 DLL + 2 EXE

| Dosya | Tür | Görev |
| :--- | :--- | :--- |
| `boost.exe` | EXE | CMD derleyici, sürükle-bırak 1–8 derleme menüsü, Lua/Boost REPL, WinHTTP betik çalıştırıcı ve self-host bootstrap |
| `boost-packs.exe` | EXE | Entegre CMD paket kurucu (`catalog`, `install`, `remove`, `list`, `search`, `verify`, `init`, HTTP URL kurulum) |
| `boost_core.dll` | DLL | Dil VM (`.bs`/`.bst`/`.bsm`), WinHTTP, CNG SHA-256, CRC32/64, PE64 `.exe`/`.dll`, `BOOSTBIB2` `.bib`, `B5MCHB01` `.mchb`, `BOOSTUI1` `.boost` |
| `boost_packs.dll` | DLL | Paket kataloğu, SHA-256 doğrulama, yerel `packages/` kayıt defteri ve `import` çözümleyici |
| `root.bib` | BIB | Derlenmiş standart çalışma zamanı bayt kodu |
| `self_compiler.bsm` | BSM | Boost dilinde yazılmış kendi kendini derleyen ön uç (Stage 1 -> Stage 2) |

## Sürükle-Bırak (Drag & Drop) Kullanımı

Herhangi bir `.bs`, `.bst`, `.bsm` veya `.bsd` dosyasını doğrudan `boost.exe` üzerine sürükleyip bırak:
- **`[1]`** EXE Derle (`.exe`)
- **`[2]`** DLL Derle (`.dll`)
- **`[3]`** BIB Derle (`.bib`)
- **`[4]`** MCHB Derle (`.mchb`)
- **`[5]`** BOOST Derle (`.boost`)
- **`[6]`** Hepsini Derle
- **`[7]`** Çalıştır (Lua/Boost + HTTP)
- **`[8]`** Self-Host Bootstrap (Stage 1 -> Stage 2)

## Derleme (Windows x64 MSVC + CMake + Ninja)

```cmd
cmd /c "chcp 65001 >nul && call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvarsall.bat" x64 && cmake -S C:\boost -B C:\boost\build-release -G Ninja -DCMAKE_BUILD_TYPE=Release && cmake --build C:\boost\build-release -j 8 && ctest --test-dir C:\boost\build-release --output-on-failure"
```
