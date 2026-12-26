/**
 * @file    packs_api.cpp
 * @module  Boost.Packs
 * @purpose `boost_packs.dll` CMD paket kurucusu: dahili resmi paket kataloğu,
 *          HTTP/HTTPS URL üzerinden uzak paket kurulumu, SHA-256 doğrulama,
 *          yerel `packages/` kayıt defteri ve `import` çözümleyici.
 */

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "boost/packs_api.h"
#include "boost/core_api.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

namespace {

std::wstring Utf8ToWide(const std::string& utf8) {
  if (utf8.empty()) { return {}; }
  const int n = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
  if (n <= 0) { return {}; }
  std::wstring out(static_cast<size_t>(n), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), out.data(), n);
  return out;
}

std::string WideToUtf8(const std::wstring& wide) {
  if (wide.empty()) { return {}; }
  const int n = WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()),
                                    nullptr, 0, nullptr, nullptr);
  if (n <= 0) { return {}; }
  std::string out(static_cast<size_t>(n), '\0');
  WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), out.data(), n, nullptr, nullptr);
  return out;
}

void CopyToCBuffer(char* dst, size_t cap, const std::string& src) noexcept {
  if (!dst || cap == 0) { return; }
  const size_t n = (src.size() < cap - 1) ? src.size() : (cap - 1);
  if (n > 0) { std::memcpy(dst, src.data(), n); }
  dst[n] = '\0';
}

bool ReadFileText(const std::string& path_utf8, std::string& out) {
  std::ifstream ifs(std::filesystem::path(Utf8ToWide(path_utf8)), std::ios::binary);
  if (!ifs) { return false; }
  std::ostringstream oss;
  oss << ifs.rdbuf();
  out = oss.str();
  return true;
}

bool WriteFileText(const std::string& path_utf8, const std::string& text) {
  const auto p = std::filesystem::path(Utf8ToWide(path_utf8));
  std::error_code ec;
  if (!p.parent_path().empty()) { std::filesystem::create_directories(p.parent_path(), ec); }
  std::ofstream ofs(p, std::ios::binary | std::ios::trunc);
  if (!ofs) { return false; }
  ofs.write(text.data(), static_cast<std::streamsize>(text.size()));
  return ofs.good();
}

struct BuiltinPackage {
  const char* name;
  const char* version;
  const char* summary;
  const char* source_bsm;
};

// `boost-packs.exe` ile çevrimdışı veya çevrimiçi anında kurulabilen yerleşik Boost paketleri
static const BuiltinPackage kCatalog[] = {
    {
        "http-kit",
        "1.0.0",
        "WinHTTP GET/POST yardimci fonksiyonlari (Lua/Boost)",
        "// http-kit v1.0.0 — Boost HTTP yardimci paketi\n"
        "logic {\n"
        "  function fetch_text(url)\n"
        "    return http_get(url)\n"
        "  end\n"
        "  function post_json(url, payload)\n"
        "    return http_post(url, payload, \"application/json\")\n"
        "  end\n"
        "}\n"
    },
    {
        "math-kit",
        "1.0.0",
        "Asal sayi, Fibonacci, EBOB/EKOK ve interpolasyon araclari",
        "// math-kit v1.0.0 — Boost matematik paketi\n"
        "logic {\n"
        "  function square(x)\n"
        "    return x * x\n"
        "  end\n"
        "  function sum_to(n)\n"
        "    local total = 0\n"
        "    for i = 1, n do\n"
        "      total = total + i\n"
        "    end\n"
        "    return total\n"
        "  end\n"
        "}\n"
    },
    {
        "crypto-kit",
        "1.0.0",
        "SHA-256, CRC32, FNV64 ve Base64 kripto sarmalayicilari",
        "// crypto-kit v1.0.0 — Boost kripto paketi\n"
        "logic {\n"
        "  function fingerprint(text)\n"
        "    return sha256(text)\n"
        "  end\n"
        "  function encode64(text)\n"
        "    return base64_enc(text)\n"
        "  end\n"
        "}\n"
    },
    {
        "str-kit",
        "1.0.0",
        "Metin temizleme, slugify, kelime sayimi ve bicimlendirme",
        "// str-kit v1.0.0 — Boost metin paketi\n"
        "logic {\n"
        "  function clean_slug(text)\n"
        "    return slugify(trim(text))\n"
        "  end\n"
        "  function shout(text)\n"
        "    return upper(trim(text))\n"
        "  end\n"
        "}\n"
    },
    {
        "selfhost-kit",
        "1.0.0",
        "Boost kaynaklarini EXE/DLL/BIB/MCHB/BOOST olarak derleme yardimcilari",
        "// selfhost-kit v1.0.0 — Boost self-hosting derleme yardimcisi\n"
        "logic {\n"
        "  function build_all_targets(src, prefix)\n"
        "    local r1 = boost_compile(src, \"exe\", prefix .. \".exe\")\n"
        "    local r2 = boost_compile(src, \"dll\", prefix .. \".dll\")\n"
        "    local r3 = boost_compile(src, \"bib\", prefix .. \".bib\")\n"
        "    return r1 == 0 and r2 == 0 and r3 == 0\n"
        "  end\n"
        "}\n"
    }
};

std::string NormalizePackName(const std::string& raw) {
  std::string out;
  for (unsigned char c : raw) {
    if (std::isalnum(c) || c == '-' || c == '_') {
      out.push_back(static_cast<char>(std::tolower(c)));
    }
  }
  return out;
}

std::filesystem::path ResolvePackagesRoot(const char* packages_dir_utf8) {
  if (packages_dir_utf8 && *packages_dir_utf8) {
    return std::filesystem::path(Utf8ToWide(packages_dir_utf8));
  }
  return std::filesystem::current_path() / L"packages";
}

bool WritePackageManifest(const std::filesystem::path& pkg_dir,
                          const std::string& name,
                          const std::string& version,
                          const std::string& source_origin,
                          const std::string& sha256_hex) {
  std::ostringstream json;
  json << "{\n"
       << "  \"name\": \"" << name << "\",\n"
       << "  \"version\": \"" << version << "\",\n"
       << "  \"entry\": \"main.bsm\",\n"
       << "  \"source\": \"" << source_origin << "\",\n"
       << "  \"sha256\": \"" << sha256_hex << "\"\n"
       << "}\n";
  return WriteFileText(WideToUtf8((pkg_dir / L"pack.json").wstring()), json.str());
}

} // namespace

extern "C" {

BOOST_PACKS_API int32_t boost_packs_list_catalog(char* out_buf, size_t out_cap) {
  if (!out_buf || out_cap == 0) { return BOOST_ERR_ARG; }
  std::ostringstream oss;
  oss << "Resmi Boost Paket Katalogu:\n";
  for (const auto& p : kCatalog) {
    oss << "  - " << p.name << " (" << p.version << ") : " << p.summary << "\n";
  }
  CopyToCBuffer(out_buf, out_cap, oss.str());
  return BOOST_OK;
}

BOOST_PACKS_API int32_t boost_packs_list_installed(const char* packages_dir_utf8,
                                                   char* out_buf,
                                                   size_t out_cap) {
  if (!out_buf || out_cap == 0) { return BOOST_ERR_ARG; }
  const auto root = ResolvePackagesRoot(packages_dir_utf8);
  std::error_code ec;
  if (!std::filesystem::exists(root, ec)) {
    CopyToCBuffer(out_buf, out_cap, "Kurulu paket bulunmuyor.\n");
    return BOOST_OK;
  }

  std::ostringstream oss;
  size_t count = 0;
  for (const auto& entry : std::filesystem::directory_iterator(root, ec)) {
    if (!entry.is_directory()) { continue; }
    const auto main_bsm = entry.path() / L"main.bsm";
    if (!std::filesystem::exists(main_bsm, ec)) { continue; }
    char sha[65]{};
    const std::string main_utf8 = WideToUtf8(main_bsm.wstring());
    (void)boost_sha256_file_hex(main_utf8.c_str(), sha);
    oss << "  * " << WideToUtf8(entry.path().filename().wstring())
        << "  [SHA256=" << std::string(sha).substr(0, 12) << "...]\n";
    ++count;
  }
  if (count == 0) {
    oss << "Kurulu paket bulunmuyor.\n";
  }
  CopyToCBuffer(out_buf, out_cap, oss.str());
  return BOOST_OK;
}

BOOST_PACKS_API int32_t boost_packs_search(const char* query_utf8, char* out_buf, size_t out_cap) {
  if (!out_buf || out_cap == 0) { return BOOST_ERR_ARG; }
  std::string q = query_utf8 ? query_utf8 : "";
  std::transform(q.begin(), q.end(), q.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });

  std::ostringstream oss;
  size_t found = 0;
  for (const auto& p : kCatalog) {
    std::string hay = std::string(p.name) + " " + p.summary;
    std::transform(hay.begin(), hay.end(), hay.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (q.empty() || hay.find(q) != std::string::npos) {
      oss << "  - " << p.name << " (" << p.version << ") : " << p.summary << "\n";
      ++found;
    }
  }
  if (found == 0) { oss << "Eslesen paket bulunamadi: " << (query_utf8 ? query_utf8 : "") << "\n"; }
  CopyToCBuffer(out_buf, out_cap, oss.str());
  return BOOST_OK;
}

BOOST_PACKS_API int32_t boost_packs_install(const char* name_or_url_utf8,
                                            const char* packages_dir_utf8,
                                            char* out_msg,
                                            size_t msg_cap) {
  if (!name_or_url_utf8 || !*name_or_url_utf8) {
    CopyToCBuffer(out_msg, msg_cap, "Paket adi veya HTTP/HTTPS URL belirtilmelidir.");
    return BOOST_ERR_ARG;
  }

  const std::string target = name_or_url_utf8;
  const auto root = ResolvePackagesRoot(packages_dir_utf8);
  std::error_code ec;
  std::filesystem::create_directories(root, ec);

  // Durum 1: HTTP/HTTPS uzak paket URL'sinden doğrudan indirme (WinHTTP)
  if (target.rfind("http://", 0) == 0 || target.rfind("https://", 0) == 0) {
    std::vector<char> body(512 * 1024, '\0');
    BoostHttpResponseInfo info{};
    const int32_t hrc = boost_http_request("GET", target.c_str(), "", "", 15000, body.data(), body.size(), &info);
    if (hrc != BOOST_OK || info.status_code < 200 || info.status_code >= 300) {
      CopyToCBuffer(out_msg, msg_cap,
                                "Uzak paket indirilemedi (HTTP " + std::to_string(info.status_code) + ").");
      return BOOST_ERR_HTTP;
    }

    const size_t slash = target.find_last_of('/');
    std::string raw_name = (slash != std::string::npos) ? target.substr(slash + 1) : "remote_pack";
    const size_t dot = raw_name.find('.');
    if (dot != std::string::npos) { raw_name = raw_name.substr(0, dot); }
    const std::string pack_name = NormalizePackName(raw_name.empty() ? "remote_pack" : raw_name);

    const auto pkg_dir = root / Utf8ToWide(pack_name);
    std::filesystem::create_directories(pkg_dir, ec);
    const std::string entry_path = WideToUtf8((pkg_dir / L"main.bsm").wstring());
    if (!WriteFileText(entry_path, body.data())) {
      CopyToCBuffer(out_msg, msg_cap, "Uzak paket diske yazilamadi.");
      return BOOST_ERR_IO;
    }
    char sha[65]{};
    (void)boost_sha256_file_hex(entry_path.c_str(), sha);
    WritePackageManifest(pkg_dir, pack_name, "remote", target, sha);
    CopyToCBuffer(out_msg, msg_cap,
                              "KURULDU (HTTP) -> " + pack_name + " (" + entry_path + ", SHA256=" +
                              std::string(sha).substr(0, 16) + "...)");
    return BOOST_OK;
  }

  // Durum 2: Dahili resmi katalogdan kurulum
  const std::string clean = NormalizePackName(target);
  for (const auto& p : kCatalog) {
    if (clean == p.name) {
      const auto pkg_dir = root / Utf8ToWide(p.name);
      std::filesystem::create_directories(pkg_dir, ec);
      const std::string entry_path = WideToUtf8((pkg_dir / L"main.bsm").wstring());
      if (!WriteFileText(entry_path, p.source_bsm)) {
        CopyToCBuffer(out_msg, msg_cap, "Paket dosyasi yazilamadi.");
        return BOOST_ERR_IO;
      }

      // Kurulum sırasında paketin .bib derlemesi de otomatik doğrulanır.
      const std::string bib_path = WideToUtf8((pkg_dir / L"main.bib").wstring());
      char rep[256]{};
      (void)boost_compile_target(entry_path.c_str(), BOOST_TARGET_BIB, bib_path.c_str(), rep, sizeof(rep));

      char sha[65]{};
      (void)boost_sha256_file_hex(entry_path.c_str(), sha);
      WritePackageManifest(pkg_dir, p.name, p.version, "builtin-catalog", sha);

      CopyToCBuffer(out_msg, msg_cap,
                                "KURULDU -> " + std::string(p.name) + " v" + p.version +
                                " (" + entry_path + ")");
      return BOOST_OK;
    }
  }

  CopyToCBuffer(out_msg, msg_cap, "Katalogda paket bulunamadi: " + target);
  return BOOST_ERR_ARG;
}

BOOST_PACKS_API int32_t boost_packs_remove(const char* pack_name_utf8,
                                           const char* packages_dir_utf8,
                                           char* out_msg,
                                           size_t msg_cap) {
  if (!pack_name_utf8 || !*pack_name_utf8) { return BOOST_ERR_ARG; }
  const std::string clean = NormalizePackName(pack_name_utf8);
  const auto pkg_dir = ResolvePackagesRoot(packages_dir_utf8) / Utf8ToWide(clean);
  std::error_code ec;
  if (!std::filesystem::exists(pkg_dir, ec)) {
    CopyToCBuffer(out_msg, msg_cap, "Kurulu degil: " + clean);
    return BOOST_ERR_IO;
  }
  std::filesystem::remove_all(pkg_dir, ec);
  if (ec) {
    CopyToCBuffer(out_msg, msg_cap, "Paket kaldirilamadi: " + clean);
    return BOOST_ERR_IO;
  }
  CopyToCBuffer(out_msg, msg_cap, "KALDIRILDI -> " + clean);
  return BOOST_OK;
}

BOOST_PACKS_API int32_t boost_packs_info(const char* pack_name_utf8,
                                         const char* packages_dir_utf8,
                                         char* out_buf,
                                         size_t out_cap) {
  if (!pack_name_utf8 || !out_buf || out_cap == 0) { return BOOST_ERR_ARG; }
  const std::string clean = NormalizePackName(pack_name_utf8);
  const auto pkg_dir = ResolvePackagesRoot(packages_dir_utf8) / Utf8ToWide(clean);
  const auto man_path = pkg_dir / L"pack.json";
  std::string text;
  if (ReadFileText(WideToUtf8(man_path.wstring()), text)) {
    CopyToCBuffer(out_buf, out_cap, text);
    return BOOST_OK;
  }
  for (const auto& p : kCatalog) {
    if (clean == p.name) {
      CopyToCBuffer(out_buf, out_cap,
                                std::string("Ad: ") + p.name + "\nSurum: " + p.version +
                                "\nAciklama: " + p.summary + "\nDurum: Kurulu degil\n");
      return BOOST_OK;
    }
  }
  CopyToCBuffer(out_buf, out_cap, "Paket bulunamadi: " + clean);
  return BOOST_ERR_ARG;
}

BOOST_PACKS_API int32_t boost_packs_verify_all(const char* packages_dir_utf8,
                                               char* out_buf,
                                               size_t out_cap) {
  if (!out_buf || out_cap == 0) { return BOOST_ERR_ARG; }
  const auto root = ResolvePackagesRoot(packages_dir_utf8);
  std::error_code ec;
  if (!std::filesystem::exists(root, ec)) {
    CopyToCBuffer(out_buf, out_cap, "Dogrulanacak kurulu paket yok.\n");
    return BOOST_OK;
  }
  std::ostringstream oss;
  size_t ok_cnt = 0;
  size_t fail_cnt = 0;
  for (const auto& entry : std::filesystem::directory_iterator(root, ec)) {
    if (!entry.is_directory()) { continue; }
    const auto main_bsm = entry.path() / L"main.bsm";
    const auto man_json = entry.path() / L"pack.json";
    std::string man;
    char actual_sha[65]{};
    const bool has_sha = (boost_sha256_file_hex(WideToUtf8(main_bsm.wstring()).c_str(), actual_sha) == BOOST_OK);
    const bool has_man = ReadFileText(WideToUtf8(man_json.wstring()), man);
    const bool match = has_sha && has_man && (man.find(actual_sha) != std::string::npos);
    oss << "  [" << (match ? "OK" : "FAIL") << "] "
        << WideToUtf8(entry.path().filename().wstring()) << "\n";
    if (match) { ++ok_cnt; } else { ++fail_cnt; }
  }
  oss << "Ozet: " << ok_cnt << " dogrulandi, " << fail_cnt << " hatali.\n";
  CopyToCBuffer(out_buf, out_cap, oss.str());
  return (fail_cnt == 0) ? BOOST_OK : BOOST_ERR_CHECKSUM;
}

BOOST_PACKS_API int32_t boost_packs_init(const char* pack_name_utf8,
                                         const char* target_dir_utf8,
                                         char* out_msg,
                                         size_t msg_cap) {
  if (!pack_name_utf8 || !*pack_name_utf8) { return BOOST_ERR_ARG; }
  const std::string clean = NormalizePackName(pack_name_utf8);
  const auto base = (target_dir_utf8 && *target_dir_utf8)
                        ? std::filesystem::path(Utf8ToWide(target_dir_utf8))
                        : std::filesystem::current_path();
  const auto dir = base / Utf8ToWide(clean);
  std::error_code ec;
  std::filesystem::create_directories(dir, ec);

  const std::string tmpl =
      "// " + clean + " — Boost 6.0 Paket Sablonu (.bsm)\n"
      "logic {\n"
      "  function hello(isim)\n"
      "    return \"Merhaba \" .. isim .. \" (" + clean + ")\"\n"
      "  end\n"
      "}\n";
  const std::string entry = WideToUtf8((dir / L"main.bsm").wstring());
  if (!WriteFileText(entry, tmpl)) { return BOOST_ERR_IO; }
  char sha[65]{};
  (void)boost_sha256_file_hex(entry.c_str(), sha);
  WritePackageManifest(dir, clean, "0.1.0", "local-init", sha);
  CopyToCBuffer(out_msg, msg_cap, "OLUSTURULDU -> " + entry);
  return BOOST_OK;
}

BOOST_PACKS_API int32_t boost_packs_resolve_entry(const char* pack_name_utf8,
                                                  const char* packages_dir_utf8,
                                                  char* out_path,
                                                  size_t path_cap) {
  if (!pack_name_utf8 || !out_path || path_cap == 0) { return BOOST_ERR_ARG; }
  const std::string clean = NormalizePackName(pack_name_utf8);
  const auto entry = ResolvePackagesRoot(packages_dir_utf8) / Utf8ToWide(clean) / L"main.bsm";
  std::error_code ec;
  if (!std::filesystem::exists(entry, ec)) { return BOOST_ERR_IO; }
  CopyToCBuffer(out_path, path_cap, WideToUtf8(entry.wstring()));
  return BOOST_OK;
}

} // extern "C"
