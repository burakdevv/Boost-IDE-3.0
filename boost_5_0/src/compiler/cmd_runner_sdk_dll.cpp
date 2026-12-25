/**
 * @file    cmd_runner_sdk_dll.cpp
 * @module  Compiler.SDK
 * @purpose compiler.dll, machinecompile.dll, bib.dll, exe.dll, dll.dll ve
 *          compiler-cmd-runner.dll katmanlarini orkestre eden ust duzey derleme hatti (pipeline).
 */

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "b5_api.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

namespace {

std::filesystem::path utf8_to_path(const char* s) {
  if (!s || !*s) { return {}; }
  const int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, nullptr, 0);
  if (n <= 1) { return {}; }
  std::wstring w(static_cast<size_t>(n - 1), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, s, -1, w.data(), n);
  return std::filesystem::path(w);
}

std::string path_to_utf8(const std::filesystem::path& p) {
  const std::wstring w = p.wstring();
  if (w.empty()) { return {}; }
  const int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, nullptr, 0, nullptr, nullptr);
  if (n <= 1) { return {}; }
  std::string s(static_cast<size_t>(n - 1), '\0');
  WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, s.data(), n, nullptr, nullptr);
  return s;
}

bool read_text_file(const char* path_utf8, std::string& out) {
  std::ifstream ifs(utf8_to_path(path_utf8), std::ios::binary);
  if (!ifs) { return false; }
  std::ostringstream oss;
  oss << ifs.rdbuf();
  out = oss.str();
  return true;
}

void push_u16(std::vector<uint8_t>& buf, uint16_t v) {
  buf.push_back(static_cast<uint8_t>(v & 0xFF));
  buf.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
}

void push_i64(std::vector<uint8_t>& buf, int64_t v) {
  for (int i = 0; i < 8; ++i) {
    buf.push_back(static_cast<uint8_t>((static_cast<uint64_t>(v) >> (i * 8)) & 0xFF));
  }
}

std::vector<uint8_t> ir_to_bytecode(const std::string& ir) {
  std::vector<uint8_t> code;
  std::istringstream iss(ir);
  std::string line;
  while (std::getline(iss, line)) {
    if (line.empty() || line[0] == ';') { continue; }
    if (line.starts_with("SHOW \"")) {
      const size_t endq = line.rfind('"');
      const std::string msg = (endq > 6) ? line.substr(6, endq - 6) : "";
      code.push_back(static_cast<uint8_t>(B5_OP_SHOW));
      push_u16(code, static_cast<uint16_t>(msg.size()));
      code.insert(code.end(), msg.begin(), msg.end());
    } else if (line.starts_with("SET ")) {
      std::istringstream ls(line);
      std::string op, var_name;
      int64_t imm = 0;
      ls >> op >> var_name >> imm;
      code.push_back(static_cast<uint8_t>(B5_OP_SET));
      code.push_back(0u);
      push_i64(code, imm);
    }
  }
  code.push_back(static_cast<uint8_t>(B5_OP_HALT));
  return code;
}

} // namespace

extern "C" {

B5_CMDSDK_API int32_t b5_sdk_build_bib(const char* src_bst_utf8, const char* out_bib_utf8) {
  if (!src_bst_utf8 || !out_bib_utf8) {
    return B5_ERR_INVALID_ARG;
  }
  std::string src;
  if (!read_text_file(src_bst_utf8, src)) {
    return B5_ERR_IO;
  }
  std::string ir(65536, '\0');
  size_t ir_len = 0;
  const int32_t ir_rc = b5_comp_emit_ir(src.data(), src.size(), ir.data(), ir.size(), &ir_len);
  if (ir_rc != B5_OK) {
    return ir_rc;
  }
  ir.resize(ir_len);
  const auto bc = ir_to_bytecode(ir);
  const std::string stem = path_to_utf8(utf8_to_path(out_bib_utf8).stem());
  return b5_bib_write_file(out_bib_utf8, stem.c_str(), bc.data(), bc.size(), ir.data(), ir.size());
}

B5_CMDSDK_API int32_t b5_sdk_build_exe(const char* src_bst_utf8, const char* out_exe_utf8) {
  if (!src_bst_utf8 || !out_exe_utf8) {
    return B5_ERR_INVALID_ARG;
  }
  std::string src;
  if (!read_text_file(src_bst_utf8, src)) {
    return B5_ERR_IO;
  }
  B5CompileStats stats{};
  b5_comp_analyze(src.data(), src.size(), &stats);
  const int32_t rc = b5_exe_emit_pe64(out_exe_utf8, stats.error_count == 0 ? 0u : 1u, 3u);
  if (rc != B5_OK) { return rc; }
  B5Pe64Check chk{};
  return b5_exe_verify_pe64(out_exe_utf8, &chk);
}

B5_CMDSDK_API int32_t b5_sdk_build_dll(const char* src_bst_utf8, const char* out_dll_utf8) {
  if (!src_bst_utf8 || !out_dll_utf8) {
    return B5_ERR_INVALID_ARG;
  }
  std::string src;
  if (!read_text_file(src_bst_utf8, src)) {
    return B5_ERR_IO;
  }
  const std::string fname = path_to_utf8(utf8_to_path(out_dll_utf8).filename());
  const int32_t rc = b5_dll_emit_pe64(out_dll_utf8, fname.c_str(), "b5_module_entry");
  if (rc != B5_OK) { return rc; }
  B5Pe64Check chk{};
  return b5_dll_verify_pe64(out_dll_utf8, &chk);
}

B5_CMDSDK_API int32_t b5_sdk_build_all(const char* src_bst_utf8, const char* out_dir_utf8) {
  if (!src_bst_utf8 || !out_dir_utf8) {
    return B5_ERR_INVALID_ARG;
  }
  const auto out_dir = utf8_to_path(out_dir_utf8);
  std::error_code ec;
  std::filesystem::create_directories(out_dir, ec);
  const std::string stem = path_to_utf8(utf8_to_path(src_bst_utf8).stem());

  const std::string p_bib = path_to_utf8(out_dir / (stem + ".bib"));
  const std::string p_exe = path_to_utf8(out_dir / (stem + ".exe"));
  const std::string p_dll = path_to_utf8(out_dir / (stem + ".dll"));

  int32_t rc = b5_sdk_build_bib(src_bst_utf8, p_bib.c_str());
  if (rc != B5_OK) { return rc; }
  rc = b5_sdk_build_exe(src_bst_utf8, p_exe.c_str());
  if (rc != B5_OK) { return rc; }
  return b5_sdk_build_dll(src_bst_utf8, p_dll.c_str());
}

B5_CMDSDK_API int32_t b5_sdk_verify_stack(B5SdkStackReport* out_report) {
  if (!out_report) {
    return B5_ERR_INVALID_ARG;
  }
  std::memset(out_report, 0, sizeof(*out_report));
  out_report->total_count = 4u;

  uint32_t ok = 0;
  const char* sample = "set x = 42\nshow \"Boost 5.0 OK\"\n";
  B5CompileStats st{};
  if (b5_comp_analyze(sample, std::strlen(sample), &st) == B5_OK) { ++ok; }

  char bits[128]{};
  size_t blen = 0;
  const uint8_t raw[4] = { 'B', '5', '0', '0' };
  if (b5_mc_encode_zero_unit(raw, 4, bits, sizeof(bits), &blen) == B5_OK && blen == 32) { ++ok; }

  uint8_t stub[32]{};
  size_t slen = 0;
  if (b5_mc_emit_bcfmlzu_stub("entry", 0, stub, sizeof(stub), &slen) == B5_OK && slen == 22) { ++ok; }

  char out[128]{};
  char err[128]{};
  B5CmdResult cr{};
  if (b5_cmd_run_shell("echo B5_CMD_OK", nullptr, 5000, out, sizeof(out), err, sizeof(err), &cr) == B5_OK &&
      cr.exit_code == 0 && std::strstr(out, "B5_CMD_OK") != nullptr) {
    ++ok;
  }

  out_report->ok_count = ok;
  std::snprintf(out_report->summary, sizeof(out_report->summary),
                "sdk_stack=%u/%u (compiler, zero-unit, bcfmlzu, cmd-runner)", ok, out_report->total_count);
  return ok == out_report->total_count ? B5_OK : B5_ERR_RUNTIME;
}

} // extern "C"
