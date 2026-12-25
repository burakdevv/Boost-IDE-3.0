# ==============================================================================
# @file    CMakeLists.txt
# @module  Boost.Build
# @purpose Boost v1.0 tam ekosisteminin (44 hedef: çekirdek çalışma zamanı,
#          saf C11 çekirdeği boost_c_core, C++20 standart kütüphanesi boost_stdlib,
#          Compiler, BCFMLZU & hedef paketleyiciler, OS/GPU/CPU katmanları,
#          CodeText, TR-tr/EN-en, BoostDesigner, BoostIDEWork, GUI-IDE,
#          BoostIDE.exe, CLI araçları, kabuklar, BoostAPI, _app3, ağ modülleri
#          http/https/wwwroot, compiler-wgui, monolitik bash-ide.dll/.exe ve
#          yerel PE64/BIB/hibrit çalışma zamanı boost45, boostwindowshybrid,
#          boostmain, exe, bwh)
#          hedef odaklı (target-based) C11 + C++20 derleme ağacını tanımlar.
# ==============================================================================
cmake_minimum_required(VERSION 3.24)

# MSVC çalışma zamanı kitaplığını (CRT) tüm hedeflerde tutarlı biçimde dinamik
# Debug (/MDd) / Release (/MD) olarak kilitlemek için CMP0091 NEW kuralı uygulanır.
if(POLICY CMP0091)
    cmake_policy(SET CMP0091 NEW)
endif()
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>DLL")

project(BoostEcosystem
    VERSION 1.0.0
    DESCRIPTION "Boost v1.0 C++20/C-ABI Tam Derleyici, Grafik, Tasarım ve Masaüstü IDE Ekosistemi"
    LANGUAGES C CXX
)

# Saf C11 ve C++20 zorunlu kılınır; derleyici uzantıları kapatılarak taşınabilirlik korunur.
set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Ryzen 5 5600 (6C/12T) ve 16 GB RAM için güvenli Ninja iş havuzları:
# derleme en fazla 8 izlek, bağlama (link) tepe bellek kullanımını sınırlamak için 1 izlek.
if(CMAKE_GENERATOR MATCHES "Ninja")
    set_property(GLOBAL PROPERTY JOB_POOLS
        compile_pool=8
        link_pool=1
    )
    set(CMAKE_JOB_POOL_COMPILE compile_pool)
    set(CMAKE_JOB_POOL_LINK link_pool)
endif()

# Tüm hedefler için ortak arayüz hedefi (global add_compile_options/include_directories yasak).
add_library(boost_common_flags INTERFACE)
target_include_directories(boost_common_flags INTERFACE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
)

if(MSVC)
    target_compile_options(boost_common_flags INTERFACE
        /W4
        /permissive-
        /utf-8
        /EHsc
        $<$<CONFIG:Debug>:/Od /Zi /FS>
        $<$<CONFIG:Release>:/O2 /Ob2 /arch:AVX2 /DNDEBUG>
    )
    target_link_options(boost_common_flags INTERFACE
        $<$<CONFIG:Debug>:/DEBUG:FASTLINK>
        $<$<CONFIG:Release>:/OPT:REF /OPT:ICF>
    )
else()
    target_compile_options(boost_common_flags INTERFACE
        -Wall
        -Wextra
        -Wpedantic
        -Wconversion
        -fvisibility=hidden
        $<$<CONFIG:Debug>:-O0 -g>
        $<$<CONFIG:Release>:-O3 -mavx2 -mfma -DNDEBUG>
    )
endif()

# Tüm ikililerin (DLL/EXE/LIB) tek derleme çıktı dizininde yan yana durmasını sağlayan yardımcı.
function(boost_configure_output_dirs target_name)
    set_target_properties(${target_name} PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}"
        LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}"
        ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}"
        RUNTIME_OUTPUT_DIRECTORY_DEBUG "${CMAKE_BINARY_DIR}"
        RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}"
        LIBRARY_OUTPUT_DIRECTORY_DEBUG "${CMAKE_BINARY_DIR}"
        LIBRARY_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}"
        ARCHIVE_OUTPUT_DIRECTORY_DEBUG "${CMAKE_BINARY_DIR}"
        ARCHIVE_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}"
    )
endfunction()

# ==============================================================================
# BÖLÜM 1: ÇEKİRDEK ÇALIŞMA ZAMANI, DERLEYİCİ, BCFMLZU VE HEDEF PAKETLEYİCİLER
# ==============================================================================

# 1. UTF.dll — Sıfır dış bağımlılıklı UTF-8 <-> UTF-16 doğrulama ve dönüşüm DLL'i
add_library(UTF SHARED
    "src/utf/utf_core.cpp"
)
set_target_properties(UTF PROPERTIES OUTPUT_NAME "UTF" PREFIX "")
target_compile_definitions(UTF PRIVATE BOOST_UTF_EXPORTS)
target_link_libraries(UTF PRIVATE boost_common_flags)
boost_configure_output_dirs(UTF)

# 2. _mym.dll — Arena Allocator ve süreç geneli aktif bellek/sızıntı izleme DLL'i
add_library(_mym SHARED
    "src/mym/arena_allocator.cpp"
)
set_target_properties(_mym PROPERTIES OUTPUT_NAME "_mym" PREFIX "")
target_compile_definitions(_mym PRIVATE BOOST_MYM_EXPORTS)
target_link_libraries(_mym PRIVATE boost_common_flags)
boost_configure_output_dirs(_mym)

# 3. _frameworkboost.dll — Boost çalışma zamanı (UTF-8 konsol, string, UI state ve event köprüsü)
add_library(_frameworkboost SHARED
    "src/framework/runtime_core.cpp"
)
set_target_properties(_frameworkboost PROPERTIES OUTPUT_NAME "_frameworkboost" PREFIX "")
target_compile_definitions(_frameworkboost PRIVATE
    BOOST_FRAMEWORK_EXPORTS
    WIN32_LEAN_AND_MEAN
    NOMINMAX
)
target_link_libraries(_frameworkboost PRIVATE
    boost_common_flags
    UTF
    _mym
)
boost_configure_output_dirs(_frameworkboost)

# 4. Compiler.dll — .bst, .bsd, .bsa, .bscx Lexer, Arena AST Parser, IR ve C++20 Transpiler
add_library(Compiler SHARED
    "src/compiler/lexer.cpp"
    "src/compiler/parser.cpp"
    "src/compiler/transpiler.cpp"
    "src/compiler/compiler_api.cpp"
)
set_target_properties(Compiler PROPERTIES OUTPUT_NAME "Compiler" PREFIX "")
target_compile_definitions(Compiler PRIVATE BOOST_COMPILER_EXPORTS)
target_include_directories(Compiler PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src/compiler")
target_link_libraries(Compiler PRIVATE
    boost_common_flags
    UTF
    _mym
)
boost_configure_output_dirs(Compiler)

# 5. hash-bcfmlzu.dll — Kriptografik SHA-256/512, HMAC, PBKDF2, BCrypt/CNG güvenlik çekirdeği
add_library(hash-bcfmlzu SHARED
    "src/security/hash_bcfmlzu.cpp"
)
set_target_properties(hash-bcfmlzu PROPERTIES OUTPUT_NAME "hash-bcfmlzu" PREFIX "")
target_compile_definitions(hash-bcfmlzu PRIVATE
    BOOST_HASH_BCFMLZU_EXPORTS
    WIN32_LEAN_AND_MEAN
    NOMINMAX
)
target_link_libraries(hash-bcfmlzu PRIVATE
    boost_common_flags
    UTF
    bcrypt
)
boost_configure_output_dirs(hash-bcfmlzu)

# 6. BCFMLZU.dll — BCFMLZU ikili paketleme (_bin_, _hash_, w11), SHA-256 ve CRC64 bütünlük çekirdeği
add_library(BCFMLZU SHARED
    "src/bcfmlzu/bcfmlzu_core.cpp"
)
set_target_properties(BCFMLZU PROPERTIES
    OUTPUT_NAME "BCFMLZU"
    PREFIX ""
    PDB_NAME "BCFMLZU-dll"
)
target_compile_definitions(BCFMLZU PRIVATE
    BOOST_BCFMLZU_EXPORTS
    WIN32_LEAN_AND_MEAN
    NOMINMAX
)
target_link_libraries(BCFMLZU PRIVATE
    boost_common_flags
    hash-bcfmlzu
    UTF
)
boost_configure_output_dirs(BCFMLZU)

# 6. Boost-To-EXE.dll — Üretilen C++20 kaynağını yerel MSVC aracıyla .exe çıktısına derler
add_library(Boost-To-EXE SHARED
    "src/targets/boost_to_exe.cpp"
)
set_target_properties(Boost-To-EXE PROPERTIES OUTPUT_NAME "Boost-To-EXE" PREFIX "")
target_compile_definitions(Boost-To-EXE PRIVATE
    BOOST_TO_EXE_EXPORTS
    WIN32_LEAN_AND_MEAN
    NOMINMAX
)
target_link_libraries(Boost-To-EXE PRIVATE
    boost_common_flags
    UTF
)
boost_configure_output_dirs(Boost-To-EXE)

# 7. Boost-To-DLL.dll — Üretilen C++20 kaynağını yerel Windows .dll çıktısına derler
add_library(Boost-To-DLL SHARED
    "src/targets/boost_to_dll.cpp"
)
set_target_properties(Boost-To-DLL PROPERTIES OUTPUT_NAME "Boost-To-DLL" PREFIX "")
target_compile_definitions(Boost-To-DLL PRIVATE
    BOOST_TO_DLL_EXPORTS
    WIN32_LEAN_AND_MEAN
    NOMINMAX
)
target_link_libraries(Boost-To-DLL PRIVATE
    boost_common_flags
    UTF
)
boost_configure_output_dirs(Boost-To-DLL)

# 8. Boost-To-BIB.dll — Kaynak + Boost IR bütünlük doğrulamalı .bib paketleyici
add_library(Boost-To-BIB SHARED
    "src/targets/boost_to_bib.cpp"
)
set_target_properties(Boost-To-BIB PROPERTIES OUTPUT_NAME "Boost-To-BIB" PREFIX "")
target_compile_definitions(Boost-To-BIB PRIVATE BOOST_TO_BIB_EXPORTS)
target_link_libraries(Boost-To-BIB PRIVATE
    boost_common_flags
    UTF
)
boost_configure_output_dirs(Boost-To-BIB)

# ==============================================================================
# BÖLÜM 2: MİMARİ (64/32/86), OS (WIN10/WIN11), SHADER VE GPU/CPU GRAFİK DLL'LERİ
# ==============================================================================

# 9. 64.dll — x86_64 mimari bilgisi ve CPUID AVX2 yetenek sorgulama katmanı
add_library(boost_arch64 SHARED
    "src/lowlevel/arch64.cpp"
)
set_target_properties(boost_arch64 PROPERTIES OUTPUT_NAME "64" PREFIX "")
target_compile_definitions(boost_arch64 PRIVATE BOOST_ARCH64_EXPORTS)
target_link_libraries(boost_arch64 PRIVATE boost_common_flags)
boost_configure_output_dirs(boost_arch64)

# 10. 32.dll — 32-bit mimari uyumluluk kimlik katmanı
add_library(boost_arch32 SHARED
    "src/lowlevel/arch32.cpp"
)
set_target_properties(boost_arch32 PROPERTIES OUTPUT_NAME "32" PREFIX "")
target_compile_definitions(boost_arch32 PRIVATE BOOST_ARCH32_EXPORTS)
target_link_libraries(boost_arch32 PRIVATE boost_common_flags)
boost_configure_output_dirs(boost_arch32)

# 11. 86.dll — x86 hedef profili mimari kimlik katmanı
add_library(boost_arch86 SHARED
    "src/lowlevel/arch86.cpp"
)
set_target_properties(boost_arch86 PROPERTIES OUTPUT_NAME "86" PREFIX "")
target_compile_definitions(boost_arch86 PRIVATE BOOST_ARCH86_EXPORTS)
target_link_libraries(boost_arch86 PRIVATE boost_common_flags)
boost_configure_output_dirs(boost_arch86)

# 12. LowWindows10.dll — PerMonitorV2 DPI farkındalığı ve Windows derleme numarası sorgusu
add_library(LowWindows10 SHARED
    "src/lowlevel/low_win10.cpp"
)
set_target_properties(LowWindows10 PROPERTIES OUTPUT_NAME "LowWindows10" PREFIX "")
target_compile_definitions(LowWindows10 PRIVATE
    BOOST_LOWWIN10_EXPORTS
    WIN32_LEAN_AND_MEAN
    NOMINMAX
)
target_link_libraries(LowWindows10 PRIVATE
    boost_common_flags
    user32
)
boost_configure_output_dirs(LowWindows10)

# 13. LowWindows11.dll — DWM koyu başlık, yuvarlatılmış köşe ve Mica çerçeve entegrasyonu
add_library(LowWindows11 SHARED
    "src/lowlevel/low_win11.cpp"
)
set_target_properties(LowWindows11 PROPERTIES OUTPUT_NAME "LowWindows11" PREFIX "")
target_compile_definitions(LowWindows11 PRIVATE
    BOOST_LOWWIN11_EXPORTS
    WIN32_LEAN_AND_MEAN
    NOMINMAX
)
target_link_libraries(LowWindows11 PRIVATE
    boost_common_flags
    user32
    dwmapi
)
boost_configure_output_dirs(LowWindows11)

# 14. shader.dll — Yerleşik 2B UI/SDF HLSL shader kaynak sağlayıcısı
add_library(shader SHARED
    "src/graphics/shader_core.cpp"
)
set_target_properties(shader PROPERTIES OUTPUT_NAME "shader" PREFIX "")
target_compile_definitions(shader PRIVATE BOOST_SHADER_EXPORTS)
target_link_libraries(shader PRIVATE boost_common_flags)
boost_configure_output_dirs(shader)

# 15. _d3dcompiler-gpu-cpu-boost-native32.dll — D3DCompile HLSL -> DXBC derleyici ve DXGI GPU sorgusu
add_library(d3dcompiler_boost SHARED
    "src/graphics/d3d_compiler_bridge.cpp"
)
set_target_properties(d3dcompiler_boost PROPERTIES
    OUTPUT_NAME "_d3dcompiler-gpu-cpu-boost-native32"
    PREFIX ""
)
target_compile_definitions(d3dcompiler_boost PRIVATE
    BOOST_D3DCOMP_EXPORTS
    WIN32_LEAN_AND_MEAN
    NOMINMAX
)
target_link_libraries(d3dcompiler_boost PRIVATE
    boost_common_flags
    d3dcompiler
    dxgi
)
boost_configure_output_dirs(d3dcompiler_boost)

# 16. WindowsBoost.dll — D3D11 GPU + AVX2/CPU yazılım geri dönüşlü 2B çizim yüzeyi motoru
add_library(WindowsBoost SHARED
    "src/graphics/windows_boost.cpp"
)
set_target_properties(WindowsBoost PROPERTIES OUTPUT_NAME "WindowsBoost" PREFIX "")
target_compile_definitions(WindowsBoost PRIVATE
    BOOST_WINDOWS_EXPORTS
    WIN32_LEAN_AND_MEAN
    NOMINMAX
)
target_link_libraries(WindowsBoost PRIVATE
    boost_common_flags
    d3d11
    dxgi
    gdi32
    user32
)
boost_configure_output_dirs(WindowsBoost)

# ==============================================================================
# BÖLÜM 3: KOD DÜZENLEYİCİ, YERELLEŞTİRME, GÖRSEL TASARIMCI VE MASAÜSTÜ IDE
# ==============================================================================

# 17. CodeText.dll — Satır bazlı sözdizimi renklendirme, katlama, tamamlama ve 6 dilli i18n motoru
add_library(CodeText SHARED
    "src/codetext/codetext_core.cpp"
    "src/i18n/multi_lang.cpp"
)
set_target_properties(CodeText PROPERTIES OUTPUT_NAME "CodeText" PREFIX "")
target_compile_definitions(CodeText PRIVATE BOOST_CODETEXT_EXPORTS)
target_link_libraries(CodeText PRIVATE boost_common_flags)
boost_configure_output_dirs(CodeText)

# 18. TR-tr.dll — Türkçe arayüz ve tanılayıcı yerelleştirme sözlüğü
add_library(TR-tr SHARED
    "src/i18n/tr_tr.cpp"
)
set_target_properties(TR-tr PROPERTIES OUTPUT_NAME "TR-tr" PREFIX "")
target_compile_definitions(TR-tr PRIVATE BOOST_I18N_TR_EXPORTS)
target_link_libraries(TR-tr PRIVATE boost_common_flags)
boost_configure_output_dirs(TR-tr)

# 19. EN-en.dll — İngilizce arayüz ve tanılayıcı yerelleştirme sözlüğü
add_library(EN-en SHARED
    "src/i18n/en_en.cpp"
)
set_target_properties(EN-en PROPERTIES OUTPUT_NAME "EN-en" PREFIX "")
target_compile_definitions(EN-en PRIVATE BOOST_I18N_EN_EXPORTS)
target_link_libraries(EN-en PRIVATE boost_common_flags)
boost_configure_output_dirs(EN-en)

# 20. BoostDesigner.dll — Çift yönlü .bsd görsel tasarımcı belge, 8 tutamaç ve undo/redo motoru
add_library(BoostDesigner SHARED
    "src/designer/designer_core.cpp"
)
set_target_properties(BoostDesigner PROPERTIES OUTPUT_NAME "BoostDesigner" PREFIX "")
target_compile_definitions(BoostDesigner PRIVATE BOOST_DESIGNER_EXPORTS)
target_link_libraries(BoostDesigner PRIVATE boost_common_flags)
boost_configure_output_dirs(BoostDesigner)

# 21. BoostIDEWork.dll — .bscx manifest JSON okuma/yazma ve IDE derle-çalıştır iş katmanı
add_library(BoostIDEWork SHARED
    "src/ide/ide_workspace.cpp"
)
set_target_properties(BoostIDEWork PROPERTIES OUTPUT_NAME "BoostIDEWork" PREFIX "")
target_compile_definitions(BoostIDEWork PRIVATE
    BOOST_IDE_WORK_EXPORTS
    WIN32_LEAN_AND_MEAN
    NOMINMAX
)
target_link_libraries(BoostIDEWork PRIVATE
    boost_common_flags
    UTF
)
boost_configure_output_dirs(BoostIDEWork)

# 22. GUI-IDE.dll — Boost masaüstü IDE ana pencere, kod düzenleyici, tasarımcı, renk seçici ve MP4 splash kabuğu
add_library(GUI-IDE SHARED
    "src/ide/ide_shell.cpp"
    "src/ide/splash_player.cpp"
)
set_target_properties(GUI-IDE PROPERTIES OUTPUT_NAME "GUI-IDE" PREFIX "")
target_compile_definitions(GUI-IDE PRIVATE
    BOOST_GUI_IDE_EXPORTS
    WIN32_LEAN_AND_MEAN
    NOMINMAX
)
target_include_directories(GUI-IDE PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src/ide")
target_link_libraries(GUI-IDE PRIVATE
    boost_common_flags
    gdi32
    user32
    comdlg32
    dwmapi
    mfplat
    mfreadwrite
    mfuuid
    ole32
    shell32
    shlwapi
    WindowsBoost
    LowWindows10
    LowWindows11
    CodeText
    BoostDesigner
    BoostIDEWork
    BoostPackages
    BoostCrossTarget
    Compiler
    UTF
)
boost_configure_output_dirs(GUI-IDE)

# 23. BoostIDE.exe — WIN32 alt sistemli sıfır iş mantıklı ince IDE giriş noktası (Thin Entry)
#     resources/boost_app.rc gömülü uygulama ikonu (IDI_BOOST_LOGO = 101) sağlar.
add_executable(BoostIDE WIN32
    "src/ide/ide_main.cpp"
    "resources/boost_app.rc"
)
set_target_properties(BoostIDE PROPERTIES OUTPUT_NAME "BoostIDE")
target_compile_definitions(BoostIDE PRIVATE
    WIN32_LEAN_AND_MEAN
    NOMINMAX
)
if(MSVC)
    # ide_main.cpp hem wWinMain hem main sağladığı için /SUBSYSTEM:WINDOWS girişi kesinleştirilir.
    target_link_options(BoostIDE PRIVATE /ENTRY:wWinMainCRTStartup)
endif()
target_link_libraries(BoostIDE PRIVATE
    boost_common_flags
    GUI-IDE
    UTF
    shell32
    user32
)
boost_configure_output_dirs(BoostIDE)
# Çalışma zamanında pencere/ikon yükleyicileri ve Sürüm Notları sekmesi için dosyalar build dizinine kopyalanır.
add_custom_command(TARGET BoostIDE POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/resources/boost_logo.ico"
        "$<TARGET_FILE_DIR:BoostIDE>/boost_logo.ico"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/RELEASE_NOTES.md"
        "$<TARGET_FILE_DIR:BoostIDE>/RELEASE_NOTES.md"
    COMMENT "boost_logo.ico ve RELEASE_NOTES.md build çıktı dizinine kopyalanıyor"
)

# ==============================================================================
# BÖLÜM 4: KOMUT SATIRI DERLEYİCİLERİ (CLI), KABUK YÜRÜTÜCÜLERİ VE API KÖPRÜSÜ
# ==============================================================================

# 24. cmp.exe — Boost birincil komut satırı derleyicisi
#     (Not: Eski process_runner.cpp artık Boost-To-EXE.dll tarafından üstlenildiği için bağlanmaz.)
add_executable(cmp
    "src/cmp/cli_options.cpp"
    "src/cmp/main.cpp"
    "resources/boost_app.rc"
)
set_target_properties(cmp PROPERTIES OUTPUT_NAME "cmp")
target_compile_definitions(cmp PRIVATE
    WIN32_LEAN_AND_MEAN
    NOMINMAX
)
target_include_directories(cmp PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src/cmp")
target_link_libraries(cmp PRIVATE
    boost_common_flags
    UTF
    _mym
    Compiler
    compiler-wgui
    BCFMLZU
    Boost-To-EXE
    Boost-To-DLL
    Boost-To-BIB
    BoostCrossTarget
    BoostPackages
    exe
)
boost_configure_output_dirs(cmp)

# 25. cmp-all.exe — Çoklu kaynak dizini toplu derleme ve BCFMLZU paketleme aracı
add_executable(cmp-all
    "src/cmp/cmp_all_main.cpp"
    "resources/boost_app.rc"
)
set_target_properties(cmp-all PROPERTIES OUTPUT_NAME "cmp-all")
target_compile_definitions(cmp-all PRIVATE
    WIN32_LEAN_AND_MEAN
    NOMINMAX
)
target_link_libraries(cmp-all PRIVATE
    boost_common_flags
    UTF
    _mym
    Compiler
    BCFMLZU
    Boost-To-EXE
)
boost_configure_output_dirs(cmp-all)

# 26. cmp-bash.dll — İzole Bash betiği yürütücüsü
add_library(cmp-bash SHARED
    "src/shells/cmp_bash.cpp"
)
set_target_properties(cmp-bash PROPERTIES OUTPUT_NAME "cmp-bash" PREFIX "")
target_compile_definitions(cmp-bash PRIVATE
    BOOST_CMP_BASH_EXPORTS
    WIN32_LEAN_AND_MEAN
    NOMINMAX
)
target_link_libraries(cmp-bash PRIVATE boost_common_flags)
boost_configure_output_dirs(cmp-bash)

# 27. cmp-cmd.dll — İzole Windows CMD yürütücüsü
add_library(cmp-cmd SHARED
    "src/shells/cmp_cmd.cpp"
)
set_target_properties(cmp-cmd PROPERTIES OUTPUT_NAME "cmp-cmd" PREFIX "")
target_compile_definitions(cmp-cmd PRIVATE
    BOOST_CMP_CMD_EXPORTS
    WIN32_LEAN_AND_MEAN
    NOMINMAX
)
target_link_libraries(cmp-cmd PRIVATE boost_common_flags)
boost_configure_output_dirs(cmp-cmd)

# 28. cmp-ps.dll — İzole PowerShell 5.1 yürütücüsü
add_library(cmp-ps SHARED
    "src/shells/cmp_ps.cpp"
)
set_target_properties(cmp-ps PROPERTIES OUTPUT_NAME "cmp-ps" PREFIX "")
target_compile_definitions(cmp-ps PRIVATE
    BOOST_CMP_PS_EXPORTS
    WIN32_LEAN_AND_MEAN
    NOMINMAX
)
target_link_libraries(cmp-ps PRIVATE boost_common_flags)
boost_configure_output_dirs(cmp-ps)

# 29. cmp-nodejs.dll — İzole Node.js betiği yürütücüsü
add_library(cmp-nodejs SHARED
    "src/shells/cmp_nodejs.cpp"
)
set_target_properties(cmp-nodejs PROPERTIES OUTPUT_NAME "cmp-nodejs" PREFIX "")
target_compile_definitions(cmp-nodejs PRIVATE
    BOOST_CMP_NODE_EXPORTS
    WIN32_LEAN_AND_MEAN
    NOMINMAX
)
target_link_libraries(cmp-nodejs PRIVATE boost_common_flags)
boost_configure_output_dirs(cmp-nodejs)

# 30. BoostAPI.dll — Ekosistem yetenek, modül ve donanım profili JSON köprüsü
add_library(BoostAPI SHARED
    "src/api/boost_api.cpp"
)
set_target_properties(BoostAPI PROPERTIES OUTPUT_NAME "BoostAPI" PREFIX "")
target_compile_definitions(BoostAPI PRIVATE
    BOOST_API_BRIDGE_EXPORTS
    WIN32_LEAN_AND_MEAN
    NOMINMAX
)
target_link_libraries(BoostAPI PRIVATE boost_common_flags)
boost_configure_output_dirs(BoostAPI)

# 31. _app3.dll — App3 çalışma alanı başlatıcı (bootstrap) modülü
add_library(_app3 SHARED
    "src/api/app3_core.cpp"
)
set_target_properties(_app3 PROPERTIES OUTPUT_NAME "_app3" PREFIX "")
target_compile_definitions(_app3 PRIVATE
    BOOST_APP3_EXPORTS
    WIN32_LEAN_AND_MEAN
    NOMINMAX
)
target_link_libraries(_app3 PRIVATE boost_common_flags)
boost_configure_output_dirs(_app3)

# ==============================================================================
# BÖLÜM 5: MONOLİTİK PAKET (bash-ide.dll ve bash-ide.exe)
# ==============================================================================

# 32. bash-ide.dll — Tüm çekirdek Boost modüllerini tek bağımsız DLL içinde statik
#     (BOOST_STATIC + BOOST_MONOLITHIC_BUILD) birleştiren monolitik çalışma zamanı.
add_library(bash-ide-dll SHARED
    "src/utf/utf_core.cpp"
    "src/mym/arena_allocator.cpp"
    "src/framework/runtime_core.cpp"
    "src/compiler/lexer.cpp"
    "src/compiler/parser.cpp"
    "src/compiler/transpiler.cpp"
    "src/compiler/compiler_api.cpp"
    "src/bcfmlzu/bcfmlzu_core.cpp"
    "src/targets/boost_to_exe.cpp"
    "src/targets/boost_to_dll.cpp"
    "src/targets/boost_to_bib.cpp"
    "src/codetext/codetext_core.cpp"
    "src/designer/designer_core.cpp"
    "src/i18n/tr_tr.cpp"
    "src/i18n/en_en.cpp"
    "src/api/boost_api.cpp"
    "src/api/app3_core.cpp"
    "src/shells/cmp_bash.cpp"
    "src/shells/cmp_cmd.cpp"
    "src/shells/cmp_ps.cpp"
    "src/shells/cmp_nodejs.cpp"
    "src/bash_ide/bash_ide_dll.cpp"
)
set_target_properties(bash-ide-dll PROPERTIES
    OUTPUT_NAME "bash-ide"
    PREFIX ""
    # bash-ide.dll ile bash-ide.exe aynı çıktı klasöründe paylaşıldığından Debug bağlayıcı
    # PDB çakışmasını önlemek için yalnızca linker PDB adı ayrıştırılır (derleyici PDB'si
    # CMakeFiles/bash-ide-dll.dir/ altında ayrı kalır).
    PDB_NAME "bash-ide-dll"
)
target_compile_definitions(bash-ide-dll PRIVATE
    BOOST_STATIC
    BOOST_MONOLITHIC_BUILD
    BOOST_BASH_IDE_EXPORTS
    WIN32_LEAN_AND_MEAN
    NOMINMAX
)
target_include_directories(bash-ide-dll PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src/compiler")
target_link_libraries(bash-ide-dll PRIVATE boost_common_flags)
boost_configure_output_dirs(bash-ide-dll)

# 33. bash-ide.exe — Monolitik bash-ide.dll giriş noktasını çağıran ince CLI yürütülebiliri
add_executable(bash-ide
    "src/bash_ide/bash_ide_main.cpp"
    "resources/boost_app.rc"
)
set_target_properties(bash-ide PROPERTIES
    OUTPUT_NAME "bash-ide"
    PDB_NAME "bash-ide-exe"
)
target_compile_definitions(bash-ide PRIVATE
    WIN32_LEAN_AND_MEAN
    NOMINMAX
)
target_link_libraries(bash-ide PRIVATE
    boost_common_flags
    bash-ide-dll
)
boost_configure_output_dirs(bash-ide)

# ==============================================================================
# BÖLÜM 6: AĞ MODÜLLERİ (http, https, wwwroot) VE WGUI DERLEYİCİSİ (compiler-wgui)
# ==============================================================================

# 34. http.dll — WinHTTP tabanlı düz metin HTTP istemci modülü
add_library(http SHARED
    "src/net/http_core.cpp"
)
set_target_properties(http PROPERTIES OUTPUT_NAME "http" PREFIX "")
target_compile_definitions(http PRIVATE
    BOOST_HTTP_EXPORTS
    WIN32_LEAN_AND_MEAN
    NOMINMAX
)
target_link_libraries(http PRIVATE
    boost_common_flags
    UTF
    winhttp
)
boost_configure_output_dirs(http)

# 35. https.dll — WinHTTP + TLS doğrulamalı HTTPS istemci modülü
add_library(https SHARED
    "src/net/https_core.cpp"
)
set_target_properties(https PROPERTIES OUTPUT_NAME "https" PREFIX "")
target_compile_definitions(https PRIVATE
    BOOST_HTTPS_EXPORTS
    WIN32_LEAN_AND_MEAN
    NOMINMAX
)
target_link_libraries(https PRIVATE
    boost_common_flags
    UTF
    winhttp
)
boost_configure_output_dirs(https)

# 36. wwwroot.dll — Winsock2 tabanlı yerel statik dosya HTTP sunucu modülü
add_library(wwwroot SHARED
    "src/net/wwwroot_core.cpp"
)
set_target_properties(wwwroot PROPERTIES OUTPUT_NAME "wwwroot" PREFIX "")
target_compile_definitions(wwwroot PRIVATE
    BOOST_WWWROOT_EXPORTS
    WIN32_LEAN_AND_MEAN
    NOMINMAX
)
target_link_libraries(wwwroot PRIVATE
    boost_common_flags
    UTF
    ws2_32
)
boost_configure_output_dirs(wwwroot)

# 37. compiler-wgui.dll — .bst + .bsd birleştirici yerel Windows GUI (WGUI) derleyici modülü
add_library(compiler-wgui SHARED
    "src/wgui/compiler_wgui.cpp"
)
set_target_properties(compiler-wgui PROPERTIES OUTPUT_NAME "compiler-wgui" PREFIX "")
target_compile_definitions(compiler-wgui PRIVATE
    BOOST_WGUI_EXPORTS
)
target_link_libraries(compiler-wgui PRIVATE
    boost_common_flags
    Compiler
    BoostDesigner
    UTF
    _mym
)
boost_configure_output_dirs(compiler-wgui)

# ==============================================================================
# BÖLÜM 7: SAF C11 ÇEKİRDEK (boost_c_core) VE STANDART KÜTÜPHANE (boost_stdlib)
# ==============================================================================

# 38. boost_c_core.dll — Saf C11 uyumlu 335+ fonksiyonluk temel C-ABI çekirdek DLL'i
#     (Matematik/Easing/Vektör, Metin/Hash/Kodlama, Bit/Renk/PRNG/Geometri)
add_library(boost_c_core SHARED
    "src/c_core/c_math_core.c"
    "src/c_core/c_str_core.c"
    "src/c_core/c_bit_mem_core.c"
)
set_target_properties(boost_c_core PROPERTIES OUTPUT_NAME "boost_c_core" PREFIX "")
target_compile_definitions(boost_c_core PRIVATE BOOST_CCORE_EXPORTS)
target_include_directories(boost_c_core PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include")
if(MSVC)
    # Saf C11 çeviri birimleri için C++-özgü (/permissive-, /EHsc) bayrakları hariç tutulur.
    target_compile_options(boost_c_core PRIVATE
        /W4
        /utf-8
        $<$<CONFIG:Debug>:/Od /Zi /FS>
        $<$<CONFIG:Release>:/O2 /arch:AVX2 /DNDEBUG>
    )
    target_link_options(boost_c_core PRIVATE
        $<$<CONFIG:Debug>:/DEBUG:FASTLINK>
        $<$<CONFIG:Release>:/OPT:REF /OPT:ICF>
    )
else()
    target_compile_options(boost_c_core PRIVATE
        -Wall
        -Wextra
        -Wpedantic
        -fvisibility=hidden
        $<$<CONFIG:Debug>:-O0 -g>
        $<$<CONFIG:Release>:-O3 -mavx2 -DNDEBUG>
    )
endif()
boost_configure_output_dirs(boost_c_core)

# 39. boost_stdlib.dll — C++20/C-ABI 665+ fonksiyonluk Boost Standart Kütüphanesi
#     (Girdi/Mouse/Klavye/Pano, GUI/Bileşen/Animasyon/İzinler, FS/Sistem/JSON/INI/CSV,
#      Koleksiyonlar/Fizik2D/Ses Bip + Genişletilmiş 210+ Güvenlik/Kripto/Sistem/Shell —
#      boost_c_core ile birlikte 1000+ gerçek fonksiyon)
add_library(boost_stdlib SHARED
    "src/stdlib/std_input.cpp"
    "src/stdlib/std_gui_widgets.cpp"
    "src/stdlib/std_fs_sys.cpp"
    "src/stdlib/std_collections_algo.cpp"
    "src/stdlib/std_extended_210.cpp"
)
set_target_properties(boost_stdlib PROPERTIES OUTPUT_NAME "boost_stdlib" PREFIX "")
target_compile_definitions(boost_stdlib PRIVATE
    BOOST_STDLIB_EXPORTS
    WIN32_LEAN_AND_MEAN
    NOMINMAX
)
target_link_libraries(boost_stdlib PRIVATE
    boost_common_flags
    boost_c_core
    hash-bcfmlzu
    LowWindows10
    LowWindows11
    UTF
    _frameworkboost
    WindowsBoost
    bcrypt
    user32
    gdi32
    ole32
    shell32
)
boost_configure_output_dirs(boost_stdlib)

# Boost-To-EXE ve Boost-To-DLL derlemelerinde boost_c_core + boost_stdlib (.lib/.dll)
# çıktı dizininde her zaman hazır olsun diye derleme sırası bağımlılığı tanımlanır.
add_dependencies(Boost-To-EXE boost_c_core boost_stdlib)
add_dependencies(Boost-To-DLL boost_c_core boost_stdlib)

# ==============================================================================
# BÖLÜM 8: YEREL PE64 / .BIB ÇALIŞMA ZAMANI VE HİBRİT GUI HEDEFLERİ (40..44)
# ==============================================================================

# 40. boost45.dll — Boost 4.5 standart yerleşik kütüphane çekirdeği
add_library(boost45 SHARED
    "src/boost45/boost45_core.cpp"
)
set_target_properties(boost45 PROPERTIES OUTPUT_NAME "boost45" PREFIX "")
target_compile_definitions(boost45 PRIVATE
    BOOST_45_EXPORTS
    WIN32_LEAN_AND_MEAN
    NOMINMAX
)
target_link_libraries(boost45 PRIVATE
    boost_common_flags
    boost_c_core
    boost_stdlib
    _frameworkboost
    UTF
    _mym
)
boost_configure_output_dirs(boost45)

# 41. boostwindowshybrid.dll — Windows yerel hibrit GUI pencere ve animasyon motoru
add_library(boostwindowshybrid SHARED
    "src/win_hybrid/hybrid_host.cpp"
)
set_target_properties(boostwindowshybrid PROPERTIES OUTPUT_NAME "boostwindowshybrid" PREFIX "")
target_compile_definitions(boostwindowshybrid PRIVATE
    BOOST_HYBRID_EXPORTS
    WIN32_LEAN_AND_MEAN
    NOMINMAX
)
target_link_libraries(boostwindowshybrid PRIVATE
    boost_common_flags
    WindowsBoost
    LowWindows10
    LowWindows11
    BoostDesigner
    _frameworkboost
    UTF
    user32
    gdi32
)
boost_configure_output_dirs(boostwindowshybrid)

# 42. boostmain.dll — Yerel PE64/.bib yürütücü ana çalışma zamanı (VM & giriş noktası)
add_library(boostmain SHARED
    "src/boostmain/vm_native_exec.cpp"
    "src/boostmain/boostmain_api.cpp"
)
set_target_properties(boostmain PROPERTIES OUTPUT_NAME "boostmain" PREFIX "")
target_compile_definitions(boostmain PRIVATE
    BOOST_MAIN_EXPORTS
    WIN32_LEAN_AND_MEAN
    NOMINMAX
)
target_link_libraries(boostmain PRIVATE
    boost_common_flags
    boost45
    boostwindowshybrid
    _frameworkboost
    BCFMLZU
    UTF
    _mym
)
boost_configure_output_dirs(boostmain)

# 43. exe.dll — Yerel .bib kodlayıcı/çözücü ve doğrudan Windows PE64 (.exe/.dll) üreticisi
add_library(exe SHARED
    "src/native_exe/bib_codec.cpp"
    "src/native_exe/pe64_emitter.cpp"
    "src/native_exe/exe_dll_api.cpp"
)
set_target_properties(exe PROPERTIES OUTPUT_NAME "exe" PREFIX "")
target_compile_definitions(exe PRIVATE
    BOOST_EXE_EXPORTS
    WIN32_LEAN_AND_MEAN
    NOMINMAX
)
target_link_libraries(exe PRIVATE
    boost_common_flags
    BCFMLZU
    UTF
)
boost_configure_output_dirs(exe)

# 44. bwh.exe — Boost Windows Hybrid (.bib / .bst / .bsd) doğrudan çalıştırıcı ve test aracı
add_executable(bwh
    "src/win_hybrid/bwh_main.cpp"
    "resources/boost_app.rc"
)
set_target_properties(bwh PROPERTIES OUTPUT_NAME "bwh")
target_compile_definitions(bwh PRIVATE
    WIN32_LEAN_AND_MEAN
    NOMINMAX
)
target_link_libraries(bwh PRIVATE
    boost_common_flags
    boostmain
    boost45
    boostwindowshybrid
    _frameworkboost
    exe
    Compiler
    UTF
)
boost_configure_output_dirs(bwh)

# ==============================================================================
# BÖLÜM 9: BCFMLZU CLI VE .BIB DERLEYİCİ / MOTOR EKOSİSTEMİ (45..50)
# ==============================================================================

# 45. BCFMLZU.exe — BCFMLZU ikili paket inceleme, doğrulama, yama, hash ve dönüştürme CLI aracı
add_executable(BCFMLZU_cli
    "src/bcfmlzu/bcfmlzu_cli_main.cpp"
    "resources/boost_app.rc"
)
set_target_properties(BCFMLZU_cli PROPERTIES
    OUTPUT_NAME "BCFMLZU"
    PDB_NAME "BCFMLZU-exe"
)
target_compile_definitions(BCFMLZU_cli PRIVATE
    WIN32_LEAN_AND_MEAN
    NOMINMAX
)
target_link_libraries(BCFMLZU_cli PRIVATE
    boost_common_flags
    BCFMLZU
    hash-bcfmlzu
    boostmain
    UTF
)
boost_configure_output_dirs(BCFMLZU_cli)
add_custom_command(TARGET BCFMLZU_cli POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/BCFMLZU.ini"
        "$<TARGET_FILE_DIR:BCFMLZU_cli>/BCFMLZU.ini"
    COMMENT "BCFMLZU.ini yapılandırma dosyası build çıktı dizinine kopyalanıyor"
)

# 46. bib.dll — Boost Intermediate Binary (.bib) çekirdek işleme ve çalışma zamanı motoru
add_library(bib SHARED
    "src/bib/bib_engine.cpp"
)
set_target_properties(bib PROPERTIES OUTPUT_NAME "bib" PREFIX "")
target_compile_definitions(bib PRIVATE
    BOOST_BIB_EXPORTS
    WIN32_LEAN_AND_MEAN
    NOMINMAX
)
target_link_libraries(bib PRIVATE
    boost_common_flags
    exe
    boostmain
    hash-bcfmlzu
    BCFMLZU
    UTF
)
boost_configure_output_dirs(bib)

# 47. boostmainbib0.dll — BoostMain .bib Sıfır-Gecikme (Zero-Overhead) Köprü Yükleyicisi
add_library(boostmainbib0 SHARED
    "src/bib/boostmain_bib0.cpp"
)
set_target_properties(boostmainbib0 PROPERTIES OUTPUT_NAME "boostmainbib0" PREFIX "")
target_compile_definitions(boostmainbib0 PRIVATE
    BOOST_MAINBIB0_EXPORTS
    WIN32_LEAN_AND_MEAN
    NOMINMAX
)
target_link_libraries(boostmainbib0 PRIVATE
    boost_common_flags
    bib
    boostmain
    UTF
)
boost_configure_output_dirs(boostmainbib0)

# 48. bibcompiler.dll — .bst/.bsd/.bib -> Yerel PE64 .exe/.dll/.bib derleme çekirdeği
add_library(bibcompiler SHARED
    "src/bib/bibcompiler_core.cpp"
)
set_target_properties(bibcompiler PROPERTIES
    OUTPUT_NAME "bibcompiler"
    PREFIX ""
    PDB_NAME "bibcompiler-dll"
)
target_compile_definitions(bibcompiler PRIVATE
    BOOST_BIBCOMP_EXPORTS
    WIN32_LEAN_AND_MEAN
    NOMINMAX
)
target_link_libraries(bibcompiler PRIVATE
    boost_common_flags
    Compiler
    bib
    exe
    BCFMLZU
    hash-bcfmlzu
    UTF
)
boost_configure_output_dirs(bibcompiler)

# 49. bibcompiler.exe — bibcompiler.dll komut satırı ön yüzü
add_executable(bibcompiler_cli
    "src/bib/bibcompiler_main.cpp"
    "resources/boost_app.rc"
)
set_target_properties(bibcompiler_cli PROPERTIES
    OUTPUT_NAME "bibcompiler"
    PDB_NAME "bibcompiler-exe"
)
target_compile_definitions(bibcompiler_cli PRIVATE
    WIN32_LEAN_AND_MEAN
    NOMINMAX
)
target_link_libraries(bibcompiler_cli PRIVATE
    boost_common_flags
    bibcompiler
    bib
    boostmainbib0
    exe
    BCFMLZU
    UTF
)
boost_configure_output_dirs(bibcompiler_cli)

# ==============================================================================
# BÖLÜM 10: PAKET EKOSİSTEMİ, ÇAPRAZ PLATFORM HEDEFLERİ VE KURULUM SİHİRBAZI (v5.5.0)
# ==============================================================================

# 50. BoostPackages.dll — 45 yerleşik paket, Boost Rules (AI) ve .bpack/.bpackext/.b7zip motoru
add_library(BoostPackages SHARED
    "src/packages/packages_core.cpp"
)
set_target_properties(BoostPackages PROPERTIES OUTPUT_NAME "BoostPackages" PREFIX "")
target_compile_definitions(BoostPackages PRIVATE
    BOOST_PACKAGES_EXPORTS
    WIN32_LEAN_AND_MEAN
    NOMINMAX
)
target_link_libraries(BoostPackages PRIVATE
    boost_common_flags
    hash-bcfmlzu
    UTF
)
boost_configure_output_dirs(BoostPackages)

# 51. BoostCrossTarget.dll — Gerçek 64-bit Linux ELF64 ve macOS Mach-O64 hedef üreticisi
add_library(BoostCrossTarget SHARED
    "src/cross/cross_emitters.cpp"
)
set_target_properties(BoostCrossTarget PROPERTIES OUTPUT_NAME "BoostCrossTarget" PREFIX "")
target_compile_definitions(BoostCrossTarget PRIVATE
    BOOST_CROSS_EXPORTS
    WIN32_LEAN_AND_MEAN
    NOMINMAX
)
target_link_libraries(BoostCrossTarget PRIVATE
    boost_common_flags
    UTF
)
boost_configure_output_dirs(BoostCrossTarget)

# 52. BoostInstaller.exe — Direct2D Modern Dark kurulum sihirbazı (WIN32)
add_executable(BoostInstaller WIN32
    "src/installer/installer_main.cpp"
    "resources/boost_app.rc"
)
set_target_properties(BoostInstaller PROPERTIES OUTPUT_NAME "BoostInstaller")
target_compile_definitions(BoostInstaller PRIVATE
    WIN32_LEAN_AND_MEAN
    NOMINMAX
)
if(MSVC)
    target_link_options(BoostInstaller PRIVATE /ENTRY:wWinMainCRTStartup)
endif()
target_link_libraries(BoostInstaller PRIVATE
    boost_common_flags
    BoostPackages
    LowWindows10
    LowWindows11
    UTF
    d2d1
    dwrite
    ole32
    shell32
    user32
    gdi32
)
boost_configure_output_dirs(BoostInstaller)

# 53. BoostIDE-RmlUi.exe — RmlUi 6.3 + Direct3D 11 + FreeType IDE kabuğu (v6.0)
set(RMLUI_INSTALL_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party/RmlUi-6.3/install")
if(EXISTS "${RMLUI_INSTALL_DIR}/lib/rmlui.lib")
    find_package(Freetype REQUIRED)
    add_executable(BoostIDE-RmlUi WIN32
        "src/ide_rmlui/rmlui_ide_main.cpp"
        "third_party/RmlUi-6.3/Backends/RmlUi_Platform_Win32.cpp"
        "third_party/RmlUi-6.3/Backends/RmlUi_Renderer_DX11.cpp"
        "resources/boost_app.rc"
    )
    set_target_properties(BoostIDE-RmlUi PROPERTIES OUTPUT_NAME "BoostIDE-RmlUi")
    target_include_directories(BoostIDE-RmlUi PRIVATE
        "${RMLUI_INSTALL_DIR}/include"
        "${CMAKE_CURRENT_SOURCE_DIR}/third_party/RmlUi-6.3/Backends"
    )
    target_compile_definitions(BoostIDE-RmlUi PRIVATE
        RMLUI_STATIC_LIB
        WIN32_LEAN_AND_MEAN
        NOMINMAX
    )
    target_compile_options(BoostIDE-RmlUi PRIVATE /W3 /utf-8 /EHsc /permissive)
    if(MSVC)
        target_link_options(BoostIDE-RmlUi PRIVATE /ENTRY:wWinMainCRTStartup)
    endif()
    target_link_libraries(BoostIDE-RmlUi PRIVATE
        boost_common_flags
        "${RMLUI_INSTALL_DIR}/lib/rmlui.lib"
        "${RMLUI_INSTALL_DIR}/lib/rmlui_debugger.lib"
        Freetype::Freetype
        CodeText
        UTF
        d3d11
        dxgi
        d3dcompiler
        mfplat
        mfreadwrite
        mfuuid
        ole32
        shell32
        user32
        gdi32
        imm32
    )
    boost_configure_output_dirs(BoostIDE-RmlUi)
endif()
