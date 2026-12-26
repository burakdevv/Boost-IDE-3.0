#pragma once
/**
 * @file    core_api.h
 * @module  Boost.Core.ABI
 * @purpose `boost_core.dll` için sabit boyutlu tipler ve C ABI (`extern "C"`)
 *          sözleşmesi. STL veya C++ istisnası DLL sınırından asla geçirilmez.
 */

#include <stddef.h>
#include <stdint.h>
#include "boost/export.hpp"

#ifdef __cplusplus
extern "C" {
#endif

/* Standart durum ve hata kodları */
#define BOOST_OK            0
#define BOOST_ERR_ARG      -1
#define BOOST_ERR_IO       -2
#define BOOST_ERR_FORMAT   -3
#define BOOST_ERR_SYNTAX   -4
#define BOOST_ERR_RUNTIME  -5
#define BOOST_ERR_CRYPTO   -6
#define BOOST_ERR_HTTP     -7
#define BOOST_ERR_BUFFER   -8
#define BOOST_ERR_CHECKSUM -9

/* Desteklenen derleme hedefleri (1: EXE, 2: DLL, 3: BIB, 4: MCHB, 5: BOOST) */
typedef enum BoostTargetKind {
  BOOST_TARGET_EXE   = 1,
  BOOST_TARGET_DLL   = 2,
  BOOST_TARGET_BIB   = 3,
  BOOST_TARGET_MCHB  = 4,
  BOOST_TARGET_BOOST = 5
} BoostTargetKind;

/* PE64 (.exe / .dll) doğrulama özeti */
typedef struct BoostPe64Info {
  uint32_t valid;
  uint32_t is_dll;
  uint32_t section_count;
  uint32_t entry_rva;
  uint64_t file_size;
  char     sha256_hex[65];
} BoostPe64Info;

/* BOOSTBIB2 (.bib) doğrulama özeti */
typedef struct BoostBibInfo {
  char     magic[10];
  uint32_t version;
  uint64_t crc64;
  uint64_t payload_size;
  uint64_t machine_size;
  char     name[64];
  char     sha256_hex[65];
  uint32_t verified;
} BoostBibInfo;

/* B5MCHB01 (.mchb) konteyner doğrulama özeti */
typedef struct BoostMchbInfo {
  char     magic[9];
  uint32_t version;
  uint32_t entry_count;
  uint32_t setting_count;
  uint64_t crc64;
  char     name[64];
  char     entry_symbol[64];
  char     sha256_hex[65];
  uint32_t verified;
} BoostMchbInfo;

/* BOOSTUI1 (.boost) ikili tasarım doğrulama özeti */
typedef struct BoostUiInfo {
  char     magic[9];
  uint32_t version;
  uint32_t node_count;
  uint32_t screen_w;
  uint32_t screen_h;
  char     screen_name[64];
  char     sha256_hex[65];
  uint32_t verified;
} BoostUiInfo;

/* HTTP yanıt meta verisi */
typedef struct BoostHttpResponseInfo {
  int32_t  status_code;
  uint64_t body_bytes;
} BoostHttpResponseInfo;

/* Sürüm ve bilgi */
BOOST_CORE_API const char* boost_core_version(void);

/* Kripto ve bütünlük */
BOOST_CORE_API int32_t boost_sha256_hex(const uint8_t* data, size_t len, char out_hex[65]);
BOOST_CORE_API int32_t boost_sha256_file_hex(const char* path_utf8, char out_hex[65]);
BOOST_CORE_API uint32_t boost_crc32(const uint8_t* data, size_t len);
BOOST_CORE_API uint64_t boost_crc64(const uint8_t* data, size_t len);

/* Yerel WinHTTP istemcisi (HTTPS dahil, sıfır harici bağımlılık) */
BOOST_CORE_API int32_t boost_http_request(const char* method_utf8,
                                          const char* url_utf8,
                                          const char* body_utf8,
                                          const char* content_type_utf8,
                                          uint32_t timeout_ms,
                                          char* out_body,
                                          size_t out_cap,
                                          BoostHttpResponseInfo* out_info);

/* Lua mantığında Boost betik değerlendirme (.bst / .bs / .bsm / REPL satırı) */
BOOST_CORE_API int32_t boost_eval_source(const char* source_utf8,
                                         const char* packages_dir_utf8,
                                         char* out_buf,
                                         size_t out_cap,
                                         char* err_buf,
                                         size_t err_cap);

BOOST_CORE_API int32_t boost_eval_file(const char* src_path_utf8,
                                       const char* packages_dir_utf8,
                                       char* out_buf,
                                       size_t out_cap,
                                       char* err_buf,
                                       size_t err_cap);

/* IR ve C++20 kod üretimi */
BOOST_CORE_API int32_t boost_emit_ir_file(const char* src_path_utf8,
                                          char* out_ir,
                                          size_t out_cap);

BOOST_CORE_API int32_t boost_emit_cpp_file(const char* src_path_utf8,
                                           char* out_cpp,
                                           size_t out_cap);

/* 5 Derleme Hedefi: EXE, DLL, BIB, MCHB, BOOST */
BOOST_CORE_API int32_t boost_compile_target(const char* src_path_utf8,
                                            int32_t target_kind,
                                            const char* out_path_utf8,
                                            char* out_report,
                                            size_t report_cap);

/* İkili doğrulayıcılar ve BIB/DLL çalıştırıcıları */
BOOST_CORE_API int32_t boost_verify_pe64(const char* path_utf8, BoostPe64Info* out_info);
BOOST_CORE_API int32_t boost_verify_bib(const char* path_utf8, BoostBibInfo* out_info);
BOOST_CORE_API int32_t boost_verify_mchb(const char* path_utf8, BoostMchbInfo* out_info);
BOOST_CORE_API int32_t boost_verify_boost_ui(const char* path_utf8, BoostUiInfo* out_info);

BOOST_CORE_API int32_t boost_run_bib_file(const char* bib_path_utf8,
                                          char* out_buf,
                                          size_t out_cap);

BOOST_CORE_API int32_t boost_invoke_dll_entry(const char* dll_path_utf8,
                                              const char* symbol_name,
                                              int32_t* out_ret);

/* Kendi kendini derleme (Stage 1 -> Stage 2 deterministik bootstrap) */
BOOST_CORE_API int32_t boost_self_host_bootstrap(const char* self_compiler_bsm_utf8,
                                                 const char* work_dir_utf8,
                                                 char* out_report,
                                                 size_t report_cap);

#ifdef __cplusplus
}
#endif
