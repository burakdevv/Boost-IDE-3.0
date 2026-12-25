#pragma once
/**
 * @file    b5_api.h
 * @module  Boost5.ABI
 * @purpose Boost 5.0 ekosistemindeki tum 26 DLL icin ortak export makrosu (B5_API)
 *          ve temiz C-ABI sozlesmelerini tek merkezde tanimlar.
 * @note    Bu baslik yalnizca sabit boyutlu C tipleri, opak tutamaclar (opaque handle)
 *          ve extern "C" fonksiyon bildirimleri icerir; STL veya C++ exception gecmez.
 */

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ============================================================================
 * 0. Ortak Disa Aktarma (Export / Import) Makrolari
 * ============================================================================ */

#if defined(_WIN32) || defined(__CYGWIN__)
  #if defined(B5_STATIC)
    #define B5_API
    #define B5_EXPORT_TAG
    #define B5_IMPORT_TAG
  #else
    #define B5_EXPORT_TAG __declspec(dllexport)
    #define B5_IMPORT_TAG __declspec(dllimport)
    #if defined(B5_EXPORTS)
      #define B5_API __declspec(dllexport)
    #else
      #define B5_API __declspec(dllimport)
    #endif
  #endif
#elif defined(__GNUC__) || defined(__clang__)
  #define B5_EXPORT_TAG __attribute__((visibility("default")))
  #define B5_IMPORT_TAG
  #define B5_API __attribute__((visibility("default")))
#else
  #define B5_EXPORT_TAG
  #define B5_IMPORT_TAG
  #define B5_API
#endif

/* Her DLL kendi hedefini derlerken yalnizca kendi B5_MOD_* makrosunu tanimlar;
 * boylece DLL-ler birbirini baglarken (inter-DLL link) import/export cakismasi olmaz. */
#if defined(B5_MOD_MEMORY)
  #define B5_MEMORY_API B5_EXPORT_TAG
#else
  #define B5_MEMORY_API B5_IMPORT_TAG
#endif
#if defined(B5_MOD_ARCH32)
  #define B5_ARCH32_API B5_EXPORT_TAG
#else
  #define B5_ARCH32_API B5_IMPORT_TAG
#endif
#if defined(B5_MOD_ARCH64)
  #define B5_ARCH64_API B5_EXPORT_TAG
#else
  #define B5_ARCH64_API B5_IMPORT_TAG
#endif
#if defined(B5_MOD_SECURITY)
  #define B5_SECURITY_API B5_EXPORT_TAG
#else
  #define B5_SECURITY_API B5_IMPORT_TAG
#endif
#if defined(B5_MOD_BOOST)
  #define B5_BOOST_API B5_EXPORT_TAG
#else
  #define B5_BOOST_API B5_IMPORT_TAG
#endif
#if defined(B5_MOD_CODESBOOST)
  #define B5_CODESBOOST_API B5_EXPORT_TAG
#else
  #define B5_CODESBOOST_API B5_IMPORT_TAG
#endif
#if defined(B5_MOD_FIBER)
  #define B5_FIBER_API B5_EXPORT_TAG
#else
  #define B5_FIBER_API B5_IMPORT_TAG
#endif
#if defined(B5_MOD_COMPILER)
  #define B5_COMPILER_API B5_EXPORT_TAG
#else
  #define B5_COMPILER_API B5_IMPORT_TAG
#endif
#if defined(B5_MOD_MACHINECOMPILE)
  #define B5_MACHINECOMPILE_API B5_EXPORT_TAG
#else
  #define B5_MACHINECOMPILE_API B5_IMPORT_TAG
#endif
#if defined(B5_MOD_BIB)
  #define B5_BIB_API B5_EXPORT_TAG
#else
  #define B5_BIB_API B5_IMPORT_TAG
#endif
#if defined(B5_MOD_EXE)
  #define B5_EXE_API B5_EXPORT_TAG
#else
  #define B5_EXE_API B5_IMPORT_TAG
#endif
#if defined(B5_MOD_DLL)
  #define B5_DLL_API B5_EXPORT_TAG
#else
  #define B5_DLL_API B5_IMPORT_TAG
#endif
#if defined(B5_MOD_CMD_RUNNER)
  #define B5_CMDRUN_API B5_EXPORT_TAG
#else
  #define B5_CMDRUN_API B5_IMPORT_TAG
#endif
#if defined(B5_MOD_CMD_RUNNER_SDK)
  #define B5_CMDSDK_API B5_EXPORT_TAG
#else
  #define B5_CMDSDK_API B5_IMPORT_TAG
#endif
#if defined(B5_MOD_DLLRUN)
  #define B5_DLLRUN_API B5_EXPORT_TAG
#else
  #define B5_DLLRUN_API B5_IMPORT_TAG
#endif
#if defined(B5_MOD_BIBRUN)
  #define B5_BIBRUN_API B5_EXPORT_TAG
#else
  #define B5_BIBRUN_API B5_IMPORT_TAG
#endif
#if defined(B5_MOD_BOOSTRUN)
  #define B5_BOOSTRUN_API B5_EXPORT_TAG
#else
  #define B5_BOOSTRUN_API B5_IMPORT_TAG
#endif
#if defined(B5_MOD_PHYSICS)
  #define B5_PHYSICS_API B5_EXPORT_TAG
#else
  #define B5_PHYSICS_API B5_IMPORT_TAG
#endif
#if defined(B5_MOD_FW3D2D)
  #define B5_FW3D2D_API B5_EXPORT_TAG
#else
  #define B5_FW3D2D_API B5_IMPORT_TAG
#endif
#if defined(B5_MOD_ASSETS2D)
  #define B5_ASSETS2D_API B5_EXPORT_TAG
#else
  #define B5_ASSETS2D_API B5_IMPORT_TAG
#endif
#if defined(B5_MOD_ASSETSVIDEO)
  #define B5_ASSETSVIDEO_API B5_EXPORT_TAG
#else
  #define B5_ASSETSVIDEO_API B5_IMPORT_TAG
#endif
#if defined(B5_MOD_NET)
  #define B5_NET_API B5_EXPORT_TAG
#else
  #define B5_NET_API B5_IMPORT_TAG
#endif
#if defined(B5_MOD_PACKS)
  #define B5_PACKS_API B5_EXPORT_TAG
#else
  #define B5_PACKS_API B5_IMPORT_TAG
#endif
#if defined(B5_MOD_TR_TR)
  #define B5_TR_API B5_EXPORT_TAG
#else
  #define B5_TR_API B5_IMPORT_TAG
#endif
#if defined(B5_MOD_EN_EN)
  #define B5_EN_API B5_EXPORT_TAG
#else
  #define B5_EN_API B5_IMPORT_TAG
#endif
#if defined(B5_MOD_LANGS)
  #define B5_LANGS_API B5_EXPORT_TAG
#else
  #define B5_LANGS_API B5_IMPORT_TAG
#endif

/* Ortak durum kodlari (status codes) */
enum B5Status {
  B5_OK                 = 0,
  B5_ERR_INVALID_ARG    = -1,
  B5_ERR_OUT_OF_MEMORY  = -2,
  B5_ERR_BUFFER_SMALL   = -3,
  B5_ERR_IO             = -4,
  B5_ERR_FORMAT         = -5,
  B5_ERR_CHECKSUM       = -6,
  B5_ERR_NOT_FOUND      = -7,
  B5_ERR_CRYPTO         = -8,
  B5_ERR_NETWORK        = -9,
  B5_ERR_PROCESS        = -10,
  B5_ERR_RUNTIME        = -11,
  B5_ERR_UNSUPPORTED    = -12
};

#define B5_VERSION_STRING "5.0.0"
#define B5_VERSION_MAJOR  5
#define B5_VERSION_MINOR  0
#define B5_VERSION_PATCH  0

/* ============================================================================
 * 1. memory.dll — Arena allocator, fixed-slot pool, atomic live-bytes & leak counter
 * ============================================================================ */
typedef struct B5Arena* B5ArenaHandle;
typedef struct B5Pool*  B5PoolHandle;

typedef struct B5MemoryStats {
  uint64_t live_bytes;
  uint64_t peak_bytes;
  uint64_t total_allocs;
  uint64_t total_frees;
  int64_t  live_allocs;
} B5MemoryStats;

B5_MEMORY_API B5ArenaHandle b5_arena_create(size_t capacity_bytes);
B5_MEMORY_API void*         b5_arena_alloc(B5ArenaHandle arena, size_t size, size_t alignment);
B5_MEMORY_API void          b5_arena_reset(B5ArenaHandle arena);
B5_MEMORY_API size_t        b5_arena_used(B5ArenaHandle arena);
B5_MEMORY_API size_t        b5_arena_capacity(B5ArenaHandle arena);
B5_MEMORY_API void          b5_arena_destroy(B5ArenaHandle arena);

B5_MEMORY_API B5PoolHandle  b5_pool_create(size_t slot_size, uint32_t slot_count);
B5_MEMORY_API void*         b5_pool_alloc(B5PoolHandle pool, uint32_t* out_index);
B5_MEMORY_API int32_t       b5_pool_free(B5PoolHandle pool, uint32_t index);
B5_MEMORY_API uint32_t      b5_pool_used_count(B5PoolHandle pool);
B5_MEMORY_API uint32_t      b5_pool_capacity(B5PoolHandle pool);
B5_MEMORY_API void          b5_pool_destroy(B5PoolHandle pool);

B5_MEMORY_API void*         b5_mem_alloc(size_t size, size_t alignment);
B5_MEMORY_API void          b5_mem_free(void* ptr);
B5_MEMORY_API void          b5_mem_get_stats(B5MemoryStats* out_stats);
B5_MEMORY_API int64_t       b5_mem_leak_count(void);

/* ============================================================================
 * 2. 32.dll — 32-bit compatibility descriptors, endian swap, bitops, CRC32 IEEE
 * ============================================================================ */
typedef struct B5Arch32Desc {
  uint32_t pointer_size;
  uint32_t word_bits;
  uint32_t endian_little;
  uint32_t alignment_default;
  uint32_t max_addressable_mb;
  char     abi_name[32];
} B5Arch32Desc;

B5_ARCH32_API int32_t  b5_arch32_get_desc(B5Arch32Desc* out_desc);
B5_ARCH32_API uint16_t b5_arch32_bswap16(uint16_t v);
B5_ARCH32_API uint32_t b5_arch32_bswap32(uint32_t v);
B5_ARCH32_API uint32_t b5_arch32_rotl32(uint32_t v, uint32_t shift);
B5_ARCH32_API uint32_t b5_arch32_rotr32(uint32_t v, uint32_t shift);
B5_ARCH32_API uint32_t b5_arch32_popcnt32(uint32_t v);
B5_ARCH32_API uint32_t b5_arch32_clz32(uint32_t v);
B5_ARCH32_API uint32_t b5_arch32_ctz32(uint32_t v);
B5_ARCH32_API uint32_t b5_arch32_align_up(uint32_t v, uint32_t alignment);
B5_ARCH32_API uint32_t b5_arch32_crc32(const uint8_t* data, size_t len);
B5_ARCH32_API uint32_t b5_arch32_crc32_update(uint32_t seed, const uint8_t* data, size_t len);

/* ============================================================================
 * 3. 64.dll — x86_64 CPUID AVX2/SSE4.2 detection, CRC64-ECMA, aligned math
 * ============================================================================ */
typedef struct B5CpuFeatures {
  uint32_t has_sse42;
  uint32_t has_avx;
  uint32_t has_avx2;
  uint32_t has_fma3;
  uint32_t has_bmi2;
  uint32_t has_popcnt;
  uint32_t has_avx512f;
  uint32_t logical_threads;
  char     vendor[16];
  char     brand[64];
} B5CpuFeatures;

B5_ARCH64_API int32_t  b5_arch64_detect_cpu(B5CpuFeatures* out_features);
B5_ARCH64_API uint64_t b5_arch64_bswap64(uint64_t v);
B5_ARCH64_API uint64_t b5_arch64_rotl64(uint64_t v, uint32_t shift);
B5_ARCH64_API uint64_t b5_arch64_rotr64(uint64_t v, uint32_t shift);
B5_ARCH64_API uint64_t b5_arch64_popcnt64(uint64_t v);
B5_ARCH64_API uint64_t b5_arch64_align_up64(uint64_t v, uint64_t alignment);
B5_ARCH64_API uint64_t b5_arch64_crc64_ecma(const uint8_t* data, size_t len);
B5_ARCH64_API uint64_t b5_arch64_crc64_update(uint64_t seed, const uint8_t* data, size_t len);
B5_ARCH64_API int32_t  b5_arch64_vec_add_f32(const float* a, const float* b, float* out, size_t count);
B5_ARCH64_API float    b5_arch64_vec_dot_f32(const float* a, const float* b, size_t count);
B5_ARCH64_API uint64_t b5_arch64_recommended_workers(void);

/* ============================================================================
 * 4. boostsecurity.dll — Windows CNG SHA-256, HMAC-SHA256, PBKDF2, CSPRNG, PE64
 * ============================================================================ */
typedef struct B5Pe64Check {
  uint32_t is_valid_pe64;
  uint32_t is_dll;
  uint16_t machine;
  uint16_t section_count;
  uint32_t entry_rva;
  uint64_t image_base;
  double   entropy;
  uint32_t high_entropy_flag;
} B5Pe64Check;

B5_SECURITY_API int32_t b5_sec_sha256(const uint8_t* data, size_t len, uint8_t out_hash[32]);
B5_SECURITY_API int32_t b5_sec_sha256_hex(const uint8_t* data, size_t len, char out_hex[65]);
B5_SECURITY_API int32_t b5_sec_sha256_file(const char* path_utf8, char out_hex[65]);
B5_SECURITY_API int32_t b5_sec_hmac_sha256(const uint8_t* key, size_t key_len,
                                           const uint8_t* data, size_t data_len,
                                           uint8_t out_mac[32]);
B5_SECURITY_API int32_t b5_sec_pbkdf2_sha256(const uint8_t* password, size_t password_len,
                                             const uint8_t* salt, size_t salt_len,
                                             uint32_t iterations,
                                             uint8_t* out_key, size_t out_len);
B5_SECURITY_API int32_t b5_sec_csprng(uint8_t* out_buf, size_t len);
B5_SECURITY_API int32_t b5_sec_const_time_eq(const uint8_t* a, const uint8_t* b, size_t len);
B5_SECURITY_API double  b5_sec_shannon_entropy(const uint8_t* data, size_t len);
B5_SECURITY_API int32_t b5_sec_validate_pe64(const uint8_t* data, size_t len, B5Pe64Check* out_info);

/* ============================================================================
 * 5. boost.dll — Core runtime, UTF-8/16, string builder, dict store, logging
 * ============================================================================ */
typedef struct B5StringBuilder* B5StrBufHandle;
typedef struct B5Dict*          B5DictHandle;

B5_BOOST_API const char*    b5_boost_version(void);
B5_BOOST_API int32_t        b5_boost_init(void);
B5_BOOST_API void           b5_boost_shutdown(void);
B5_BOOST_API int32_t        b5_boost_utf8_to_utf16(const char* utf8, wchar_t* out_w, size_t out_cap);
B5_BOOST_API int32_t        b5_boost_utf16_to_utf8(const wchar_t* utf16, char* out_u8, size_t out_cap);
B5_BOOST_API void           b5_boost_log(int32_t level, const char* tag, const char* message_utf8);
B5_BOOST_API uint64_t       b5_boost_qpc_ns(void);

B5_BOOST_API B5StrBufHandle b5_strbuf_create(size_t initial_cap);
B5_BOOST_API int32_t        b5_strbuf_append(B5StrBufHandle sb, const char* text);
B5_BOOST_API const char*    b5_strbuf_cstr(B5StrBufHandle sb);
B5_BOOST_API size_t         b5_strbuf_len(B5StrBufHandle sb);
B5_BOOST_API void           b5_strbuf_clear(B5StrBufHandle sb);
B5_BOOST_API void           b5_strbuf_destroy(B5StrBufHandle sb);

B5_BOOST_API B5DictHandle   b5_dict_create(void);
B5_BOOST_API int32_t        b5_dict_set(B5DictHandle dict, const char* key, const char* value);
B5_BOOST_API const char*    b5_dict_get(B5DictHandle dict, const char* key);
B5_BOOST_API int32_t        b5_dict_remove(B5DictHandle dict, const char* key);
B5_BOOST_API size_t         b5_dict_count(B5DictHandle dict);
B5_BOOST_API void           b5_dict_destroy(B5DictHandle dict);

/* ============================================================================
 * 6. codesboost.dll — Code registry, syntax tokenizer, outline symbol extractor
 * ============================================================================ */
typedef enum B5TokenKind {
  B5_TOK_NONE    = 0,
  B5_TOK_COMMAND = 1,
  B5_TOK_FN      = 2,
  B5_TOK_STR     = 3,
  B5_TOK_NUM     = 4,
  B5_TOK_COMMENT = 5,
  B5_TOK_UI      = 6,
  B5_TOK_SPECIAL = 7,
  B5_TOK_COLOR   = 8,
  B5_TOK_IDENT   = 9,
  B5_TOK_PUNCT   = 10
} B5TokenKind;

typedef struct B5SyntaxToken {
  uint32_t offset;
  uint32_t length;
  uint32_t line;
  uint32_t kind;
} B5SyntaxToken;

typedef struct B5OutlineSymbol {
  uint32_t line;
  char     kind[16];
  char     name[64];
} B5OutlineSymbol;

B5_CODESBOOST_API int32_t     b5_codes_tokenize(const char* source, size_t len,
                                                B5SyntaxToken* out_tokens, int32_t max_tokens);
B5_CODESBOOST_API int32_t     b5_codes_extract_outline(const char* source, size_t len,
                                                       B5OutlineSymbol* out_syms, int32_t max_syms);
B5_CODESBOOST_API int32_t     b5_codes_register_snippet(const char* name, const char* ext, const char* body);
B5_CODESBOOST_API const char* b5_codes_lookup_snippet(const char* name);
B5_CODESBOOST_API int32_t     b5_codes_is_boost_ext(const char* path_utf8);

/* ============================================================================
 * 7. fiber.dll — Cooperative Windows Fiber + safe thread-pool task scheduler
 * ============================================================================ */
typedef void (*B5FiberFn)(void* user_data);

typedef struct B5FiberPool* B5FiberPoolHandle;

B5_FIBER_API int32_t           b5_fiber_run_cooperative(uint32_t fiber_count,
                                                        B5FiberFn fn,
                                                        void** user_datas,
                                                        uint32_t steps_per_fiber);
B5_FIBER_API void              b5_fiber_yield(void);
B5_FIBER_API B5FiberPoolHandle b5_fiber_pool_create(uint32_t worker_count);
B5_FIBER_API int32_t           b5_fiber_pool_submit(B5FiberPoolHandle pool, B5FiberFn fn, void* user_data);
B5_FIBER_API void              b5_fiber_pool_wait_all(B5FiberPoolHandle pool);
B5_FIBER_API uint32_t          b5_fiber_pool_workers(B5FiberPoolHandle pool);
B5_FIBER_API uint64_t          b5_fiber_pool_completed_count(B5FiberPoolHandle pool);
B5_FIBER_API void              b5_fiber_pool_destroy(B5FiberPoolHandle pool);

/* ============================================================================
 * 8. compiler.dll — .bst/.bsd/.bsa lexer, AST summary, IR emitter, C++20 transpiler
 * ============================================================================ */
typedef struct B5CompileStats {
  uint32_t token_count;
  uint32_t stmt_count;
  uint32_t var_count;
  uint32_t show_count;
  uint32_t task_count;
  uint32_t ui_count;
  uint32_t error_count;
  char     first_error[160];
} B5CompileStats;

B5_COMPILER_API int32_t b5_comp_analyze(const char* source, size_t len, B5CompileStats* out_stats);
B5_COMPILER_API int32_t b5_comp_emit_ir(const char* source, size_t len,
                                        char* out_ir, size_t ir_cap, size_t* out_len);
B5_COMPILER_API int32_t b5_comp_transpile_cpp20(const char* source, size_t len,
                                                const char* module_name,
                                                char* out_cpp, size_t cpp_cap, size_t* out_len);

/* ============================================================================
 * 9. machinecompile.dll — Zero-Unit '0'/'1' bit-stream + BCFMLZU x86_64 stub
 * ============================================================================ */
typedef struct B5MachineUnit {
  uint64_t crc64;
  uint32_t raw_size;
  uint32_t bit_count;
  uint32_t x64_stub_size;
  uint32_t valid;
} B5MachineUnit;

B5_MACHINECOMPILE_API int32_t  b5_mc_encode_zero_unit(const uint8_t* data, size_t len,
                                                      char* out_bits, size_t bits_cap, size_t* out_bit_len);
B5_MACHINECOMPILE_API int32_t  b5_mc_decode_zero_unit(const char* bits, size_t bit_len,
                                                      uint8_t* out_data, size_t data_cap, size_t* out_len);
B5_MACHINECOMPILE_API int32_t  b5_mc_emit_bcfmlzu_stub(const char* entry_name,
                                                       uint32_t return_code,
                                                       uint8_t* out_code, size_t code_cap, size_t* out_len);
B5_MACHINECOMPILE_API uint64_t b5_mc_crc64(const uint8_t* data, size_t len);
B5_MACHINECOMPILE_API int32_t  b5_mc_verify_unit(const uint8_t* data, size_t len, uint64_t expected_crc64,
                                                 B5MachineUnit* out_info);

/* ============================================================================
 * 10. bib.dll — BOOSTBIB2 container writer, reader, CRC-64 & SHA-256 verifier
 * ============================================================================ */
typedef struct B5BibHeaderInfo {
  char     magic[10];
  uint32_t version;
  uint32_t flags;
  uint64_t crc64;
  uint64_t payload_size;
  uint64_t machine_size;
  char     name[64];
  char     sha256_hex[65];
  uint32_t verified;
} B5BibHeaderInfo;

B5_BIB_API int32_t b5_bib_write_file(const char* out_path_utf8,
                                     const char* name,
                                     const uint8_t* bytecode, size_t bytecode_len,
                                     const char* source_meta_utf8, size_t meta_len);
B5_BIB_API int32_t b5_bib_read_info(const char* path_utf8, B5BibHeaderInfo* out_info);
B5_BIB_API int32_t b5_bib_read_payload(const char* path_utf8,
                                       uint8_t* out_bytecode, size_t cap, size_t* out_len,
                                       B5BibHeaderInfo* out_info);
B5_BIB_API int32_t b5_bib_verify_file(const char* path_utf8, B5BibHeaderInfo* out_info);

/* ============================================================================
 * 11. exe.dll — Real PE64 .exe header/stub emitter & verifier
 * ============================================================================ */
B5_EXE_API int32_t b5_exe_emit_pe64(const char* out_path_utf8, uint32_t exit_code, uint32_t subsystem);
B5_EXE_API int32_t b5_exe_verify_pe64(const char* path_utf8, B5Pe64Check* out_info);

/* ============================================================================
 * 12. dll.dll — Real PE64 .dll header/export emitter & verifier
 * ============================================================================ */
B5_DLL_API int32_t b5_dll_emit_pe64(const char* out_path_utf8, const char* internal_name, const char* export_symbol);
B5_DLL_API int32_t b5_dll_verify_pe64(const char* path_utf8, B5Pe64Check* out_info);

/* ============================================================================
 * 13. compiler-cmd-runner.dll — Safe CreateProcessW CMD & Bash runner
 * ============================================================================ */
typedef struct B5CmdResult {
  int32_t  exit_code;
  uint32_t stdout_len;
  uint32_t stderr_len;
  uint32_t timed_out;
  uint64_t elapsed_ms;
} B5CmdResult;

B5_CMDRUN_API int32_t b5_cmd_run_shell(const char* command_utf8,
                                       const char* cwd_utf8,
                                       uint32_t timeout_ms,
                                       char* out_stdout, size_t stdout_cap,
                                       char* out_stderr, size_t stderr_cap,
                                       B5CmdResult* out_result);
B5_CMDRUN_API int32_t b5_cmd_run_bash(const char* command_utf8,
                                      const char* cwd_utf8,
                                      uint32_t timeout_ms,
                                      char* out_stdout, size_t stdout_cap,
                                      char* out_stderr, size_t stderr_cap,
                                      B5CmdResult* out_result);

/* ============================================================================
 * 14. cmd-runner-sdk.dll — High-level SDK build pipeline
 * ============================================================================ */
typedef struct B5SdkStackReport {
  uint32_t ok_count;
  uint32_t total_count;
  char     summary[512];
} B5SdkStackReport;

B5_CMDSDK_API int32_t b5_sdk_build_bib(const char* src_bst_utf8, const char* out_bib_utf8);
B5_CMDSDK_API int32_t b5_sdk_build_exe(const char* src_bst_utf8, const char* out_exe_utf8);
B5_CMDSDK_API int32_t b5_sdk_build_dll(const char* src_bst_utf8, const char* out_dll_utf8);
B5_CMDSDK_API int32_t b5_sdk_build_all(const char* src_bst_utf8, const char* out_dir_utf8);
B5_CMDSDK_API int32_t b5_sdk_verify_stack(B5SdkStackReport* out_report);

/* ============================================================================
 * 15. dllrun.dll — Dynamic LoadLibraryW / GetProcAddress loader & invoker
 * ============================================================================ */
typedef struct B5DynLib* B5DynLibHandle;

B5_DLLRUN_API B5DynLibHandle b5_dllrun_load(const char* path_utf8);
B5_DLLRUN_API void*          b5_dllrun_sym(B5DynLibHandle lib, const char* symbol_name);
B5_DLLRUN_API int32_t        b5_dllrun_call_i32_void(B5DynLibHandle lib, const char* symbol_name, int32_t* out_ret);
B5_DLLRUN_API int32_t        b5_dllrun_call_cstr_void(B5DynLibHandle lib, const char* symbol_name,
                                                      char* out_buf, size_t out_cap);
B5_DLLRUN_API void           b5_dllrun_unload(B5DynLibHandle lib);

/* ============================================================================
 * 16. bibrun.dll — BOOSTBIB2 loader & bytecode VM runner
 * ============================================================================ */
enum B5VmOpcode {
  B5_OP_HALT = 0x00,
  B5_OP_SHOW = 0x01, /* u16 str_len + utf8 bytes */
  B5_OP_SET  = 0x02, /* u8 reg (0..15) + i64 imm */
  B5_OP_ADD  = 0x03, /* u8 dst + u8 lhs + u8 rhs */
  B5_OP_SUB  = 0x04, /* u8 dst + u8 lhs + u8 rhs */
  B5_OP_MUL  = 0x05  /* u8 dst + u8 lhs + u8 rhs */
};

typedef struct B5VmResult {
  uint32_t steps_executed;
  uint32_t show_count;
  uint32_t halted_cleanly;
  int64_t  regs[16];
  uint64_t crc64;
  char     sha256_hex[65];
  char     last_output[512];
} B5VmResult;

B5_BIBRUN_API int32_t b5_bibrun_exec_buffer(const uint8_t* bytecode, size_t len, B5VmResult* out_res);
B5_BIBRUN_API int32_t b5_bibrun_exec_file(const char* bib_path_utf8, B5VmResult* out_res);
B5_BIBRUN_API int32_t b5_bibrun_verify_and_run(const char* bib_path_utf8, B5VmResult* out_res);

/* ============================================================================
 * 17. boostrun.dll — Unified Boost runtime orchestrator
 * ============================================================================ */
typedef struct B5RuntimeStatus {
  uint32_t initialized;
  uint32_t core_ok;
  uint32_t memory_ok;
  uint32_t security_ok;
  uint32_t bibrun_ok;
  uint32_t dllrun_ok;
  uint32_t fiber_ok;
  int64_t  live_leaks;
  char     version[32];
} B5RuntimeStatus;

B5_BOOSTRUN_API int32_t b5_runtime_start(void);
B5_BOOSTRUN_API int32_t b5_runtime_status(B5RuntimeStatus* out_status);
B5_BOOSTRUN_API int32_t b5_runtime_run_bib(const char* bib_path_utf8, B5VmResult* out_res);
B5_BOOSTRUN_API int32_t b5_runtime_stop(void);

/* ============================================================================
 * 18. boostide-physics.dll — 3D rigid-body & AABB/sphere raycast engine
 * ============================================================================ */
typedef struct B5Vec3 {
  float x;
  float y;
  float z;
} B5Vec3;

typedef struct B5Aabb {
  B5Vec3 min_pt;
  B5Vec3 max_pt;
} B5Aabb;

typedef struct B5RigidBody {
  uint32_t id;
  uint32_t is_static;
  B5Vec3   position;
  B5Vec3   velocity;
  B5Vec3   half_extents;
  float    mass;
  float    restitution;
} B5RigidBody;

typedef struct B5RayHit {
  uint32_t hit;
  uint32_t body_id;
  float    distance;
  B5Vec3   point;
  B5Vec3   normal;
} B5RayHit;

typedef struct B5PhysWorld* B5PhysWorldHandle;

B5_PHYSICS_API B5PhysWorldHandle b5_phys_create(float gravity_y, float ground_y);
B5_PHYSICS_API uint32_t          b5_phys_add_box(B5PhysWorldHandle world,
                                                 B5Vec3 pos, B5Vec3 half_extents,
                                                 float mass, float restitution, uint32_t is_static);
B5_PHYSICS_API int32_t           b5_phys_get_body(B5PhysWorldHandle world, uint32_t body_id, B5RigidBody* out_body);
B5_PHYSICS_API int32_t           b5_phys_apply_impulse(B5PhysWorldHandle world, uint32_t body_id, B5Vec3 impulse);
B5_PHYSICS_API void              b5_phys_step(B5PhysWorldHandle world, float dt);
B5_PHYSICS_API int32_t           b5_phys_raycast_aabb(B5Vec3 origin, B5Vec3 dir, B5Aabb box, B5RayHit* out_hit);
B5_PHYSICS_API int32_t           b5_phys_raycast_sphere(B5Vec3 origin, B5Vec3 dir, B5Vec3 center, float radius, B5RayHit* out_hit);
B5_PHYSICS_API int32_t           b5_phys_raycast_world(B5PhysWorldHandle world, B5Vec3 origin, B5Vec3 dir, B5RayHit* out_hit);
B5_PHYSICS_API void              b5_phys_destroy(B5PhysWorldHandle world);

/* ============================================================================
 * 19. 3d-frameworks-2d-frameworks.dll — Procedural meshes, glm MVP, D3D12/HLSL, 2D
 * ============================================================================ */
typedef struct B5Vertex3D {
  float px, py, pz;
  float nx, ny, nz;
  float u, v;
} B5Vertex3D;

typedef struct B5MeshInfo {
  uint32_t vertex_count;
  uint32_t index_count;
} B5MeshInfo;

typedef struct B5D3D12Info {
  uint32_t d3d12_loaded;
  uint32_t d3d12_core_loaded;
  uint32_t d3dcompiler_loaded;
  uint32_t feature_level_hex;
  char     adapter_name[128];
  uint64_t dedicated_vram_mb;
  uint32_t is_cuda_used;
} B5D3D12Info;

typedef struct B5Rect2D {
  float x, y, w, h;
} B5Rect2D;

B5_FW3D2D_API int32_t b5_fw_gen_mesh(int32_t kind /* 0=cube,1=sphere,2=plane,3=torus */,
                                     uint32_t segments,
                                     B5Vertex3D* out_verts, uint32_t vert_cap,
                                     uint32_t* out_indices, uint32_t idx_cap,
                                     B5MeshInfo* out_info);
B5_FW3D2D_API int32_t b5_fw_build_mvp(B5Vec3 eye, B5Vec3 target, B5Vec3 up,
                                      float fov_deg, float aspect, float znear, float zfar,
                                      float out_mvp16[16]);
B5_FW3D2D_API int32_t b5_fw_probe_d3d12(B5D3D12Info* out_info);
B5_FW3D2D_API int32_t b5_fw_compile_hlsl(const char* hlsl_src, size_t src_len,
                                         const char* entry_point, const char* profile,
                                         uint8_t* out_dxbc, size_t dxbc_cap, size_t* out_dxbc_len,
                                         char* out_err, size_t err_cap);
B5_FW3D2D_API float   b5_fw_ease_out_cubic(float t);
B5_FW3D2D_API int32_t b5_fw_layout_split_h(B5Rect2D parent, float ratio, float gap,
                                           B5Rect2D* out_left, B5Rect2D* out_right);
B5_FW3D2D_API int32_t b5_fw_layout_split_v(B5Rect2D parent, float ratio, float gap,
                                           B5Rect2D* out_top, B5Rect2D* out_bottom);

/* ============================================================================
 * 20. assets2d.dll — PNG/JPG image probe & RGBA8 decode (stb_image)
 * ============================================================================ */
typedef struct B5ImageInfo {
  int32_t width;
  int32_t height;
  int32_t channels;
  size_t  rgba_bytes;
} B5ImageInfo;

B5_ASSETS2D_API int32_t  b5_img_probe_file(const char* path_utf8, B5ImageInfo* out_info);
B5_ASSETS2D_API int32_t  b5_img_probe_mem(const uint8_t* data, size_t len, B5ImageInfo* out_info);
B5_ASSETS2D_API uint8_t* b5_img_decode_rgba8_file(const char* path_utf8, B5ImageInfo* out_info);
B5_ASSETS2D_API uint8_t* b5_img_decode_rgba8_mem(const uint8_t* data, size_t len, B5ImageInfo* out_info);
B5_ASSETS2D_API void     b5_img_free(uint8_t* pixels);

/* ============================================================================
 * 21. assetsvideo.dll — MP3/WAV audio (miniaudio) + MP4 probe/frame (Media Foundation)
 * ============================================================================ */
typedef struct B5MediaInfo {
  uint32_t sample_rate;
  uint32_t channels;
  uint64_t total_frames;
  double   duration_sec;
  uint32_t width;
  uint32_t height;
  uint32_t has_audio;
  uint32_t has_video;
} B5MediaInfo;

B5_ASSETSVIDEO_API int32_t  b5_audio_probe_file(const char* path_utf8, B5MediaInfo* out_info);
B5_ASSETSVIDEO_API int32_t  b5_audio_play_file(const char* path_utf8);
B5_ASSETSVIDEO_API void     b5_audio_stop(void);
B5_ASSETSVIDEO_API int32_t  b5_video_probe_mp4(const char* path_utf8, B5MediaInfo* out_info);
B5_ASSETSVIDEO_API uint8_t* b5_video_extract_first_frame_rgba8(const char* path_utf8,
                                                               uint32_t* out_w, uint32_t* out_h);
B5_ASSETSVIDEO_API void     b5_video_free(uint8_t* pixels);
B5_ASSETSVIDEO_API int32_t  b5_media_self_probe(void);

/* ============================================================================
 * 22. http-https-wwwroot-ethernet-internet.dll — WinHTTP + Winsock2 + wwwroot
 * ============================================================================ */
typedef struct B5HttpResponse {
  int32_t status_code;
  size_t  body_len;
  uint32_t ok;
} B5HttpResponse;

typedef struct B5NetStatus {
  uint32_t winsock_ok;
  uint32_t has_adapter;
  uint32_t has_internet;
  char     local_ip[64];
  char     hostname[128];
} B5NetStatus;

typedef struct B5StaticServer* B5ServerHandle;

B5_NET_API int32_t        b5_net_probe(B5NetStatus* out_status);
B5_NET_API int32_t        b5_net_http_get(const char* url_utf8, const char* extra_headers_utf8,
                                          char* out_body, size_t body_cap, B5HttpResponse* out_resp);
B5_NET_API int32_t        b5_net_http_post(const char* url_utf8, const char* content_type_utf8,
                                           const char* extra_headers_utf8,
                                           const char* body_utf8, size_t body_len,
                                           char* out_body, size_t out_cap, B5HttpResponse* out_resp);
B5_NET_API B5ServerHandle b5_wwwroot_start(const char* root_dir_utf8, uint16_t port);
B5_NET_API uint16_t       b5_wwwroot_port(B5ServerHandle srv);
B5_NET_API void           b5_wwwroot_stop(B5ServerHandle srv);

/* ============================================================================
 * 23. packs.dll — Real WinHTTP HTTPS Supabase Pack & Update Client
 * ============================================================================ */
typedef struct B5PackConfig {
  char     supabase_url[256];
  char     publishable_key[256];
  char     bucket[64];
  char     libraries_bucket[64];
  char     channel[32];
  char     version[32];
  char     default_lang[16];
  uint32_t timeout_ms;
} B5PackConfig;

B5_PACKS_API int32_t b5_packs_load_config(const char* config_path_utf8, B5PackConfig* out_cfg);
B5_PACKS_API int32_t b5_packs_fetch_libraries(const char* config_path_utf8,
                                              char* out_json, size_t json_cap,
                                              int32_t* out_http_status);
B5_PACKS_API int32_t b5_packs_check_update(const char* config_path_utf8,
                                           char* out_json, size_t json_cap,
                                           char* out_version, size_t ver_cap,
                                           int32_t* out_http_status);
B5_PACKS_API int32_t b5_packs_auth_password(const char* config_path_utf8,
                                            const char* email_utf8, const char* password_utf8,
                                            char* out_json, size_t json_cap,
                                            int32_t* out_http_status);
B5_PACKS_API int32_t b5_packs_auth_signup(const char* config_path_utf8,
                                          const char* email_utf8, const char* password_utf8,
                                          char* out_json, size_t json_cap,
                                          int32_t* out_http_status);
B5_PACKS_API int32_t b5_packs_download_verified(const char* url_utf8,
                                                const char* out_path_utf8,
                                                const char* expected_sha256_hex,
                                                int32_t* out_http_status,
                                                char* out_actual_sha256_hex, size_t sha_cap);

/* ============================================================================
 * 24. tr-TR.dll — Turkish UI string table
 * ============================================================================ */
B5_TR_API const char* b5_tr_tr_get(const char* key);
B5_TR_API uint32_t    b5_tr_tr_count(void);
B5_TR_API const char* b5_tr_tr_locale(void);

/* ============================================================================
 * 25. en-EN.dll — English UI string table
 * ============================================================================ */
B5_EN_API const char* b5_en_en_get(const char* key);
B5_EN_API uint32_t    b5_en_en_count(void);
B5_EN_API const char* b5_en_en_locale(void);

/* ============================================================================
 * 26. langs.dll — Atomic language switcher loading tr-TR.dll & en-EN.dll
 * ============================================================================ */
B5_LANGS_API int32_t     b5_langs_set(const char* locale_code);
B5_LANGS_API const char* b5_langs_current(void);
B5_LANGS_API const char* b5_langs_tr(const char* key);
B5_LANGS_API uint32_t    b5_langs_count(void);

#ifdef __cplusplus
}
#endif
