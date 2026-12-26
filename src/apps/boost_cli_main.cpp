/**
 * @file    boost_cli_main.cpp
 * @module  Boost.Apps.CLI (boost.exe)
 * @purpose CMD tabanlı ana Boost derleyicisi, sürükle-bırak (drag-and-drop)
 *          etkileşimli derleme menüsü (1:EXE, 2:DLL, 3:BIB, 4:MCHB, 5:BOOST),
 *          Lua mantığında REPL, HTTP betik çalıştırıcı ve kendi kendini derleme
 *          (self-hosting Stage 1 -> Stage 2) sürücüsüdür.
 */

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "boost/core_api.h"
#include "boost/packs_api.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <string>
#include <vector>

namespace {

std::string WideToUtf8(const std::wstring& wide) {
  if (wide.empty()) { return {}; }
  const int n = WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()),
                                    nullptr, 0, nullptr, nullptr);
  if (n <= 0) { return {}; }
  std::string out(static_cast<size_t>(n), '\0');
  WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), out.data(), n, nullptr, nullptr);
  return out;
}

std::wstring Utf8ToWide(const std::string& utf8) {
  if (utf8.empty()) { return {}; }
  const int n = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
  if (n <= 0) { return {}; }
  std::wstring out(static_cast<size_t>(n), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), out.data(), n);
  return out;
}

std::filesystem::path OwnExeDir() {
  wchar_t buf[MAX_PATH]{};
  GetModuleFileNameW(nullptr, buf, MAX_PATH);
  return std::filesystem::path(buf).parent_path();
}

std::string DefaultPackagesDir() {
  return WideToUtf8((OwnExeDir() / L"packages").wstring());
}

std::string LowerExt(const std::string& path) {
  std::string ext = WideToUtf8(std::filesystem::path(Utf8ToWide(path)).extension().wstring());
  std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  return ext;
}

std::string DefaultOutPathFor(const std::string& src_path, int32_t target_kind) {
  auto p = std::filesystem::path(Utf8ToWide(src_path));
  const wchar_t* ext = L".bin";
  switch (target_kind) {
    case BOOST_TARGET_EXE:   ext = L".exe"; break;
    case BOOST_TARGET_DLL:   ext = L".dll"; break;
    case BOOST_TARGET_BIB:   ext = L".bib"; break;
    case BOOST_TARGET_MCHB:  ext = L".mchb"; break;
    case BOOST_TARGET_BOOST: ext = L".boost"; break;
    default: break;
  }
  p.replace_extension(ext);
  return WideToUtf8(p.wstring());
}

int CompileOne(const std::string& src_path, int32_t kind, const std::string& explicit_out) {
  const std::string out_path = explicit_out.empty() ? DefaultOutPathFor(src_path, kind) : explicit_out;
  char report[1024]{};
  const int32_t rc = boost_compile_target(src_path.c_str(), kind, out_path.c_str(), report, sizeof(report));
  std::printf("%s\n", report);
  return (rc == BOOST_OK) ? 0 : 1;
}

int RunScriptFile(const std::string& src_path) {
  std::vector<char> out(65536, '\0');
  std::vector<char> err(4096, '\0');
  const std::string pkgs = DefaultPackagesDir();
  const int32_t rc = boost_eval_file(src_path.c_str(), pkgs.c_str(), out.data(), out.size(), err.data(), err.size());
  if (out[0]) { std::printf("%s", out.data()); }
  if (rc != BOOST_OK) {
    std::fprintf(stderr, "[HATA] %s\n", err[0] ? err.data() : "Calistirma basarisiz.");
    return 1;
  }
  return 0;
}

void RunLuaRepl() {
  std::printf("\nBoost 6.0 Lua-Mantigi Etkilesimli Kabuk (Cikmak icin 'exit' yazin)\n");
  std::printf("Ornek: local x = 2 ** 8 ; print(\"Sonuc=\" .. x) | http_get(\"https://example.com\")\n\n");
  const std::string pkgs = DefaultPackagesDir();
  std::string line;
  std::vector<char> out(16384, '\0');
  std::vector<char> err(2048, '\0');
  for (;;) {
    std::printf("boost> ");
    std::fflush(stdout);
    if (!std::getline(std::cin, line)) { break; }
    if (line == "exit" || line == "quit") { break; }
    if (line.empty()) { continue; }
    std::memset(out.data(), 0, out.size());
    std::memset(err.data(), 0, err.size());
    const int32_t rc = boost_eval_source(line.c_str(), pkgs.c_str(), out.data(), out.size(), err.data(), err.size());
    if (out[0]) { std::printf("%s", out.data()); }
    if (rc != BOOST_OK) { std::printf("[HATA] %s\n", err.data()); }
  }
}

/// @brief .bst / .bs / .bsm / .bsd dosyası sürüklenip bırakıldığında açılan 1..8 CMD menüsü.
int RunDragAndDropMenu(const std::vector<std::string>& files) {
  for (const auto& file : files) {
    std::printf("\n============================================================\n");
    std::printf("  BOOST 6.0 — CMD DERLEYICI & CALISTIRICI\n");
    std::printf("  Dosya: %s\n", file.c_str());
    std::printf("============================================================\n");
    std::printf("  [1] EXE   Derle  (.exe  — Windows PE64)\n");
    std::printf("  [2] DLL   Derle  (.dll  — Windows PE64 Export)\n");
    std::printf("  [3] BIB   Derle  (.bib  — BOOSTBIB2 Bytecode)\n");
    std::printf("  [4] MCHB  Derle  (.mchb — B5MCHB01 Konteyner)\n");
    std::printf("  [5] BOOST Derle  (.boost — BOOSTUI1 Ikili Tasarim)\n");
    std::printf("  [6] HEPSINI Derle (EXE + DLL + BIB + MCHB + BOOST)\n");
    std::printf("  [7] CALISTIR     (Lua/Boost Motoru + HTTP)\n");
    std::printf("  [8] SELF-HOST    (Stage 1 -> Stage 2 Bootstrap)\n");
    std::printf("  [0] Cikis\n");
    std::printf("Seciminiz (1-8): ");
    std::fflush(stdout);

    std::string choice;
    if (!std::getline(std::cin, choice)) { return 0; }
    if (choice == "0" || choice.empty()) { continue; }

    if (choice == "1") { CompileOne(file, BOOST_TARGET_EXE, ""); }
    else if (choice == "2") { CompileOne(file, BOOST_TARGET_DLL, ""); }
    else if (choice == "3") { CompileOne(file, BOOST_TARGET_BIB, ""); }
    else if (choice == "4") { CompileOne(file, BOOST_TARGET_MCHB, ""); }
    else if (choice == "5") { CompileOne(file, BOOST_TARGET_BOOST, ""); }
    else if (choice == "6") {
      CompileOne(file, BOOST_TARGET_EXE, "");
      CompileOne(file, BOOST_TARGET_DLL, "");
      CompileOne(file, BOOST_TARGET_BIB, "");
      CompileOne(file, BOOST_TARGET_MCHB, "");
      CompileOne(file, BOOST_TARGET_BOOST, "");
    }
    else if (choice == "7") { RunScriptFile(file); }
    else if (choice == "8") {
      const std::string work = WideToUtf8((std::filesystem::path(Utf8ToWide(file)).parent_path() / L"selfhost_out").wstring());
      char rep[4096]{};
      boost_self_host_bootstrap(file.c_str(), work.c_str(), rep, sizeof(rep));
      std::printf("%s\n", rep);
    }
    else {
      std::printf("Gecersiz secim: %s\n", choice.c_str());
    }
  }

  std::printf("\nIslem tamamlandi. Kapatmak icin Enter'a basin...");
  std::fflush(stdout);
  std::string dummy;
  std::getline(std::cin, dummy);
  return 0;
}

void PrintUsage() {
  std::printf(
      "%s\n\n"
      "Kullanim:\n"
      "  boost.exe <dosya.bs|bst|bsm|bsd>          (Surukle-birak / Etkilesimli 1-8 menu)\n"
      "  boost.exe --build <dosya> --target <exe|dll|bib|mchb|boost|all> [-o <cikti>]\n"
      "  boost.exe --run <dosya.bs|bst|bsm>        (Lua mantiginda + HTTP calistir)\n"
      "  boost.exe --run-bib <dosya.bib>           (BOOSTBIB2 bayt kodunu calistir)\n"
      "  boost.exe --verify <dosya>                (PE64 / BIB / MCHB / BOOST dogrula)\n"
      "  boost.exe --emit-ir <dosya>               (IR ciktisi)\n"
      "  boost.exe --emit-cpp <dosya>              (C++20 ciktisi)\n"
      "  boost.exe --self-host <self_compiler.bsm> [cikti_klasoru]\n"
      "  boost.exe --repl                          (Lua/Boost etkilesimli kabuk)\n"
      "  boost.exe --version\n",
      boost_core_version());
}

} // namespace

int main(int argc, char** argv) {
  SetConsoleOutputCP(CP_UTF8);
  SetConsoleCP(CP_UTF8);

  // Argümansız açıldığında ana etkileşimli menü (dosya seç / REPL / paket yöneticisi)
  if (argc < 2) {
    std::printf("============================================================\n");
    std::printf("  %s\n", boost_core_version());
    std::printf("  Ipucu: .bst / .bs / .bsm dosyalarini dogrudan boost.exe'ye surukleyebilirsin.\n");
    std::printf("============================================================\n");
    std::printf("  [1] Dosya yolu girip derle/calistir (1-5 hedef menusu)\n");
    std::printf("  [2] Lua/Boost Etkilesimli Kabuk (REPL)\n");
    std::printf("  [3] Kendi Kendini Derle (self_compiler.bsm Bootstrap)\n");
    std::printf("  [4] Kurulu Paketleri Listele (boost_packs.dll)\n");
    std::printf("  [0] Cikis\n");
    std::printf("Seciminiz: ");
    std::fflush(stdout);

    std::string sel;
    if (!std::getline(std::cin, sel)) { return 0; }
    if (sel == "1") {
      std::printf("Dosya yolu (.bs / .bst / .bsm): ");
      std::fflush(stdout);
      std::string p;
      if (std::getline(std::cin, p) && !p.empty()) {
        if (p.size() >= 2 && p.front() == '"' && p.back() == '"') { p = p.substr(1, p.size() - 2); }
        return RunDragAndDropMenu({p});
      }
      return 0;
    }
    if (sel == "2") { RunLuaRepl(); return 0; }
    if (sel == "3") {
      const std::string self_bsm = WideToUtf8((OwnExeDir() / L"self_compiler.bsm").wstring());
      const std::string work_dir = WideToUtf8((OwnExeDir() / L"selfhost_out").wstring());
      char rep[4096]{};
      const int32_t rc = boost_self_host_bootstrap(self_bsm.c_str(), work_dir.c_str(), rep, sizeof(rep));
      std::printf("%s\n", rep);
      return (rc == BOOST_OK) ? 0 : 1;
    }
    if (sel == "4") {
      char buf[4096]{};
      boost_packs_list_installed(DefaultPackagesDir().c_str(), buf, sizeof(buf));
      std::printf("%s", buf);
      return 0;
    }
    return 0;
  }

  const std::string cmd = argv[1];
  if (cmd == "--version" || cmd == "-v") {
    std::printf("%s\n", boost_core_version());
    return 0;
  }
  if (cmd == "--help" || cmd == "-h") {
    PrintUsage();
    return 0;
  }
  if (cmd == "--repl") {
    RunLuaRepl();
    return 0;
  }
  if (cmd == "--run" && argc >= 3) {
    return RunScriptFile(argv[2]);
  }
  if (cmd == "--run-bib" && argc >= 3) {
    char out[8192]{};
    const int32_t rc = boost_run_bib_file(argv[2], out, sizeof(out));
    if (rc != BOOST_OK) { std::fprintf(stderr, "[HATA] BIB calistirilamadi (kod=%d)\n", rc); return 1; }
    std::printf("%s", out);
    return 0;
  }
  if (cmd == "--emit-ir" && argc >= 3) {
    std::vector<char> ir(65536, '\0');
    if (boost_emit_ir_file(argv[2], ir.data(), ir.size()) != BOOST_OK) { return 1; }
    std::printf("%s", ir.data());
    return 0;
  }
  if (cmd == "--emit-cpp" && argc >= 3) {
    std::vector<char> cpp(65536, '\0');
    if (boost_emit_cpp_file(argv[2], cpp.data(), cpp.size()) != BOOST_OK) { return 1; }
    std::printf("%s", cpp.data());
    return 0;
  }
  if (cmd == "--build" && argc >= 3) {
    const std::string src = argv[2];
    std::string target = "exe";
    std::string out_path;
    for (int i = 3; i < argc; ++i) {
      if (std::strcmp(argv[i], "--target") == 0 && i + 1 < argc) { target = argv[++i]; }
      else if ((std::strcmp(argv[i], "-o") == 0 || std::strcmp(argv[i], "--out") == 0) && i + 1 < argc) { out_path = argv[++i]; }
    }
    if (target == "all") {
      int rc = 0;
      rc |= CompileOne(src, BOOST_TARGET_EXE, "");
      rc |= CompileOne(src, BOOST_TARGET_DLL, "");
      rc |= CompileOne(src, BOOST_TARGET_BIB, "");
      rc |= CompileOne(src, BOOST_TARGET_MCHB, "");
      rc |= CompileOne(src, BOOST_TARGET_BOOST, "");
      return rc;
    }
    int32_t kind = BOOST_TARGET_EXE;
    if (target == "exe")        { kind = BOOST_TARGET_EXE; }
    else if (target == "dll")   { kind = BOOST_TARGET_DLL; }
    else if (target == "bib")   { kind = BOOST_TARGET_BIB; }
    else if (target == "mchb")  { kind = BOOST_TARGET_MCHB; }
    else if (target == "boost") { kind = BOOST_TARGET_BOOST; }
    else { std::fprintf(stderr, "Bilinmeyen hedef: %s\n", target.c_str()); return 1; }
    return CompileOne(src, kind, out_path);
  }
  if (cmd == "--verify" && argc >= 3) {
    const std::string path = argv[2];
    const std::string ext = LowerExt(path);
    if (ext == ".exe" || ext == ".dll") {
      BoostPe64Info pe{};
      if (boost_verify_pe64(path.c_str(), &pe) != BOOST_OK) { std::printf("[FAIL] PE64 gecersiz: %s\n", path.c_str()); return 1; }
      std::printf("[OK] PE64 (%s) | boyut=%llu | SHA256=%s\n", pe.is_dll ? "DLL" : "EXE",
                  static_cast<unsigned long long>(pe.file_size), pe.sha256_hex);
      return 0;
    }
    if (ext == ".bib") {
      BoostBibInfo bi{};
      if (boost_verify_bib(path.c_str(), &bi) != BOOST_OK) { std::printf("[FAIL] BIB gecersiz: %s\n", path.c_str()); return 1; }
      std::printf("[OK] BOOSTBIB2 (%s) | payload=%llu | SHA256=%s\n", bi.name,
                  static_cast<unsigned long long>(bi.payload_size), bi.sha256_hex);
      return 0;
    }
    if (ext == ".mchb") {
      BoostMchbInfo mi{};
      if (boost_verify_mchb(path.c_str(), &mi) != BOOST_OK) { std::printf("[FAIL] MCHB gecersiz: %s\n", path.c_str()); return 1; }
      std::printf("[OK] B5MCHB01 (%s) | links=%u | SHA256=%s\n", mi.name, mi.entry_count, mi.sha256_hex);
      return 0;
    }
    if (ext == ".boost") {
      BoostUiInfo ui{};
      if (boost_verify_boost_ui(path.c_str(), &ui) != BOOST_OK) { std::printf("[FAIL] BOOST UI gecersiz: %s\n", path.c_str()); return 1; }
      std::printf("[OK] BOOSTUI1 (%s) | nodes=%u | SHA256=%s\n", ui.screen_name, ui.node_count, ui.sha256_hex);
      return 0;
    }
    std::fprintf(stderr, "Dogrulanamayan dosya uzantisi: %s\n", ext.c_str());
    return 1;
  }
  if (cmd == "--self-host") {
    const std::string src = (argc >= 3) ? argv[2] : WideToUtf8((OwnExeDir() / L"self_compiler.bsm").wstring());
    const std::string work = (argc >= 4) ? argv[3] : WideToUtf8((OwnExeDir() / L"selfhost_out").wstring());
    char rep[4096]{};
    const int32_t rc = boost_self_host_bootstrap(src.c_str(), work.c_str(), rep, sizeof(rep));
    std::printf("%s\n", rep);
    return (rc == BOOST_OK) ? 0 : 1;
  }

  // Bayrak (`--`) ile başlamayan tüm argümanlar sürükle-bırak dosya yolu olarak ele alınır.
  if (cmd.rfind("-", 0) != 0) {
    std::vector<std::string> files;
    for (int i = 1; i < argc; ++i) { files.emplace_back(argv[i]); }
    return RunDragAndDropMenu(files);
  }

  std::fprintf(stderr, "Bilinmeyen arguman: %s\n", cmd.c_str());
  PrintUsage();
  return 1;
}
