/**
 * @file    bibrun_dll.cpp
 * @module  Runtime.BibRun
 * @purpose BOOSTBIB2 yukleyici ve bayt kodu sanal makinesi (VM).
 *          Desteklenen opcodelar: SHOW, SET, ADD, SUB, MUL, HALT.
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
#include <cstring>
#include <vector>

namespace {

uint16_t read_u16(const uint8_t* p) noexcept {
  return static_cast<uint16_t>(p[0] | (static_cast<uint16_t>(p[1]) << 8));
}

int64_t read_i64(const uint8_t* p) noexcept {
  uint64_t v = 0;
  for (int i = 0; i < 8; ++i) {
    v |= static_cast<uint64_t>(p[i]) << (i * 8);
  }
  return static_cast<int64_t>(v);
}

} // namespace

extern "C" {

B5_BIBRUN_API int32_t b5_bibrun_exec_buffer(const uint8_t* bytecode, size_t len, B5VmResult* out_res) {
  if (!bytecode || !out_res) {
    return B5_ERR_INVALID_ARG;
  }
  std::memset(out_res, 0, sizeof(*out_res));
  out_res->crc64 = b5_mc_crc64(bytecode, len);
  b5_sec_sha256_hex(bytecode, len, out_res->sha256_hex);

  constexpr uint32_t kMaxSteps = 65536u;
  size_t ip = 0;
  while (ip < len && out_res->steps_executed < kMaxSteps) {
    const uint8_t op = bytecode[ip++];
    ++out_res->steps_executed;

    switch (op) {
      case B5_OP_HALT:
        out_res->halted_cleanly = 1u;
        return B5_OK;

      case B5_OP_SHOW: {
        if (ip + 2 > len) { return B5_ERR_FORMAT; }
        const uint16_t slen = read_u16(bytecode + ip);
        ip += 2;
        if (ip + slen > len) { return B5_ERR_FORMAT; }
        const size_t copy_n = slen < sizeof(out_res->last_output) - 1 ? slen : sizeof(out_res->last_output) - 1;
        std::memcpy(out_res->last_output, bytecode + ip, copy_n);
        out_res->last_output[copy_n] = '\0';
        ++out_res->show_count;
        ip += slen;
        break;
      }

      case B5_OP_SET: {
        if (ip + 9 > len) { return B5_ERR_FORMAT; }
        const uint8_t reg = bytecode[ip++];
        const int64_t val = read_i64(bytecode + ip);
        ip += 8;
        if (reg >= 16) { return B5_ERR_FORMAT; }
        out_res->regs[reg] = val;
        break;
      }

      case B5_OP_ADD:
      case B5_OP_SUB:
      case B5_OP_MUL: {
        if (ip + 3 > len) { return B5_ERR_FORMAT; }
        const uint8_t dst = bytecode[ip++];
        const uint8_t lhs = bytecode[ip++];
        const uint8_t rhs = bytecode[ip++];
        if (dst >= 16 || lhs >= 16 || rhs >= 16) { return B5_ERR_FORMAT; }
        if (op == B5_OP_ADD) {
          out_res->regs[dst] = out_res->regs[lhs] + out_res->regs[rhs];
        } else if (op == B5_OP_SUB) {
          out_res->regs[dst] = out_res->regs[lhs] - out_res->regs[rhs];
        } else {
          out_res->regs[dst] = out_res->regs[lhs] * out_res->regs[rhs];
        }
        break;
      }

      default:
        return B5_ERR_FORMAT;
    }
  }
  return out_res->halted_cleanly ? B5_OK : B5_ERR_RUNTIME;
}

B5_BIBRUN_API int32_t b5_bibrun_exec_file(const char* bib_path_utf8, B5VmResult* out_res) {
  return b5_bibrun_verify_and_run(bib_path_utf8, out_res);
}

B5_BIBRUN_API int32_t b5_bibrun_verify_and_run(const char* bib_path_utf8, B5VmResult* out_res) {
  if (!bib_path_utf8 || !out_res) {
    return B5_ERR_INVALID_ARG;
  }
  B5BibHeaderInfo info{};
  const int32_t vrc = b5_bib_verify_file(bib_path_utf8, &info);
  if (vrc != B5_OK || info.verified == 0u) {
    return vrc != B5_OK ? vrc : B5_ERR_CHECKSUM;
  }
  std::vector<uint8_t> bc(static_cast<size_t>(info.payload_size));
  size_t read_len = 0;
  const int32_t rrc = b5_bib_read_payload(bib_path_utf8, bc.data(), bc.size(), &read_len, &info);
  if (rrc != B5_OK) {
    return rrc;
  }
  const int32_t erc = b5_bibrun_exec_buffer(bc.data(), read_len, out_res);
  // Konteyner duzeyindeki CRC64/SHA256 degerlerini raporda koru.
  out_res->crc64 = info.crc64;
  std::memcpy(out_res->sha256_hex, info.sha256_hex, 65);
  return erc;
}

} // extern "C"
