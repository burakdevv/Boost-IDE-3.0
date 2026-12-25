/**
 * @file    bcs_api.h
 * @module  Boost.CoreSDK.ABI
 * @purpose Boost 4.0 Core SDK (bcs.dll) için kararlı C-ABI dışa aktarım sözleşmesini tanımlar.
 *          Sürüm/D3D12 denetimleri, PNG/JPG görsel, MP3/WAV ses, MP4 video (Media Foundation),
 *          3D varlık/shader (assimp + D3D12 + D3DCompiler_47), derleyici köprüsü ve kabuk yürütücüyü kapsar.
 *          Tüm yapılar sıfır ölü dolgu baytı (zero dead padding bytes) ilkesiyle hizalanmıştır.
 */
#pragma once

#include <stdint.h>

#if defined(_WIN32) || defined(__CYGWIN__)
  #if defined(BCS_STATIC)
    #define BCS_API
  #elif defined(BCS_EXPORTS)
    #define BCS_API __declspec(dllexport)
  #else
    #define BCS_API __declspec(dllimport)
  #endif
  #define BCS_CALL __cdecl
#elif defined(__GNUC__) || defined(__clang__)
  #define BCS_API __attribute__((visibility("default")))
  #define BCS_CALL
#else
  #define BCS_API
  #define BCS_CALL
#endif

#ifdef __cplusplus
extern "C" {
#endif

/* ========================================================================= */
/* Durum Kodları ve Sabitler (Status Codes & Constants)                      */
/* ========================================================================= */

/** @brief SDK fonksiyonlarının tamamı için deterministik C-ABI dönüş kodları. */
typedef enum BcsStatus {
    BCS_OK                     = 0,
    BCS_ERR_INVALID_ARG        = -1,
    BCS_ERR_FILE_NOT_FOUND     = -2,
    BCS_ERR_IO                 = -3,
    BCS_ERR_BUFFER_TOO_SMALL   = -4,
    BCS_ERR_UNSUPPORTED_FORMAT = -5,
    BCS_ERR_DECODE_FAILED      = -6,
    BCS_ERR_DEVICE_FAILED      = -7,
    BCS_ERR_DLL_LOAD_FAILED    = -8,
    BCS_ERR_SHADER_COMPILE     = -9,
    BCS_ERR_PROCESS_FAILED     = -10,
    BCS_ERR_CRYPTO_FAILED      = -11,
    BCS_ERR_AUDIO_FAILED       = -12,
    BCS_ERR_NOT_FOUND          = -13,
    BCS_ERR_OUT_OF_MEMORY      = -14,
    BCS_ERR_INTERNAL           = -15
} BcsStatus;

/** @brief bcs_3d_create_primitive_mesh için desteklenen prosedürel 3D geometriler. */
typedef enum BcsPrimitiveKind {
    BCS_PRIM_CUBE   = 0,
    BCS_PRIM_SPHERE = 1,
    BCS_PRIM_PLANE  = 2,
    BCS_PRIM_TORUS  = 3
} BcsPrimitiveKind;

/** @brief bcs_build_target için derleme ve doğrulama hedef türleri. */
typedef enum BcsTargetKind {
    BCS_TARGET_EXE             = 0,
    BCS_TARGET_EXE_GUI         = 1,
    BCS_TARGET_DLL             = 2,
    BCS_TARGET_BIB             = 3,
    BCS_TARGET_INSPECT_BCFMLZU = 4,
    BCS_TARGET_INSPECT_BIB     = 5,
    BCS_TARGET_LINUX_ELF64     = 6,
    BCS_TARGET_MACOS_MACHO64   = 7
} BcsTargetKind;

/** @brief bcs_syntax_tokenize_line için kaynak dosya türleri. */
typedef enum BcsFileKind {
    BCS_FILE_BST  = 0,
    BCS_FILE_BSD  = 1,
    BCS_FILE_BSA  = 2,
    BCS_FILE_BSCX = 3,
    BCS_FILE_BIB  = 4
} BcsFileKind;

/** @brief bcs_syntax_tokenize_line tarafından üretilen sözcük birimi (token) sınıfları. */
typedef enum BcsTokenKind {
    BCS_TOK_UNKNOWN    = 0,
    BCS_TOK_KEYWORD    = 1,
    BCS_TOK_IDENTIFIER = 2,
    BCS_TOK_STRING     = 3,
    BCS_TOK_NUMBER     = 4,
    BCS_TOK_COMMENT    = 5,
    BCS_TOK_OPERATOR   = 6,
    BCS_TOK_DIRECTIVE  = 7,
    BCS_TOK_TYPE       = 8,
    BCS_TOK_PUNCT      = 9
} BcsTokenKind;

/* ========================================================================= */
/* Çekirdek, D3D12 ve Adaptör Yapıları (Core / D3D12 / Adapter Structs)      */
/* ========================================================================= */

/** @brief System32 altındaki D3D12.dll, D3D12Core.dll ve D3DCompiler_47.dll doğrulama özeti. */
typedef struct BcsD3D12StackInfo {
    uint64_t d3d12_dll_size;
    uint64_t d3d12_core_dll_size;
    uint64_t d3dcompiler_47_dll_size;
    int32_t  d3d12_dll_loaded;
    int32_t  d3d12_core_dll_loaded;
    int32_t  d3dcompiler_47_dll_loaded;
    int32_t  all_present;
    char     d3d12_version[32];
    char     d3d12_core_version[32];
    char     d3dcompiler_47_version[32];
} BcsD3D12StackInfo;

/** @brief Birincil DXGI grafik bağdaştırıcısının (adapter) donanım ve bellek bilgileri. */
typedef struct BcsAdapterInfo {
    uint64_t dedicated_video_memory;
    uint64_t dedicated_system_memory;
    uint64_t shared_system_memory;
    uint32_t vendor_id;
    uint32_t device_id;
    uint32_t subsys_id;
    uint32_t revision;
    uint32_t is_software;
    uint32_t supports_cuda;
    char     description[128];
} BcsAdapterInfo;

/** @brief D3D12 cihaz oluşturma duman testi (smoke test) sonuç yapısı. */
typedef struct BcsD3D12SmokeResult {
    uint64_t dedicated_vram_bytes;
    uint32_t feature_level;
    uint32_t used_warp_fallback;
    uint32_t command_queue_created;
    uint32_t d3d12_dll_ok;
    uint32_t d3d12_core_dll_ok;
    uint32_t d3dcompiler_47_ok;
    uint32_t shader_smoke_bytes;
    int32_t  last_hresult;
    char     adapter_name[128];
} BcsD3D12SmokeResult;

/* ========================================================================= */
/* Medya Yapıları (Image / Audio / Video Structs)                            */
/* ========================================================================= */

/** @brief PNG/JPG görsel başlık ve kanal bilgileri. */
typedef struct BcsImageInfo {
    uint64_t byte_size_rgba;
    uint32_t width;
    uint32_t height;
    uint32_t channels;
    uint32_t is_hdr;
    char     format[16];
} BcsImageInfo;

/** @brief MP3/WAV ses akışı özellikleri. */
typedef struct BcsAudioInfo {
    double   duration_seconds;
    uint64_t total_frames;
    uint32_t sample_rate;
    uint32_t channels;
    uint32_t bits_per_sample;
    uint32_t is_mp3;
    char     format[16];
} BcsAudioInfo;

/** @brief MP4 video akışı ve ilk kare özet bilgileri (Media Foundation). */
typedef struct BcsVideoInfo {
    double   duration_seconds;
    uint64_t file_size_bytes;
    uint64_t first_frame_bytes;
    uint32_t width;
    uint32_t height;
    uint32_t fps_num;
    uint32_t fps_den;
    uint32_t has_audio_stream;
    uint32_t stride_bytes;
    char     codec[32];
} BcsVideoInfo;

/* ========================================================================= */
/* 3D Geometri ve Shader Yapıları (3D Asset & HLSL Shader Structs)           */
/* ========================================================================= */

/** @brief Assimp ile çözümlenen 3D sahne ve sınırlayıcı kutu (AABB) özeti. */
typedef struct BcsMeshInfo {
    uint32_t mesh_count;
    uint32_t material_count;
    uint32_t texture_count;
    uint32_t animation_count;
    uint32_t vertex_count;
    uint32_t index_count;
    float    aabb_min[3];
    float    aabb_max[3];
    char     format[32];
} BcsMeshInfo;

/** @brief D3DCompiler_47.dll ile derlenen HLSL bayt kodu (DXBC) tutamacı. */
typedef struct BcsShaderBlob {
    uint8_t* bytecode;
    uint64_t bytecode_size;
    char     profile[16];
    char     entry_point[48];
} BcsShaderBlob;

/** @brief İç içe geçmiş (interleaved) prosedürel köşe verisi (konum, normal, UV). */
typedef struct BcsVertexPNU {
    float pos[3];
    float normal[3];
    float uv[2];
} BcsVertexPNU;

/** @brief bcs_3d_create_primitive_mesh tarafından üretilen sahipli mesh verisi. */
typedef struct BcsPrimitiveMesh {
    BcsVertexPNU* vertices;
    uint32_t*     indices;
    uint32_t      vertex_count;
    uint32_t      index_count;
    float         aabb_min[3];
    float         aabb_max[3];
    int32_t       primitive_kind;
    uint32_t      segments;
} BcsPrimitiveMesh;

/* ========================================================================= */
/* Derleyici, BIB ve Sözdizimi Yapıları (Compiler / BIB / Tokenizer Structs) */
/* ========================================================================= */

/** @brief BOOSTBIB2 (.bib) paketi doğrulama ve özet bilgileri. */
typedef struct BcsBibInfo {
    uint64_t file_size_bytes;
    uint64_t crc64_ecma;
    uint32_t valid;
    uint32_t version;
    char     magic[16];
    char     sha256_hex[65];
    char     hash_alg[7];
} BcsBibInfo;

/** @brief bcs_syntax_tokenize_line tarafından doldurulan tek bir sözcük birimi (token). */
typedef struct BcsSyntaxToken {
    uint32_t offset;
    uint32_t length;
    int32_t  kind;
    uint32_t flags;
} BcsSyntaxToken;

/* ========================================================================= */
/* SDK API Kataloğu Yapısı (Catalog & Dispatch Struct)                       */
/* ========================================================================= */

/** @brief IDE otomatik tamamlama ve CLI dokümantasyonu için tekil API kayıt girdisi. */
typedef struct BcsApiCatalogEntry {
    const char* name;
    const char* category;
    const char* signature;
    const char* summary_tr;
    const char* abi_version;
    uint32_t    is_callable;
    uint32_t    flags;
} BcsApiCatalogEntry;

/* ========================================================================= */
/* Sürüm ve Çalışma Zamanı Denetimleri (Version & Runtime Probes)            */
/* ========================================================================= */

/** @brief Boost 4.0 Core SDK sürüm dizgisini döndürür (statik ömürlü, serbest bırakılmaz). */
BCS_API const char* BCS_CALL bcs_version(void);

/** @brief C:\Windows\System32 altındaki D3D12 yığın DLL dosyalarını dinamik yükleyerek doğrular. */
BCS_API int32_t BCS_CALL bcs_verify_d3d12_stack(BcsD3D12StackInfo* out_info);

/** @brief Birincil DXGI grafik bağdaştırıcısı (RX 580 dahil, CUDA'sız) bilgisini döndürür. */
BCS_API int32_t BCS_CALL bcs_adapter_info(BcsAdapterInfo* out_info);

/* ========================================================================= */
/* PNG / JPG Görsel Motoru (stb_image)                                       */
/* ========================================================================= */

/** @brief Görsel dosyasının boyut, kanal ve format bilgisini piksel çözmeden okur. */
BCS_API int32_t BCS_CALL bcs_image_probe(const char* utf8_path, BcsImageInfo* out_info);

/** @brief PNG/JPG görselini 4 kanallı RGBA8 belleğe çözer. Çıktı bcs_image_free ile bırakılır. */
BCS_API int32_t BCS_CALL bcs_image_load_rgba(const char* utf8_path, uint8_t** out_pixels, BcsImageInfo* out_info);

/** @brief bcs_image_load_rgba veya bcs_video_extract_first_frame_rgba tamponunu serbest bırakır. */
BCS_API void BCS_CALL bcs_image_free(uint8_t* pixels);

/* ========================================================================= */
/* MP3 / WAV Ses Motoru (miniaudio)                                          */
/* ========================================================================= */

/** @brief MP3/WAV ses dosyasının örnekleme hızı, kanal ve süre bilgisini çözer. */
BCS_API int32_t BCS_CALL bcs_audio_probe(const char* utf8_path, BcsAudioInfo* out_info);

/** @brief MP3/WAV ses dosyasını miniaudio motoru ile arka planda oynatmaya başlar. */
BCS_API int32_t BCS_CALL bcs_audio_play_file(const char* utf8_path, float volume, int32_t loop_flag);

/** @brief Aktif ses oynatmayı durdurur ve miniaudio kaynaklarını güvenli kapatır. */
BCS_API int32_t BCS_CALL bcs_audio_stop(void);

/* ========================================================================= */
/* MP4 Video Motoru (Windows Media Foundation)                               */
/* ========================================================================= */

/** @brief MP4 dosyasını Media Foundation SourceReader ile inceler (genişlik, yükseklik, FPS, süre). */
BCS_API int32_t BCS_CALL bcs_video_probe_mp4(const char* utf8_path, BcsVideoInfo* out_info);

/** @brief MP4 dosyasının ilk video karesini RGBA8 tamponuna çıkarır. Çıktı bcs_image_free ile bırakılır. */
BCS_API int32_t BCS_CALL bcs_video_extract_first_frame_rgba(const char* utf8_path, uint8_t** out_pixels, BcsVideoInfo* out_info);

/* ========================================================================= */
/* 3D Varlık, Prosedürel Geometri ve D3D12 Shader Motoru                     */
/* ========================================================================= */

/** @brief OBJ/glTF/GLB/FBX dosyasını assimp ile okuyarak mesh/köşe/AABB bilgisini döndürür. */
BCS_API int32_t BCS_CALL bcs_3d_load_mesh_info(const char* utf8_path, BcsMeshInfo* out_info);

/** @brief D3DCompiler_47.dll'i System32'den dinamik yükleyip HLSL VS/PS (5_0 veya 5_1) derler. */
BCS_API int32_t BCS_CALL bcs_3d_compile_hlsl_d3d12(
    const char*    hlsl_source,
    uint64_t       source_len,
    const char*    entry_point,
    const char*    target_profile,
    BcsShaderBlob* out_blob,
    char*          out_error,
    uint32_t       error_cap
);

/** @brief bcs_3d_compile_hlsl_d3d12 tarafından ayrılan bayt kodu belleğini serbest bırakır. */
BCS_API void BCS_CALL bcs_3d_free_shader_blob(BcsShaderBlob* blob);

/** @brief Küp, küre, düzlem veya torus prosedürel geometrisi üretir (glm matematik destekli). */
BCS_API int32_t BCS_CALL bcs_3d_create_primitive_mesh(
    int32_t           primitive_kind,
    uint32_t          segments,
    float             scale,
    BcsPrimitiveMesh* out_mesh
);

/** @brief bcs_3d_create_primitive_mesh tarafından ayrılan köşe/indeks dizilerini serbest bırakır. */
BCS_API void BCS_CALL bcs_3d_free_primitive_mesh(BcsPrimitiveMesh* mesh);

/** @brief D3D12.dll, D3D12Core.dll ve D3DCompiler_47.dll yükleyip donanım/WARP cihazı oluşturarak test eder. */
BCS_API int32_t BCS_CALL bcs_3d_d3d12_smoke_test(BcsD3D12SmokeResult* out_result);

/* ========================================================================= */
/* Boost Derleyici / BIB / SHA-256 / Sözdizimi Köprüsü                       */
/* ========================================================================= */

/** @brief C:\Boost\dist\win-x64\cmp.exe üzerinden EXE/DLL/BIB/ELF64/Mach-O64/BCFMLZU işlemini çalıştırır. */
BCS_API int32_t BCS_CALL bcs_build_target(
    int32_t     target_kind,
    const char* input_path,
    const char* output_path,
    const char* extra_bsd_path,
    char*       out_log,
    uint32_t    log_cap
);

/** @brief .bib dosyasının BOOSTBIB2 sihirli başlığını, CRC-64 ve SHA-256 özetini doğrular. */
BCS_API int32_t BCS_CALL bcs_verify_bib_file(
    const char* bib_path,
    BcsBibInfo* out_info,
    char*       out_log,
    uint32_t    log_cap
);

/** @brief Windows CNG (bcrypt.lib) ile akışlı (streaming) dosya SHA-256 özeti üretir (65 bayt hex + '\0'). */
BCS_API int32_t BCS_CALL bcs_sha256_file(const char* utf8_path, char* out_hex_65);

/** @brief .bst/.bsd/.bsa/.bscx/.bib satırını IDE renklendirmesi için sözcük birimlerine ayırır. */
BCS_API int32_t BCS_CALL bcs_syntax_tokenize_line(
    const char*     line_utf8,
    int32_t         file_kind,
    BcsSyntaxToken* out_tokens,
    uint32_t        token_cap,
    uint32_t*       out_count
);

/* ========================================================================= */
/* CMD ve Bash Derleme Yardımcıları (Shell Build Helpers)                    */
/* ========================================================================= */

/** @brief CMD veya Bash kabuğunu CreateProcessW ile güvenli çalıştırıp stdout/stderr çıktısını toplar. */
BCS_API int32_t BCS_CALL bcs_run_shell_build(
    const char* mode,
    const char* script_or_target,
    char*       out_log,
    uint32_t    log_cap
);

/* ========================================================================= */
/* Boost 4.0 SDK Katalog ve Dinamik Çağrı Kayıt Defteri                      */
/* ========================================================================= */

/** @brief Kayıtlı SDK API ve standart kütüphane referans girdisi sayısını döndürür. */
BCS_API uint32_t BCS_CALL bcs_catalog_count(void);

/** @brief İndeks üzerinden tek bir API katalog girdisini kopyalar. */
BCS_API int32_t BCS_CALL bcs_catalog_get_entry(uint32_t index, BcsApiCatalogEntry* out_entry);

/** @brief Sembol adına göre katalog girdisi arar. */
BCS_API int32_t BCS_CALL bcs_catalog_find_by_name(const char* symbol_name, BcsApiCatalogEntry* out_entry);

/** @brief Desteklenen SDK sembolünü JSON argümanla gerçek C-ABI fonksiyonuna yönlendirir. */
BCS_API int32_t BCS_CALL bcs_catalog_dispatch(
    const char* symbol_name,
    const char* arg_json,
    char*       out_json,
    uint32_t    out_cap
);

/** @brief Tüm SDK API kataloğunu CLI dokümantasyonu ve IDE için JSON olarak dışa aktarır. */
BCS_API int32_t BCS_CALL bcs_catalog_dump_json(char* out_json, uint32_t out_cap);

#ifdef __cplusplus
} /* extern "C" */
#endif
