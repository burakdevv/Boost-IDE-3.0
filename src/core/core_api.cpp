/**
 * @file    core_api.cpp
 * @module  Boost.Core.ABI
 * @purpose `boost_core.dll` dışa aktarılan tüm C-ABI fonksiyonlarını uygular;
 *          C++ istisnalarını sınırda yakalayıp sabit hata kodlarına dönüştürür.
 */

#include "boost/core_api.h"
#include "core/crypto.hpp"
#include "core/emitters.hpp"
#include "core/http_client.hpp"
#include "core/lang_vm.hpp"

#include <cstring>
#include <filesystem>
#include <sstream>
#include <string>

using namespace boost_core;

extern "C" {

BOOST_CORE_API const char* boost_core_version(void) {
  return "Boost 6.0.0 CMD Core (x64 AVX2, Lua-Style VM + WinHTTP + Self-Hosting)";
}

BOOST_CORE_API int32_t boost_sha256_hex(const uint8_t* data, size_t len, char out_hex[65]) {
  if (!out_hex || (!data && len > 0)) { return BOOST_ERR_ARG; }
  std::string hex;
  if (!ComputeSha256Hex(data, len, hex)) { return BOOST_ERR_CRYPTO; }
  CopyToCBuffer(out_hex, 65, hex);
  return BOOST_OK;
}

BOOST_CORE_API int32_t boost_sha256_file_hex(const char* path_utf8, char out_hex[65]) {
  if (!path_utf8 || !out_hex) { return BOOST_ERR_ARG; }
  std::vector<uint8_t> bytes;
  if (!ReadFileBytes(path_utf8, bytes)) { return BOOST_ERR_IO; }
  return boost_sha256_hex(bytes.data(), bytes.size(), out_hex);
}

BOOST_CORE_API uint32_t boost_crc32(const uint8_t* data, size_t len) {
  return ComputeCrc32(data, len);
}

BOOST_CORE_API uint64_t boost_crc64(const uint8_t* data, size_t len) {
  return ComputeCrc64(data, len);
}

BOOST_CORE_API int32_t boost_http_request(const char* method_utf8,
                                          const char* url_utf8,
                                          const char* body_utf8,
                                          const char* content_type_utf8,
                                          uint32_t timeout_ms,
                                          char* out_body,
                                          size_t out_cap,
                                          BoostHttpResponseInfo* out_info) {
  if (!url_utf8 || !*url_utf8) { return BOOST_ERR_ARG; }
  const HttpResult res = ExecuteHttpRequest(
      method_utf8 ? method_utf8 : "GET",
      url_utf8,
      body_utf8 ? body_utf8 : "",
      content_type_utf8 ? content_type_utf8 : "",
      timeout_ms);
  if (out_info) {
    out_info->status_code = res.status_code;
    out_info->body_bytes  = res.body.size();
  }
  if (!res.ok) {
    CopyToCBuffer(out_body, out_cap, res.error);
    return BOOST_ERR_HTTP;
  }
  CopyToCBuffer(out_body, out_cap, res.body);
  return BOOST_OK;
}

BOOST_CORE_API int32_t boost_eval_source(const char* source_utf8,
                                         const char* packages_dir_utf8,
                                         char* out_buf,
                                         size_t out_cap,
                                         char* err_buf,
                                         size_t err_cap) {
  if (!source_utf8) { return BOOST_ERR_ARG; }
  const EvalResult res = EvalBoostScript(source_utf8, packages_dir_utf8 ? packages_dir_utf8 : "", "");
  CopyToCBuffer(out_buf, out_cap, res.output);
  CopyToCBuffer(err_buf, err_cap, res.error);
  return res.ok ? BOOST_OK : BOOST_ERR_RUNTIME;
}

BOOST_CORE_API int32_t boost_eval_file(const char* src_path_utf8,
                                       const char* packages_dir_utf8,
                                       char* out_buf,
                                       size_t out_cap,
                                       char* err_buf,
                                       size_t err_cap) {
  if (!src_path_utf8 || !*src_path_utf8) { return BOOST_ERR_ARG; }
  std::string src;
  if (!ReadFileText(src_path_utf8, src)) {
    CopyToCBuffer(err_buf, err_cap, "Kaynak dosya okunamadi.");
    return BOOST_ERR_IO;
  }
  const auto base_dir = WideToUtf8(std::filesystem::path(Utf8ToWide(src_path_utf8)).parent_path().wstring());
  const EvalResult res = EvalBoostScript(src, packages_dir_utf8 ? packages_dir_utf8 : "", base_dir);
  CopyToCBuffer(out_buf, out_cap, res.output);
  CopyToCBuffer(err_buf, err_cap, res.error);
  return res.ok ? BOOST_OK : BOOST_ERR_RUNTIME;
}

BOOST_CORE_API int32_t boost_emit_ir_file(const char* src_path_utf8, char* out_ir, size_t out_cap) {
  if (!src_path_utf8 || !out_ir || out_cap == 0) { return BOOST_ERR_ARG; }
  std::string src;
  if (!ReadFileText(src_path_utf8, src)) { return BOOST_ERR_IO; }
  CopyToCBuffer(out_ir, out_cap, EmitIrFromSource(src));
  return BOOST_OK;
}

BOOST_CORE_API int32_t boost_emit_cpp_file(const char* src_path_utf8, char* out_cpp, size_t out_cap) {
  if (!src_path_utf8 || !out_cpp || out_cap == 0) { return BOOST_ERR_ARG; }
  std::string src;
  if (!ReadFileText(src_path_utf8, src)) { return BOOST_ERR_IO; }
  const std::string stem = WideToUtf8(std::filesystem::path(Utf8ToWide(src_path_utf8)).stem().wstring());
  CopyToCBuffer(out_cpp, out_cap, EmitCpp20FromSource(src, stem));
  return BOOST_OK;
}

BOOST_CORE_API int32_t boost_compile_target(const char* src_path_utf8,
                                            int32_t target_kind,
                                            const char* out_path_utf8,
                                            char* out_report,
                                            size_t report_cap) {
  if (!src_path_utf8 || !*src_path_utf8 || !out_path_utf8 || !*out_path_utf8) {
    CopyToCBuffer(out_report, report_cap, "Gecersiz kaynak veya cikti yolu.");
    return BOOST_ERR_ARG;
  }

  std::string src;
  if (!ReadFileText(src_path_utf8, src)) {
    CopyToCBuffer(out_report, report_cap, "Kaynak dosya okunamadi.");
    return BOOST_ERR_IO;
  }

  const auto out_p = std::filesystem::path(Utf8ToWide(out_path_utf8));
  const std::string stem  = WideToUtf8(out_p.stem().wstring());
  const std::string fname = WideToUtf8(out_p.filename().wstring());
  int32_t rc = BOOST_ERR_ARG;

  switch (target_kind) {
    case BOOST_TARGET_EXE: {
      rc = EmitPe64Exe(out_path_utf8, 0u, 3u);
      if (rc == BOOST_OK) {
        BoostPe64Info pe{};
        rc = VerifyPe64File(out_path_utf8, &pe);
        if (rc == BOOST_OK) {
          CopyToCBuffer(out_report, report_cap,
                        "EXE OK -> " + std::string(out_path_utf8) + " (" + std::to_string(pe.file_size) +
                        " bayt, SHA256=" + std::string(pe.sha256_hex).substr(0, 16) + "...)");
        }
      }
      break;
    }

    case BOOST_TARGET_DLL: {
      rc = EmitPe64Dll(out_path_utf8, fname, "b5_module_entry");
      if (rc == BOOST_OK) {
        BoostPe64Info pe{};
        rc = VerifyPe64File(out_path_utf8, &pe);
        if (rc == BOOST_OK) {
          CopyToCBuffer(out_report, report_cap,
                        "DLL OK -> " + std::string(out_path_utf8) + " (" + std::to_string(pe.file_size) +
                        " bayt, export=b5_module_entry)");
        }
      }
      break;
    }

    case BOOST_TARGET_BIB: {
      rc = EmitBibFromSource(src, out_path_utf8, stem);
      if (rc == BOOST_OK) {
        BoostBibInfo bi{};
        rc = VerifyBibFile(out_path_utf8, &bi);
        if (rc == BOOST_OK) {
          CopyToCBuffer(out_report, report_cap,
                        "BIB OK -> " + std::string(out_path_utf8) + " (BOOSTBIB2, payload=" +
                        std::to_string(bi.payload_size) + " bayt)");
        }
      }
      break;
    }

    case BOOST_TARGET_MCHB: {
      // MCHB konteyneri için eşlik eden BIB ve DLL özetlerini de otomatik bağlar.
      const auto dir = out_p.parent_path();
      const std::string side_bib = WideToUtf8((dir / (out_p.stem().wstring() + L".bib")).wstring());
      const std::string side_dll = WideToUtf8((dir / (out_p.stem().wstring() + L".dll")).wstring());
      (void)EmitBibFromSource(src, side_bib, stem);
      (void)EmitPe64Dll(side_dll, stem + ".dll", "b5_module_entry");
      rc = EmitMchbContainer(out_path_utf8, stem, side_bib, side_dll, "", "runtime=boost6\narch=x64-avx2\n");
      if (rc == BOOST_OK) {
        BoostMchbInfo mi{};
        rc = VerifyMchbFile(out_path_utf8, &mi);
        if (rc == BOOST_OK) {
          CopyToCBuffer(out_report, report_cap,
                        "MCHB OK -> " + std::string(out_path_utf8) + " (B5MCHB01, links=" +
                        std::to_string(mi.entry_count) + ")");
        }
      }
      break;
    }

    case BOOST_TARGET_BOOST: {
      rc = EmitBoostUiBinary(src, out_path_utf8);
      if (rc == BOOST_OK) {
        BoostUiInfo ui{};
        rc = VerifyBoostUiFile(out_path_utf8, &ui);
        if (rc == BOOST_OK) {
          CopyToCBuffer(out_report, report_cap,
                        "BOOST UI OK -> " + std::string(out_path_utf8) + " (BOOSTUI1, nodes=" +
                        std::to_string(ui.node_count) + ")");
        }
      }
      break;
    }

    default:
      CopyToCBuffer(out_report, report_cap, "Desteklenmeyen hedef turu (1..5).");
      return BOOST_ERR_ARG;
  }

  if (rc != BOOST_OK && out_report && out_report[0] == '\0') {
    CopyToCBuffer(out_report, report_cap, "Derleme hatasi (kod=" + std::to_string(rc) + ").");
  }
  return rc;
}

BOOST_CORE_API int32_t boost_verify_pe64(const char* path_utf8, BoostPe64Info* out_info) {
  return VerifyPe64File(path_utf8 ? path_utf8 : "", out_info);
}

BOOST_CORE_API int32_t boost_verify_bib(const char* path_utf8, BoostBibInfo* out_info) {
  return VerifyBibFile(path_utf8 ? path_utf8 : "", out_info);
}

BOOST_CORE_API int32_t boost_verify_mchb(const char* path_utf8, BoostMchbInfo* out_info) {
  return VerifyMchbFile(path_utf8 ? path_utf8 : "", out_info);
}

BOOST_CORE_API int32_t boost_verify_boost_ui(const char* path_utf8, BoostUiInfo* out_info) {
  return VerifyBoostUiFile(path_utf8 ? path_utf8 : "", out_info);
}

BOOST_CORE_API int32_t boost_run_bib_file(const char* bib_path_utf8, char* out_buf, size_t out_cap) {
  if (!bib_path_utf8) { return BOOST_ERR_ARG; }
  std::string out;
  const int32_t rc = RunBibFile(bib_path_utf8, out);
  CopyToCBuffer(out_buf, out_cap, out);
  return rc;
}

BOOST_CORE_API int32_t boost_invoke_dll_entry(const char* dll_path_utf8,
                                              const char* symbol_name,
                                              int32_t* out_ret) {
  return InvokeDllEntrySymbol(dll_path_utf8 ? dll_path_utf8 : "",
                              symbol_name ? symbol_name : "b5_module_entry",
                              out_ret);
}

BOOST_CORE_API int32_t boost_self_host_bootstrap(const char* self_compiler_bsm_utf8,
                                                 const char* work_dir_utf8,
                                                 char* out_report,
                                                 size_t report_cap) {
  if (!self_compiler_bsm_utf8 || !work_dir_utf8) { return BOOST_ERR_ARG; }

  const auto work = std::filesystem::path(Utf8ToWide(work_dir_utf8));
  const auto stage1_dir = work / L"stage1";
  const auto stage2_dir = work / L"stage2";
  std::error_code ec;
  std::filesystem::create_directories(stage1_dir, ec);
  std::filesystem::create_directories(stage2_dir, ec);

  // Stage 1: Host derleyici `self_compiler.bsm` dosyasını değerlendirip stage1 çıktıları üretir.
  const std::string stage1_bib = WideToUtf8((stage1_dir / L"self_compiler.bib").wstring());
  const std::string stage2_bib = WideToUtf8((stage2_dir / L"self_compiler.bib").wstring());
  const std::string stage1_dll = WideToUtf8((stage1_dir / L"self_compiler.dll").wstring());
  const std::string stage1_exe = WideToUtf8((stage1_dir / L"self_compiler.exe").wstring());

  char eval_out[4096]{};
  char eval_err[1024]{};
  if (boost_eval_file(self_compiler_bsm_utf8, "", eval_out, sizeof(eval_out), eval_err, sizeof(eval_err)) != BOOST_OK) {
    CopyToCBuffer(out_report, report_cap, std::string("Self-Host eval hatasi: ") + eval_err);
    return BOOST_ERR_RUNTIME;
  }

  char rep[512]{};
  if (boost_compile_target(self_compiler_bsm_utf8, BOOST_TARGET_BIB, stage1_bib.c_str(), rep, sizeof(rep)) != BOOST_OK ||
      boost_compile_target(self_compiler_bsm_utf8, BOOST_TARGET_DLL, stage1_dll.c_str(), rep, sizeof(rep)) != BOOST_OK ||
      boost_compile_target(self_compiler_bsm_utf8, BOOST_TARGET_EXE, stage1_exe.c_str(), rep, sizeof(rep)) != BOOST_OK) {
    CopyToCBuffer(out_report, report_cap, std::string("Self-Host Stage 1 derleme hatasi: ") + rep);
    return BOOST_ERR_RUNTIME;
  }

  // Stage 2: Boost/Lua VM içinden `boost_compile` çağrısıyla aynı kaynak tekrar derlenir.
  auto escape_path = [](const std::string& p) {
    std::string out;
    for (char c : p) { out.push_back(c == '\\' ? '/' : c); }
    return out;
  };
  const std::string stage2_script =
      "local rc = boost_compile(\"" + escape_path(self_compiler_bsm_utf8) + "\", \"bib\", \"" +
      escape_path(stage2_bib) + "\")\nassert(rc == 0, \"Stage 2 derleme\")\n";
  char s2_out[512]{};
  char s2_err[512]{};
  if (boost_eval_source(stage2_script.c_str(), "", s2_out, sizeof(s2_out), s2_err, sizeof(s2_err)) != BOOST_OK) {
    CopyToCBuffer(out_report, report_cap, std::string("Self-Host Stage 2 hatasi: ") + s2_err);
    return BOOST_ERR_RUNTIME;
  }

  char sha1[65]{};
  char sha2[65]{};
  if (boost_sha256_file_hex(stage1_bib.c_str(), sha1) != BOOST_OK ||
      boost_sha256_file_hex(stage2_bib.c_str(), sha2) != BOOST_OK ||
      std::strcmp(sha1, sha2) != 0) {
    CopyToCBuffer(out_report, report_cap, "Self-Host determinizm hatasi: Stage 1 ve Stage 2 SHA-256 uyusmadi.");
    return BOOST_ERR_CHECKSUM;
  }

  std::ostringstream oss;
  oss << "SELF-HOST BOOTSTRAP OK (Stage 1 == Stage 2)\n"
      << "  Stage1/Stage2 BIB SHA-256: " << sha1 << "\n"
      << "  Stage1 DLL: " << stage1_dll << "\n"
      << "  Stage1 EXE: " << stage1_exe << "\n"
      << "  Eval Ciktisi:\n" << eval_out;
  CopyToCBuffer(out_report, report_cap, oss.str());
  return BOOST_OK;
}

} // extern "C"
