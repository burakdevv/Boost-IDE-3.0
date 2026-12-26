/**
 * @file    boost_tests.cpp
 * @module  Boost.Tests
 * @purpose `boost_core.dll` ve `boost_packs.dll` için uçtan uca C++20 test
 *          paketi: Lua mantığı, WinHTTP HTTPS isteği, 5 derleme hedefi
 *          (EXE/DLL/BIB/MCHB/BOOST), paket kurulumu + `import`, self-hosting
 *          Stage 1 == Stage 2 determinizmi ve sınır durumları.
 */

#include "boost/core_api.h"
#include "boost/packs_api.h"

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>

namespace {

int g_pass = 0;
int g_fail = 0;

void Check(const char* name, bool cond) {
  std::printf("[%s] %s\n", cond ? "PASS" : "FAIL", name);
  if (cond) { ++g_pass; } else { ++g_fail; }
}

} // namespace

int main() {
  const auto tmp = std::filesystem::temp_directory_path() / L"boost6_test_run";
  std::error_code ec;
  std::filesystem::remove_all(tmp, ec);
  std::filesystem::create_directories(tmp, ec);

  const std::string tmp_str = tmp.string();
  const std::string pkg_dir = (tmp / "packages").string();

  // 1. Kripto doğrulama (CRC32 + SHA256)
  const uint32_t crc = boost_crc32(reinterpret_cast<const uint8_t*>("123456789"), 9);
  Check("CRC32 IEEE standart vektoru (0xCBF43926)", crc == 0xCBF43926u);

  char sha[65]{};
  Check("SHA-256 Windows CNG hesaplamasi",
        boost_sha256_hex(reinterpret_cast<const uint8_t*>("boost6"), 6, sha) == BOOST_OK && std::strlen(sha) == 64);

  // 2. Paket kurucu (boost_packs.dll) + Lua/Boost `import` entegrasyonu
  char msg[1024]{};
  Check("boost_packs_install(math-kit)",
        boost_packs_install("math-kit", pkg_dir.c_str(), msg, sizeof(msg)) == BOOST_OK);
  Check("boost_packs_verify_all SHA-256",
        boost_packs_verify_all(pkg_dir.c_str(), msg, sizeof(msg)) == BOOST_OK);

  const char* lua_src =
      "import \"math-kit\"\n"
      "local s = sum_to(10)\n"
      "local q = square(7)\n"
      "assert(s == 55 and q == 49, \"paket fonksiyonlari\")\n"
      "print(\"PACK_LUA_OK \" .. s .. \" \" .. q)\n";
  char out[4096]{};
  char err[1024]{};
  const int32_t eval_rc = boost_eval_source(lua_src, pkg_dir.c_str(), out, sizeof(out), err, sizeof(err));
  Check("Lua mantigi + kurulu paket import",
        eval_rc == BOOST_OK && std::strstr(out, "PACK_LUA_OK 55 49") != nullptr);

  // 3. Yerleşik WinHTTP HTTPS isteği
  BoostHttpResponseInfo hinfo{};
  char hbody[8192]{};
  const int32_t hrc = boost_http_request("GET", "https://example.com", "", "", 15000, hbody, sizeof(hbody), &hinfo);
  Check("WinHTTP HTTPS GET https://example.com (HTTP 200)",
        hrc == BOOST_OK && hinfo.status_code == 200 && std::strstr(hbody, "Example Domain") != nullptr);

  // 4. 5 Derleme Hedefi: EXE, DLL, BIB, MCHB, BOOST
  const std::string sample_bsm = (tmp / "sample.bsm").string();
  {
    std::ofstream ofs(sample_bsm, std::ios::binary);
    ofs << "logic {\n"
        << "  local x = 2 ** 8 + 44\n"
        << "  show \"SAMPLE_OK\", x\n"
        << "}\n"
        << "design {\n"
        << "  screen SampleUI { size: 800x600\n"
        << "    panel Main { size: 800x48 }\n"
        << "  }\n"
        << "}\n";
  }

  const std::string out_exe   = (tmp / "sample.exe").string();
  const std::string out_dll   = (tmp / "sample.dll").string();
  const std::string out_bib   = (tmp / "sample.bib").string();
  const std::string out_mchb  = (tmp / "sample.mchb").string();
  const std::string out_boost = (tmp / "sample.boost").string();

  Check("Hedef 1: EXE derle ve PE64 dogrula",
        boost_compile_target(sample_bsm.c_str(), BOOST_TARGET_EXE, out_exe.c_str(), msg, sizeof(msg)) == BOOST_OK);
  Check("Hedef 2: DLL derle ve PE64 dogrula",
        boost_compile_target(sample_bsm.c_str(), BOOST_TARGET_DLL, out_dll.c_str(), msg, sizeof(msg)) == BOOST_OK);

  int32_t dll_ret = 0;
  Check("Derlenen DLL b5_module_entry == 42",
        boost_invoke_dll_entry(out_dll.c_str(), "b5_module_entry", &dll_ret) == BOOST_OK && dll_ret == 42);

  Check("Hedef 3: BIB derle ve BOOSTBIB2 dogrula",
        boost_compile_target(sample_bsm.c_str(), BOOST_TARGET_BIB, out_bib.c_str(), msg, sizeof(msg)) == BOOST_OK);

  char bib_out[1024]{};
  Check("Derlenen BIB VM yurutmek",
        boost_run_bib_file(out_bib.c_str(), bib_out, sizeof(bib_out)) == BOOST_OK && std::strstr(bib_out, "SAMPLE_OK") != nullptr);

  Check("Hedef 4: MCHB derle ve B5MCHB01 dogrula",
        boost_compile_target(sample_bsm.c_str(), BOOST_TARGET_MCHB, out_mchb.c_str(), msg, sizeof(msg)) == BOOST_OK);
  Check("Hedef 5: BOOST UI derle ve BOOSTUI1 dogrula",
        boost_compile_target(sample_bsm.c_str(), BOOST_TARGET_BOOST, out_boost.c_str(), msg, sizeof(msg)) == BOOST_OK);

  // 5. Kendi kendini derleme (Stage 1 == Stage 2 Bootstrap)
  const std::string self_out = (tmp / "selfhost").string();
  char self_rep[4096]{};
  Check("Self-Hosting Stage 1 == Stage 2 Bootstrap",
        boost_self_host_bootstrap("C:/boost/boost_src/self_compiler.bsm", self_out.c_str(), self_rep, sizeof(self_rep)) == BOOST_OK);

  // 6. Sınır durum: olmayan dosya kontrollü hata vermeli
  Check("Sinir durum: eksik dosya BOOST_ERR_IO doner",
        boost_compile_target((tmp / "yok.bsm").string().c_str(), BOOST_TARGET_EXE, out_exe.c_str(), msg, sizeof(msg)) == BOOST_ERR_IO);

  std::filesystem::remove_all(tmp, ec);
  std::printf("\nOzet: %d gecti, %d kaldi\n", g_pass, g_fail);
  return (g_fail == 0) ? 0 : 1;
}
