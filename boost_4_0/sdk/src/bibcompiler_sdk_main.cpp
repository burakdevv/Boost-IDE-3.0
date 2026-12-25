/**
 * @file    bibcompiler_sdk_main.cpp
 * @module  Boost.CoreSDK.CLI
 * @purpose bibcompiler_sdk.exe komut satırı arayüzü (thin entry): yalnızca argüman
 *          çözümleme ve bcs.dll C-ABI çağrılarını bağlama (wiring) görevini üstlenir.
 */
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "bcs_api.h"

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

namespace {

void PrintUsage() {
    std::cout
        << "Boost 4.0 Core SDK CLI (bibcompiler_sdk.exe) v" << bcs_version() << "\n"
        << "Kullanim:\n"
        << "  bibcompiler_sdk --version\n"
        << "  bibcompiler_sdk --self-test\n"
        << "  bibcompiler_sdk --verify-d3d12\n"
        << "  bibcompiler_sdk --list-api\n"
        << "  bibcompiler_sdk --build-exe <dosya.bst> -o <cikti.exe>\n"
        << "  bibcompiler_sdk --build-dll <dosya.bst> -o <cikti.dll>\n"
        << "  bibcompiler_sdk --build-bib <dosya.bst> -o <cikti.bib>\n"
        << "  bibcompiler_sdk --shell cmd|bash <dosya.bst> <exe|dll|bib>\n"
        << "  bibcompiler_sdk --probe-image <dosya.png|jpg>\n"
        << "  bibcompiler_sdk --probe-audio <dosya.mp3|wav>\n"
        << "  bibcompiler_sdk --probe-video <dosya.mp4>\n"
        << "  bibcompiler_sdk --probe-3d <dosya.obj|gltf|glb|fbx>\n"
        << "  bibcompiler_sdk --compile-hlsl <dosya.hlsl> <entry> <profile>\n";
}

bool ReadTextFile(const std::string& path, std::string& outText) {
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs.is_open()) {
        return false;
    }
    std::ostringstream oss;
    oss << ifs.rdbuf();
    outText = oss.str();
    return true;
}

bool WriteBinaryFile(const std::string& path, const uint8_t* data, size_t size) {
    std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
    if (!ofs.is_open()) {
        return false;
    }
    ofs.write(reinterpret_cast<const char*>(data), static_cast<std::streamsize>(size));
    return ofs.good();
}

std::string MakeTempPath(const char* fileName) {
    char tmpDir[MAX_PATH]{};
    const DWORD len = ::GetTempPathA(MAX_PATH, tmpDir);
    if (len == 0u || len >= MAX_PATH) {
        return fileName;
    }
    return std::string(tmpDir) + fileName;
}

// Kendi kendine test icin gecerli en kucuk 1x1 RGBA PNG dosyasi (67 bayt).
const std::array<uint8_t, 67> kTinyPngBytes = {
    0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A, 0x00, 0x00, 0x00, 0x0D,
    0x49, 0x48, 0x44, 0x52, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x01,
    0x08, 0x06, 0x00, 0x00, 0x00, 0x1F, 0x15, 0xC4, 0x89, 0x00, 0x00, 0x00,
    0x0A, 0x49, 0x44, 0x41, 0x54, 0x78, 0x9C, 0x63, 0x00, 0x01, 0x00, 0x00,
    0x05, 0x00, 0x01, 0x0D, 0x0A, 0x2D, 0xB4, 0x00, 0x00, 0x00, 0x00, 0x49,
    0x45, 0x4E, 0x44, 0xAE, 0x42, 0x60, 0x82
};

std::vector<uint8_t> BuildTinyWavBytes(uint32_t sampleRate = 44100u, uint32_t numSamples = 4410u) {
    const uint32_t dataBytes = numSamples * 2u;
    std::vector<uint8_t> wav(44u + dataBytes, 0u);
    auto putU32 = [&](size_t off, uint32_t v) { std::memcpy(wav.data() + off, &v, 4u); };
    auto putU16 = [&](size_t off, uint16_t v) { std::memcpy(wav.data() + off, &v, 2u); };
    std::memcpy(wav.data() + 0u, "RIFF", 4u);
    putU32(4u, 36u + dataBytes);
    std::memcpy(wav.data() + 8u, "WAVE", 4u);
    std::memcpy(wav.data() + 12u, "fmt ", 4u);
    putU32(16u, 16u);
    putU16(20u, 1u); // PCM
    putU16(22u, 1u); // mono
    putU32(24u, sampleRate);
    putU32(28u, sampleRate * 2u);
    putU16(32u, 2u);
    putU16(34u, 16u);
    std::memcpy(wav.data() + 36u, "data", 4u);
    putU32(40u, dataBytes);
    return wav;
}

int CmdVerifyD3D12() {
    BcsD3D12StackInfo stack{};
    const int32_t sRc = bcs_verify_d3d12_stack(&stack);
    std::cout << "[D3D12 Stack] rc=" << sRc << " all_present=" << stack.all_present << "\n"
              << "  D3D12.dll:          loaded=" << stack.d3d12_dll_loaded
              << " size=" << stack.d3d12_dll_size << " ver=" << stack.d3d12_version << "\n"
              << "  D3D12Core.dll:      loaded=" << stack.d3d12_core_dll_loaded
              << " size=" << stack.d3d12_core_dll_size << " ver=" << stack.d3d12_core_version << "\n"
              << "  D3DCompiler_47.dll: loaded=" << stack.d3dcompiler_47_dll_loaded
              << " size=" << stack.d3dcompiler_47_dll_size << " ver=" << stack.d3dcompiler_47_version << "\n";

    BcsAdapterInfo adapter{};
    if (bcs_adapter_info(&adapter) == BCS_OK) {
        std::cout << "[DXGI Adapter] " << adapter.description
                  << " | VRAM=" << (adapter.dedicated_video_memory / (1024ull * 1024ull)) << " MB"
                  << " | CUDA=" << adapter.supports_cuda
                  << " | Software=" << adapter.is_software << "\n";
    }

    BcsD3D12SmokeResult smoke{};
    const int32_t smRc = bcs_3d_d3d12_smoke_test(&smoke);
    std::cout << "[D3D12 Smoke] rc=" << smRc
              << " adapter=" << smoke.adapter_name
              << " FL=0x" << std::hex << smoke.feature_level << std::dec
              << " warp=" << smoke.used_warp_fallback
              << " queue=" << smoke.command_queue_created
              << " shader_bytes=" << smoke.shader_smoke_bytes << "\n";
    return (sRc == BCS_OK && smRc == BCS_OK) ? 0 : 1;
}

int CmdListApi() {
    const uint32_t count = bcs_catalog_count();
    std::cout << "Boost 4.0 Core SDK API Katalogu (" << count << " sembol)\n";
    for (uint32_t i = 0u; i < count; ++i) {
        BcsApiCatalogEntry e{};
        if (bcs_catalog_get_entry(i, &e) == BCS_OK) {
            std::cout << "  [" << e.category << "] " << e.name
                      << " (callable=" << e.is_callable << ")\n"
                      << "    " << e.signature << "\n"
                      << "    " << e.summary_tr << "\n";
        }
    }
    return 0;
}

int CmdSelfTest() {
    int failures = 0;
    auto check = [&](const char* label, bool ok, const std::string& detail = {}) {
        std::cout << (ok ? "[PASS] " : "[FAIL] ") << label;
        if (!detail.empty()) {
            std::cout << " — " << detail;
        }
        std::cout << "\n";
        if (!ok) {
            ++failures;
        }
    };

    check("bcs_version", std::strcmp(bcs_version(), "4.0.0") == 0, bcs_version());

    BcsD3D12StackInfo stack{};
    const int32_t stRc = bcs_verify_d3d12_stack(&stack);
    check("D3D12/D3D12Core/D3DCompiler_47 stack", stRc == BCS_OK && stack.all_present == 1,
          std::string("D3D12=") + stack.d3d12_version + ", Core=" + stack.d3d12_core_version +
          ", Comp=" + stack.d3dcompiler_47_version);

    BcsAdapterInfo adapter{};
    const int32_t adRc = bcs_adapter_info(&adapter);
    check("DXGI adapter probe", adRc == BCS_OK && adapter.supports_cuda == 0u,
          std::string(adapter.description) + " (" +
          std::to_string(adapter.dedicated_video_memory / (1024ull * 1024ull)) + " MB VRAM)");

    BcsD3D12SmokeResult smoke{};
    const int32_t smRc = bcs_3d_d3d12_smoke_test(&smoke);
    check("D3D12 device + queue + HLSL 5_1 smoke", smRc == BCS_OK && smoke.command_queue_created == 1u,
          std::string(smoke.adapter_name) + ", shader=" + std::to_string(smoke.shader_smoke_bytes) + " B");

    // 4 prosedurel 3D geometri testi
    const char* primNames[4] = { "cube", "sphere", "plane", "torus" };
    for (int32_t k = 0; k < 4; ++k) {
        BcsPrimitiveMesh mesh{};
        const int32_t rc = bcs_3d_create_primitive_mesh(k, 16u, 1.0f, &mesh);
        const bool ok = (rc == BCS_OK && mesh.vertex_count > 0u && mesh.index_count > 0u);
        check(primNames[k], ok, "v=" + std::to_string(mesh.vertex_count) + " i=" + std::to_string(mesh.index_count));
        bcs_3d_free_primitive_mesh(&mesh);
    }

    // PNG yukleme + SHA-256 testi
    const std::string tmpPng = MakeTempPath("bcs_selftest_1x1.png");
    if (WriteBinaryFile(tmpPng, kTinyPngBytes.data(), kTinyPngBytes.size())) {
        BcsImageInfo imgInfo{};
        const int32_t pRc = bcs_image_probe(tmpPng.c_str(), &imgInfo);
        uint8_t* pixels = nullptr;
        const int32_t lRc = bcs_image_load_rgba(tmpPng.c_str(), &pixels, &imgInfo);
        check("PNG probe + RGBA8 decode", pRc == BCS_OK && lRc == BCS_OK && pixels != nullptr && imgInfo.width == 1u,
              std::string(imgInfo.format) + " " + std::to_string(imgInfo.width) + "x" + std::to_string(imgInfo.height));
        bcs_image_free(pixels);

        char sha[65]{};
        const int32_t hRc = bcs_sha256_file(tmpPng.c_str(), sha);
        check("CNG SHA-256 file", hRc == BCS_OK && std::strlen(sha) == 64u, sha);
        ::DeleteFileA(tmpPng.c_str());
    } else {
        check("PNG temp write", false, tmpPng);
    }

    // WAV ses probe testi (miniaudio)
    const std::string tmpWav = MakeTempPath("bcs_selftest_tone.wav");
    const std::vector<uint8_t> wavBytes = BuildTinyWavBytes();
    if (WriteBinaryFile(tmpWav, wavBytes.data(), wavBytes.size())) {
        BcsAudioInfo audioInfo{};
        const int32_t aRc = bcs_audio_probe(tmpWav.c_str(), &audioInfo);
        check("WAV audio probe (miniaudio)", aRc == BCS_OK && audioInfo.sample_rate == 44100u,
              std::to_string(audioInfo.sample_rate) + " Hz, ch=" + std::to_string(audioInfo.channels));
        ::DeleteFileA(tmpWav.c_str());
    } else {
        check("WAV temp write", false, tmpWav);
    }

    // MP4 video probe + ilk kare cikarim testi (varsa gercek demo MP4 ile)
    const char* sampleMp4 = "C:\\Boost\\dist\\win-x64\\boost_rmlui_demo.mp4";
    if (::GetFileAttributesA(sampleMp4) != INVALID_FILE_ATTRIBUTES) {
        BcsVideoInfo vidInfo{};
        const int32_t vRc = bcs_video_probe_mp4(sampleMp4, &vidInfo);
        check("MP4 video probe (Media Foundation)", vRc == BCS_OK && vidInfo.width > 0u,
              std::to_string(vidInfo.width) + "x" + std::to_string(vidInfo.height) + " " + vidInfo.codec);

        uint8_t* frame = nullptr;
        BcsVideoInfo frameInfo{};
        const int32_t fRc = bcs_video_extract_first_frame_rgba(sampleMp4, &frame, &frameInfo);
        check("MP4 first-frame RGBA8 extract", fRc == BCS_OK && frame != nullptr && frameInfo.first_frame_bytes > 0u,
              std::to_string(frameInfo.first_frame_bytes) + " B");
        bcs_image_free(frame);
    } else {
        BcsVideoInfo dummy{};
        const int32_t missingRc = bcs_video_probe_mp4("C:\\__missing_bcs_video__.mp4", &dummy);
        check("MP4 API error-path probe", missingRc == BCS_ERR_FILE_NOT_FOUND, "no sample mp4 present");
    }

    // Tokenizer testi (.bst)
    BcsSyntaxToken toks[32]{};
    uint32_t tokCount = 0u;
    const int32_t tRc = bcs_syntax_tokenize_line("make score = 42 // puan", BCS_FILE_BST, toks, 32u, &tokCount);
    check("Syntax tokenizer (.bst)", tRc == BCS_OK && tokCount == 5u, "tokens=" + std::to_string(tokCount));

    // Katalog JSON dispatch testi
    char jsonBuf[1024]{};
    const int32_t dRc = bcs_catalog_dispatch("bcs_version", "{}", jsonBuf, sizeof(jsonBuf));
    check("Catalog dispatch", dRc == BCS_OK && std::strstr(jsonBuf, "4.0.0") != nullptr,
          "count=" + std::to_string(bcs_catalog_count()));

    std::cout << "\nSelf-test sonucu: " << (failures == 0 ? "TUMU GECTI" : "BASARISIZ")
              << " (" << failures << " hata)\n";
    return failures == 0 ? 0 : 1;
}

int CmdBuild(int32_t kind, const std::string& input, const std::string& output) {
    std::vector<char> logBuf(65536u, '\0');
    const int32_t rc = bcs_build_target(
        kind, input.c_str(), output.empty() ? nullptr : output.c_str(), nullptr,
        logBuf.data(), static_cast<uint32_t>(logBuf.size())
    );
    if (logBuf[0] != '\0') {
        std::cout << logBuf.data() << "\n";
    }
    return rc == BCS_OK ? 0 : 1;
}

int CmdShell(const std::string& mode, const std::string& bstFile, const std::string& target) {
    std::string flag;
    if (target == "exe") flag = "";
    else if (target == "dll") flag = "--dll";
    else if (target == "bib") flag = "--bib";
    else {
        std::cerr << "Gecersiz hedef: " << target << " (exe|dll|bib bekleniyor)\n";
        return 1;
    }

    std::string payload;
    if (mode == "cmd") {
        payload = "\"C:\\Boost\\dist\\win-x64\\cmp.exe\" \"" + bstFile + "\"" + (flag.empty() ? "" : " " + flag);
    } else if (mode == "bash") {
        payload = "\"/c/Boost/dist/win-x64/cmp.exe\" \"" + bstFile + "\"" + (flag.empty() ? "" : " " + flag);
    } else {
        std::cerr << "Gecersiz kabuk modu: " << mode << " (cmd|bash bekleniyor)\n";
        return 1;
    }

    std::vector<char> logBuf(65536u, '\0');
    const int32_t rc = bcs_run_shell_build(
        mode.c_str(), payload.c_str(), logBuf.data(), static_cast<uint32_t>(logBuf.size())
    );
    if (logBuf[0] != '\0') {
        std::cout << logBuf.data() << "\n";
    }
    return rc == BCS_OK ? 0 : 1;
}

int CmdCompileHlsl(const std::string& path, const std::string& entry, const std::string& profile) {
    std::string src;
    if (!ReadTextFile(path, src)) {
        std::cerr << "HLSL dosyasi okunamadi: " << path << "\n";
        return 1;
    }
    BcsShaderBlob blob{};
    char errBuf[4096]{};
    const int32_t rc = bcs_3d_compile_hlsl_d3d12(
        src.data(), src.size(), entry.c_str(), profile.c_str(), &blob, errBuf, sizeof(errBuf)
    );
    if (rc != BCS_OK) {
        std::cerr << "HLSL derleme hatasi (" << rc << "): " << errBuf << "\n";
        return 1;
    }
    std::cout << "HLSL derlendi: entry=" << blob.entry_point
              << " profile=" << blob.profile
              << " bytes=" << blob.bytecode_size << "\n";
    bcs_3d_free_shader_blob(&blob);
    return 0;
}

} // namespace

int main(int argc, char* argv[]) {
    ::SetConsoleOutputCP(CP_UTF8);
    if (argc < 2) {
        PrintUsage();
        return 1;
    }

    const std::string cmd = argv[1];

    if (cmd == "--version") {
        std::cout << "bibcompiler_sdk " << bcs_version() << " (bcs.dll ABI 4.0)\n";
        return 0;
    }
    if (cmd == "--help" || cmd == "-h") {
        PrintUsage();
        return 0;
    }
    if (cmd == "--self-test") {
        return CmdSelfTest();
    }
    if (cmd == "--verify-d3d12") {
        return CmdVerifyD3D12();
    }
    if (cmd == "--list-api") {
        return CmdListApi();
    }

    auto parseOutputFlag = [&](int startIdx) -> std::string {
        for (int i = startIdx; i + 1 < argc; ++i) {
            if (std::strcmp(argv[i], "-o") == 0) {
                return argv[i + 1];
            }
        }
        return {};
    };

    if (cmd == "--build-exe" && argc >= 3) {
        return CmdBuild(BCS_TARGET_EXE, argv[2], parseOutputFlag(3));
    }
    if (cmd == "--build-dll" && argc >= 3) {
        return CmdBuild(BCS_TARGET_DLL, argv[2], parseOutputFlag(3));
    }
    if (cmd == "--build-bib" && argc >= 3) {
        return CmdBuild(BCS_TARGET_BIB, argv[2], parseOutputFlag(3));
    }
    if (cmd == "--shell" && argc >= 5) {
        return CmdShell(argv[2], argv[3], argv[4]);
    }
    if (cmd == "--probe-image" && argc >= 3) {
        BcsImageInfo info{};
        const int32_t rc = bcs_image_probe(argv[2], &info);
        if (rc != BCS_OK) {
            std::cerr << "image probe basarisiz: rc=" << rc << "\n";
            return 1;
        }
        std::cout << "IMAGE format=" << info.format << " size=" << info.width << "x" << info.height
                  << " channels=" << info.channels << " hdr=" << info.is_hdr
                  << " rgba_bytes=" << info.byte_size_rgba << "\n";
        return 0;
    }
    if (cmd == "--probe-audio" && argc >= 3) {
        BcsAudioInfo info{};
        const int32_t rc = bcs_audio_probe(argv[2], &info);
        if (rc != BCS_OK) {
            std::cerr << "audio probe basarisiz: rc=" << rc << "\n";
            return 1;
        }
        std::cout << "AUDIO format=" << info.format << " rate=" << info.sample_rate
                  << " ch=" << info.channels << " bits=" << info.bits_per_sample
                  << " duration=" << info.duration_seconds << "s frames=" << info.total_frames << "\n";
        return 0;
    }
    if (cmd == "--probe-video" && argc >= 3) {
        BcsVideoInfo info{};
        const int32_t rc = bcs_video_probe_mp4(argv[2], &info);
        if (rc != BCS_OK) {
            std::cerr << "video probe basarisiz: rc=" << rc << "\n";
            return 1;
        }
        std::cout << "VIDEO codec=" << info.codec << " size=" << info.width << "x" << info.height
                  << " fps=" << info.fps_num << "/" << info.fps_den
                  << " duration=" << info.duration_seconds << "s audio=" << info.has_audio_stream
                  << " file_bytes=" << info.file_size_bytes << "\n";
        return 0;
    }
    if (cmd == "--probe-3d" && argc >= 3) {
        BcsMeshInfo info{};
        const int32_t rc = bcs_3d_load_mesh_info(argv[2], &info);
        if (rc != BCS_OK) {
            std::cerr << "3d probe basarisiz: rc=" << rc << "\n";
            return 1;
        }
        std::cout << "MESH format=" << info.format << " meshes=" << info.mesh_count
                  << " mats=" << info.material_count << " verts=" << info.vertex_count
                  << " indices=" << info.index_count << " anims=" << info.animation_count
                  << " aabb_min=(" << info.aabb_min[0] << "," << info.aabb_min[1] << "," << info.aabb_min[2] << ")"
                  << " aabb_max=(" << info.aabb_max[0] << "," << info.aabb_max[1] << "," << info.aabb_max[2] << ")\n";
        return 0;
    }
    if (cmd == "--compile-hlsl" && argc >= 5) {
        return CmdCompileHlsl(argv[2], argv[3], argv[4]);
    }

    std::cerr << "Bilinmeyen veya eksik arguman: " << cmd << "\n";
    PrintUsage();
    return 1;
}
