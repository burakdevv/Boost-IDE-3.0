/**
 * @file    bcs_exports_catalog.cpp
 * @module  Boost.CoreSDK.Catalog
 * @purpose Boost 4.0 SDK C-ABI fonksiyonları ve standart kütüphane referans tablosu için
 *          IDE otomatik tamamlama, CLI dokümantasyonu ve gerçek çağrılabilir JSON dağıtım (dispatch)
 *          kayıt defterini sağlar.
 */
#include "bcs_internal.hpp"
#include "bcs_api.h"

#include <nlohmann/json.hpp>

#include <array>
#include <cstring>
#include <string>

using nlohmann::json;

namespace {

// Tüm Boost 4.0 Core SDK dışa aktarımları ve standart kütüphane referans kayıtları.
constexpr std::array<BcsApiCatalogEntry, 26> kCatalogEntries = {{
    { "bcs_version", "core", "const char* bcs_version(void)",
      "Boost 4.0 Core SDK surum dizgisini dondurur.", "4.0", 1u, 0u },
    { "bcs_verify_d3d12_stack", "core", "int32_t bcs_verify_d3d12_stack(BcsD3D12StackInfo*)",
      "System32 D3D12.dll, D3D12Core.dll ve D3DCompiler_47.dll dosyalarini dogrular.", "4.0", 1u, 0u },
    { "bcs_adapter_info", "core", "int32_t bcs_adapter_info(BcsAdapterInfo*)",
      "Birincil DXGI GPU bagdastirici ve VRAM bilgisini (CUDA olmadan) dondurur.", "4.0", 1u, 0u },
    { "bcs_image_probe", "media.image", "int32_t bcs_image_probe(const char*, BcsImageInfo*)",
      "PNG/JPG/BMP/GIF gorsel boyut ve kanal bilgisini piksel cozmeden okur.", "4.0", 1u, 0u },
    { "bcs_image_load_rgba", "media.image", "int32_t bcs_image_load_rgba(const char*, uint8_t**, BcsImageInfo*)",
      "PNG/JPG gorselini 4 kanalli RGBA8 tamponuna cozer (stb_image).", "4.0", 1u, 0u },
    { "bcs_image_free", "media.image", "void bcs_image_free(uint8_t*)",
      "bcs_image_load_rgba ve MP4 kare cikarim tamponlarini serbest birakir.", "4.0", 0u, 0u },
    { "bcs_audio_probe", "media.audio", "int32_t bcs_audio_probe(const char*, BcsAudioInfo*)",
      "MP3/WAV ses dosyasinin sure, ornekleme hizi ve kanal bilgisini okur (miniaudio).", "4.0", 1u, 0u },
    { "bcs_audio_play_file", "media.audio", "int32_t bcs_audio_play_file(const char*, float, int32_t)",
      "MP3/WAV ses dosyasini WASAPI/miniaudio uzerinden arka planda oynatir.", "4.0", 1u, 0u },
    { "bcs_audio_stop", "media.audio", "int32_t bcs_audio_stop(void)",
      "Aktif ses oynatma oturumunu durdurur ve miniaudio kaynaklarini kapatir.", "4.0", 1u, 0u },
    { "bcs_video_probe_mp4", "media.video", "int32_t bcs_video_probe_mp4(const char*, BcsVideoInfo*)",
      "MP4 videosunu Windows Media Foundation SourceReader ile inceler.", "4.0", 1u, 0u },
    { "bcs_video_extract_first_frame_rgba", "media.video", "int32_t bcs_video_extract_first_frame_rgba(const char*, uint8_t**, BcsVideoInfo*)",
      "MP4 dosyasinin ilk video karesini RGBA8 bellege cikarir.", "4.0", 1u, 0u },
    { "bcs_3d_load_mesh_info", "gfx.3d", "int32_t bcs_3d_load_mesh_info(const char*, BcsMeshInfo*)",
      "OBJ/glTF/GLB/FBX modelini assimp ile yukleyip AABB ve geometrik ozeti dondurur.", "4.0", 1u, 0u },
    { "bcs_3d_compile_hlsl_d3d12", "gfx.d3d12", "int32_t bcs_3d_compile_hlsl_d3d12(const char*, uint64_t, const char*, const char*, BcsShaderBlob*, char*, uint32_t)",
      "System32 D3DCompiler_47.dll yukleyip HLSL VS/PS (5_0 veya 5_1) derler.", "4.0", 0u, 0u },
    { "bcs_3d_free_shader_blob", "gfx.d3d12", "void bcs_3d_free_shader_blob(BcsShaderBlob*)",
      "Derlenen HLSL bayt kodu tamponunu serbest birakir.", "4.0", 0u, 0u },
    { "bcs_3d_create_primitive_mesh", "gfx.3d", "int32_t bcs_3d_create_primitive_mesh(int32_t, uint32_t, float, BcsPrimitiveMesh*)",
      "Kup, kure, duzlem veya torus prosedurel mesh uretir (glm destekli).", "4.0", 1u, 0u },
    { "bcs_3d_free_primitive_mesh", "gfx.3d", "void bcs_3d_free_primitive_mesh(BcsPrimitiveMesh*)",
      "Prosedurel mesh kose ve indeks dizilerini serbest birakir.", "4.0", 0u, 0u },
    { "bcs_3d_d3d12_smoke_test", "gfx.d3d12", "int32_t bcs_3d_d3d12_smoke_test(BcsD3D12SmokeResult*)",
      "D3D12.dll + D3D12Core.dll + D3DCompiler_47.dll yukleyip cihaz ve HLSL duman testi yapar.", "4.0", 1u, 0u },
    { "bcs_build_target", "compiler.sdk", "int32_t bcs_build_target(int32_t, const char*, const char*, const char*, char*, uint32_t)",
      "cmp.exe ile EXE/DLL/BIB/ELF64/Mach-O64/BCFMLZU derleme ve denetimini calistirir.", "4.0", 0u, 0u },
    { "bcs_verify_bib_file", "compiler.bib", "int32_t bcs_verify_bib_file(const char*, BcsBibInfo*, char*, uint32_t)",
      "BOOSTBIB2 (.bib) dosyasini magic, CRC-64-ECMA, SHA-256 ve cmp.exe ile dogrular.", "4.0", 1u, 0u },
    { "bcs_sha256_file", "crypto.cng", "int32_t bcs_sha256_file(const char*, char*)",
      "Windows CNG (bcrypt.lib) ile akisli dosya SHA-256 ozeti uretir.", "4.0", 1u, 0u },
    { "bcs_syntax_tokenize_line", "ide.syntax", "int32_t bcs_syntax_tokenize_line(const char*, int32_t, BcsSyntaxToken*, uint32_t, uint32_t*)",
      ".bst/.bsd/.bsa/.bscx/.bib satirlarini sozcuk birimlerine ayirir.", "4.0", 1u, 0u },
    { "bcs_run_shell_build", "shell", "int32_t bcs_run_shell_build(const char*, const char*, char*, uint32_t)",
      "CMD veya Bash derleme komutunu guvenli calistirip ciktiyi toplar.", "4.0", 0u, 0u },
    { "bcs_catalog_count", "catalog", "uint32_t bcs_catalog_count(void)",
      "Kayitli SDK API girdisi sayisini dondurur.", "4.0", 1u, 0u },
    { "bcs_catalog_get_entry", "catalog", "int32_t bcs_catalog_get_entry(uint32_t, BcsApiCatalogEntry*)",
      "Indeks ile katalog girdisi bilgisini dondurur.", "4.0", 0u, 0u },
    { "bcs_catalog_find_by_name", "catalog", "int32_t bcs_catalog_find_by_name(const char*, BcsApiCatalogEntry*)",
      "Sembol adina gore katalog girdisi arar.", "4.0", 0u, 0u },
    { "bcs_catalog_dispatch", "catalog", "int32_t bcs_catalog_dispatch(const char*, const char*, char*, uint32_t)",
      "JSON arguman ile gercek C-ABI fonksiyonunu dinamik olarak cagirir.", "4.0", 1u, 0u }
}};

int32_t WriteJsonResult(const json& doc, char* outJson, uint32_t outCap) noexcept {
    if (outJson == nullptr || outCap == 0u) {
        return BCS_ERR_INVALID_ARG;
    }
    const std::string dumped = doc.dump(2);
    if (dumped.size() + 1u > outCap) {
        bcs::internal::CopyStringBounded(outJson, outCap, dumped);
        return BCS_ERR_BUFFER_TOO_SMALL;
    }
    bcs::internal::CopyStringBounded(outJson, outCap, dumped);
    return BCS_OK;
}

} // namespace

extern "C" {

BCS_API uint32_t BCS_CALL bcs_catalog_count(void) {
    return static_cast<uint32_t>(kCatalogEntries.size());
}

BCS_API int32_t BCS_CALL bcs_catalog_get_entry(uint32_t index, BcsApiCatalogEntry* out_entry) {
    if (out_entry == nullptr || index >= kCatalogEntries.size()) {
        return BCS_ERR_INVALID_ARG;
    }
    *out_entry = kCatalogEntries[index];
    return BCS_OK;
}

BCS_API int32_t BCS_CALL bcs_catalog_find_by_name(const char* symbol_name, BcsApiCatalogEntry* out_entry) {
    if (symbol_name == nullptr || symbol_name[0] == '\0' || out_entry == nullptr) {
        return BCS_ERR_INVALID_ARG;
    }
    for (const auto& entry : kCatalogEntries) {
        if (std::strcmp(entry.name, symbol_name) == 0) {
            *out_entry = entry;
            return BCS_OK;
        }
    }
    return BCS_ERR_NOT_FOUND;
}

BCS_API int32_t BCS_CALL bcs_catalog_dump_json(char* out_json, uint32_t out_cap) {
    json arr = json::array();
    for (const auto& entry : kCatalogEntries) {
        arr.push_back({
            { "name", entry.name },
            { "category", entry.category },
            { "signature", entry.signature },
            { "summary_tr", entry.summary_tr },
            { "abi_version", entry.abi_version },
            { "is_callable", entry.is_callable != 0u }
        });
    }
    json root = {
        { "sdk", "Boost 4.0 Core SDK" },
        { "version", bcs_version() },
        { "count", kCatalogEntries.size() },
        { "apis", arr }
    };
    return WriteJsonResult(root, out_json, out_cap);
}

BCS_API int32_t BCS_CALL bcs_catalog_dispatch(
    const char* symbol_name,
    const char* arg_json,
    char*       out_json,
    uint32_t    out_cap
) {
    if (symbol_name == nullptr || out_json == nullptr || out_cap == 0u) {
        return BCS_ERR_INVALID_ARG;
    }

    json args = json::object();
    if (arg_json != nullptr && arg_json[0] != '\0') {
        args = json::parse(arg_json, nullptr, false);
        if (args.is_discarded() || !args.is_object()) {
            return WriteJsonResult({ { "ok", false }, { "error", "Gecersiz JSON arguman" } }, out_json, out_cap);
        }
    }

    const std::string sym(symbol_name);

    if (sym == "bcs_version") {
        return WriteJsonResult({ { "ok", true }, { "version", bcs_version() } }, out_json, out_cap);
    }

    if (sym == "bcs_catalog_count") {
        return WriteJsonResult({ { "ok", true }, { "count", bcs_catalog_count() } }, out_json, out_cap);
    }

    if (sym == "bcs_verify_d3d12_stack") {
        BcsD3D12StackInfo info{};
        const int32_t rc = bcs_verify_d3d12_stack(&info);
        return WriteJsonResult({
            { "ok", rc == BCS_OK },
            { "rc", rc },
            { "all_present", info.all_present != 0 },
            { "d3d12", { { "loaded", info.d3d12_dll_loaded != 0 }, { "size", info.d3d12_dll_size }, { "version", info.d3d12_version } } },
            { "d3d12_core", { { "loaded", info.d3d12_core_dll_loaded != 0 }, { "size", info.d3d12_core_dll_size }, { "version", info.d3d12_core_version } } },
            { "d3dcompiler_47", { { "loaded", info.d3dcompiler_47_dll_loaded != 0 }, { "size", info.d3dcompiler_47_dll_size }, { "version", info.d3dcompiler_47_version } } }
        }, out_json, out_cap);
    }

    if (sym == "bcs_adapter_info") {
        BcsAdapterInfo info{};
        const int32_t rc = bcs_adapter_info(&info);
        return WriteJsonResult({
            { "ok", rc == BCS_OK },
            { "rc", rc },
            { "description", info.description },
            { "vendor_id", info.vendor_id },
            { "device_id", info.device_id },
            { "dedicated_vram_bytes", info.dedicated_video_memory },
            { "is_software", info.is_software != 0u },
            { "supports_cuda", info.supports_cuda != 0u }
        }, out_json, out_cap);
    }

    if (sym == "bcs_3d_d3d12_smoke_test") {
        BcsD3D12SmokeResult res{};
        const int32_t rc = bcs_3d_d3d12_smoke_test(&res);
        return WriteJsonResult({
            { "ok", rc == BCS_OK },
            { "rc", rc },
            { "adapter", res.adapter_name },
            { "feature_level", res.feature_level },
            { "used_warp_fallback", res.used_warp_fallback != 0u },
            { "command_queue_created", res.command_queue_created != 0u },
            { "shader_smoke_bytes", res.shader_smoke_bytes }
        }, out_json, out_cap);
    }

    if (sym == "bcs_sha256_file") {
        const std::string path = args.value("path", "");
        char hex[65]{};
        const int32_t rc = bcs_sha256_file(path.c_str(), hex);
        return WriteJsonResult({ { "ok", rc == BCS_OK }, { "rc", rc }, { "sha256", hex } }, out_json, out_cap);
    }

    if (sym == "bcs_image_probe") {
        const std::string path = args.value("path", "");
        BcsImageInfo info{};
        const int32_t rc = bcs_image_probe(path.c_str(), &info);
        return WriteJsonResult({
            { "ok", rc == BCS_OK }, { "rc", rc },
            { "width", info.width }, { "height", info.height },
            { "channels", info.channels }, { "format", info.format }
        }, out_json, out_cap);
    }

    if (sym == "bcs_audio_probe") {
        const std::string path = args.value("path", "");
        BcsAudioInfo info{};
        const int32_t rc = bcs_audio_probe(path.c_str(), &info);
        return WriteJsonResult({
            { "ok", rc == BCS_OK }, { "rc", rc },
            { "sample_rate", info.sample_rate }, { "channels", info.channels },
            { "duration_seconds", info.duration_seconds }, { "format", info.format }
        }, out_json, out_cap);
    }

    if (sym == "bcs_video_probe_mp4") {
        const std::string path = args.value("path", "");
        BcsVideoInfo info{};
        const int32_t rc = bcs_video_probe_mp4(path.c_str(), &info);
        return WriteJsonResult({
            { "ok", rc == BCS_OK }, { "rc", rc },
            { "width", info.width }, { "height", info.height },
            { "duration_seconds", info.duration_seconds }, { "codec", info.codec },
            { "has_audio_stream", info.has_audio_stream != 0u }
        }, out_json, out_cap);
    }

    if (sym == "bcs_3d_load_mesh_info") {
        const std::string path = args.value("path", "");
        BcsMeshInfo info{};
        const int32_t rc = bcs_3d_load_mesh_info(path.c_str(), &info);
        return WriteJsonResult({
            { "ok", rc == BCS_OK }, { "rc", rc },
            { "mesh_count", info.mesh_count }, { "vertex_count", info.vertex_count },
            { "index_count", info.index_count }, { "format", info.format }
        }, out_json, out_cap);
    }

    if (sym == "bcs_3d_create_primitive_mesh") {
        const int32_t kind = args.value("kind", static_cast<int32_t>(BCS_PRIM_CUBE));
        const uint32_t seg = args.value("segments", 16u);
        const float scale = args.value("scale", 1.0f);
        BcsPrimitiveMesh mesh{};
        const int32_t rc = bcs_3d_create_primitive_mesh(kind, seg, scale, &mesh);
        json doc = {
            { "ok", rc == BCS_OK }, { "rc", rc },
            { "vertex_count", mesh.vertex_count }, { "index_count", mesh.index_count }
        };
        bcs_3d_free_primitive_mesh(&mesh);
        return WriteJsonResult(doc, out_json, out_cap);
    }

    if (sym == "bcs_syntax_tokenize_line") {
        const std::string line = args.value("line", "");
        const int32_t kind = args.value("file_kind", static_cast<int32_t>(BCS_FILE_BST));
        BcsSyntaxToken toks[128]{};
        uint32_t count = 0u;
        const int32_t rc = bcs_syntax_tokenize_line(line.c_str(), kind, toks, 128u, &count);
        return WriteJsonResult({ { "ok", rc == BCS_OK }, { "rc", rc }, { "token_count", count } }, out_json, out_cap);
    }

    if (sym == "bcs_audio_stop") {
        const int32_t rc = bcs_audio_stop();
        return WriteJsonResult({ { "ok", rc == BCS_OK }, { "rc", rc } }, out_json, out_cap);
    }

    return WriteJsonResult({ { "ok", false }, { "error", "Sembol dispatch icin desteklenmiyor" }, { "symbol", sym } }, out_json, out_cap);
}

} // extern "C"
