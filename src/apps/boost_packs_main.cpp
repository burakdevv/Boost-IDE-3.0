/**
 * @file    boost_packs_main.cpp
 * @module  Boost.Apps.Packs (boost-packs.exe)
 * @purpose `boost.exe` ile tam entegre CMD tabanlı paket kurucu: resmi katalog
 *          kurulumu, HTTP/HTTPS URL paket indirme, SHA-256 doğrulama, silme ve
 *          yeni `.bsm` paket şablonu oluşturma.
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

#include <cstdio>
#include <filesystem>
#include <iostream>
#include <string>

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

std::string DefaultPackagesDir() {
  wchar_t buf[MAX_PATH]{};
  GetModuleFileNameW(nullptr, buf, MAX_PATH);
  return WideToUtf8((std::filesystem::path(buf).parent_path() / L"packages").wstring());
}

void PrintUsage() {
  std::printf(
      "boost-packs.exe v6.0.0 — Boost CMD Paket Kurucu\n"
      "Kullanim:\n"
      "  boost-packs.exe catalog                 (Resmi paket katalogunu goster)\n"
      "  boost-packs.exe list                    (Kurulu paketleri listele)\n"
      "  boost-packs.exe search <sorgu>          (Katalogda paket ara)\n"
      "  boost-packs.exe install <ad|https://..> (Katalogdan veya HTTP/HTTPS URL'den kur)\n"
      "  boost-packs.exe remove <ad>             (Kurulu paketi kaldir)\n"
      "  boost-packs.exe info <ad>               (Paket manifest ve SHA-256 bilgisi)\n"
      "  boost-packs.exe verify                  (Tum kurulu paketleri SHA-256 ile dogrula)\n"
      "  boost-packs.exe init <ad>               (Yeni .bsm paket sablonu olustur)\n");
}

int RunInteractiveMenu(const std::string& pkgs_dir) {
  char buf[8192]{};
  for (;;) {
    std::printf("\n============================================================\n");
    std::printf("  BOOST-PACKS v6.0 — CMD PAKET KURUCU\n");
    std::printf("  Paket Dizini: %s\n", pkgs_dir.c_str());
    std::printf("============================================================\n");
    std::printf("  [1] Resmi Katalogu Listele\n");
    std::printf("  [2] Kurulu Paketleri Listele\n");
    std::printf("  [3] Paket Kur (Ad veya HTTP/HTTPS URL)\n");
    std::printf("  [4] Paket Kaldir\n");
    std::printf("  [5] Kurulu Paketleri SHA-256 Dogrula\n");
    std::printf("  [6] Yeni .bsm Paket Sablonu Olustur\n");
    std::printf("  [0] Cikis\n");
    std::printf("Seciminiz: ");
    std::fflush(stdout);

    std::string sel;
    if (!std::getline(std::cin, sel) || sel == "0") { return 0; }

    if (sel == "1") {
      boost_packs_list_catalog(buf, sizeof(buf));
      std::printf("\n%s", buf);
    } else if (sel == "2") {
      boost_packs_list_installed(pkgs_dir.c_str(), buf, sizeof(buf));
      std::printf("\n%s", buf);
    } else if (sel == "3") {
      std::printf("Paket adi (or. http-kit, math-kit) veya URL: ");
      std::fflush(stdout);
      std::string name;
      if (std::getline(std::cin, name) && !name.empty()) {
        boost_packs_install(name.c_str(), pkgs_dir.c_str(), buf, sizeof(buf));
        std::printf("%s\n", buf);
      }
    } else if (sel == "4") {
      std::printf("Kaldirilacak paket adi: ");
      std::fflush(stdout);
      std::string name;
      if (std::getline(std::cin, name) && !name.empty()) {
        boost_packs_remove(name.c_str(), pkgs_dir.c_str(), buf, sizeof(buf));
        std::printf("%s\n", buf);
      }
    } else if (sel == "5") {
      boost_packs_verify_all(pkgs_dir.c_str(), buf, sizeof(buf));
      std::printf("\n%s", buf);
    } else if (sel == "6") {
      std::printf("Yeni paket adi: ");
      std::fflush(stdout);
      std::string name;
      if (std::getline(std::cin, name) && !name.empty()) {
        boost_packs_init(name.c_str(), pkgs_dir.c_str(), buf, sizeof(buf));
        std::printf("%s\n", buf);
      }
    }
  }
}

} // namespace

int main(int argc, char** argv) {
  SetConsoleOutputCP(CP_UTF8);
  SetConsoleCP(CP_UTF8);

  const std::string pkgs_dir = DefaultPackagesDir();
  if (argc < 2) {
    return RunInteractiveMenu(pkgs_dir);
  }

  const std::string cmd = argv[1];
  char buf[8192]{};
  int32_t rc = BOOST_OK;

  if (cmd == "--help" || cmd == "-h") {
    PrintUsage();
    return 0;
  }
  if (cmd == "catalog") {
    rc = boost_packs_list_catalog(buf, sizeof(buf));
    std::printf("%s", buf);
    return (rc == BOOST_OK) ? 0 : 1;
  }
  if (cmd == "list") {
    rc = boost_packs_list_installed(pkgs_dir.c_str(), buf, sizeof(buf));
    std::printf("%s", buf);
    return (rc == BOOST_OK) ? 0 : 1;
  }
  if (cmd == "search") {
    rc = boost_packs_search(argc >= 3 ? argv[2] : "", buf, sizeof(buf));
    std::printf("%s", buf);
    return (rc == BOOST_OK) ? 0 : 1;
  }
  if (cmd == "install" && argc >= 3) {
    rc = boost_packs_install(argv[2], pkgs_dir.c_str(), buf, sizeof(buf));
    std::printf("%s\n", buf);
    return (rc == BOOST_OK) ? 0 : 1;
  }
  if (cmd == "remove" && argc >= 3) {
    rc = boost_packs_remove(argv[2], pkgs_dir.c_str(), buf, sizeof(buf));
    std::printf("%s\n", buf);
    return (rc == BOOST_OK) ? 0 : 1;
  }
  if (cmd == "info" && argc >= 3) {
    rc = boost_packs_info(argv[2], pkgs_dir.c_str(), buf, sizeof(buf));
    std::printf("%s\n", buf);
    return (rc == BOOST_OK) ? 0 : 1;
  }
  if (cmd == "verify") {
    rc = boost_packs_verify_all(pkgs_dir.c_str(), buf, sizeof(buf));
    std::printf("%s", buf);
    return (rc == BOOST_OK) ? 0 : 1;
  }
  if (cmd == "init" && argc >= 3) {
    rc = boost_packs_init(argv[2], pkgs_dir.c_str(), buf, sizeof(buf));
    std::printf("%s\n", buf);
    return (rc == BOOST_OK) ? 0 : 1;
  }

  std::fprintf(stderr, "Bilinmeyen paket komutu: %s\n", cmd.c_str());
  PrintUsage();
  return 1;
}
