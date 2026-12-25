cmake_minimum_required(VERSION 3.24)
project(Boost50 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Ryzen 5 5600 (6C/12T) ve 16 GB DDR4 RAM icin guvenli Ninja derleme/link havuzu
set_property(GLOBAL PROPERTY JOB_POOLS
    compile_pool=8
    link_pool=1
)
set(CMAKE_JOB_POOL_COMPILE compile_pool)
set(CMAKE_JOB_POOL_LINK link_pool)

# Tum ciktilari tek klasorde topla (DLL/EXE yan yana, sifir eksik DLL sorunu)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")

# vcpkg kurulum kokunu belirle
if(NOT DEFINED B5_VCPKG_INCLUDE)
    set(B5_VCPKG_INCLUDE "C:/vcpkg/installed/x64-windows/include")
endif()

# Ortak derleyici seceneklerini yardimci fonksiyonla uygula (global ayar kullanilmaz)
function(b5_apply_common target_name)
    target_include_directories(${target_name} PUBLIC "${CMAKE_SOURCE_DIR}/include")
    target_compile_definitions(${target_name} PRIVATE
        WIN32_LEAN_AND_MEAN
        NOMINMAX
        _CRT_SECURE_NO_WARNINGS
        UNICODE
        _UNICODE
    )
    if(MSVC)
        target_compile_options(${target_name} PRIVATE
            /W4 /permissive- /utf-8 /EHsc /bigobj
            $<$<CONFIG:Release>:/O2 /Ob2 /arch:AVX2 /DNDEBUG>
            $<$<CONFIG:Debug>:/Od /Zi>
        )
    else()
        target_compile_options(${target_name} PRIVATE -Wall -Wextra -Wpedantic)
    endif()
endfunction()

# Yardimci DLL olusturma fonksiyonu
function(b5_add_dll target_name out_name mod_macro source_file)
    add_library(${target_name} SHARED "${source_file}")
    set_target_properties(${target_name} PROPERTIES
        OUTPUT_NAME "${out_name}"
        PREFIX ""
    )
    b5_apply_common(${target_name})
    target_compile_definitions(${target_name} PRIVATE ${mod_macro})
endfunction()

# ==============================================================================
# 1. Core, Security & Architecture DLLs (7)
# ==============================================================================
b5_add_dll(b5_memory       "memory"        B5_MOD_MEMORY       "src/core/memory_dll.cpp")
b5_add_dll(b5_arch32       "32"            B5_MOD_ARCH32       "src/core/arch32_dll.cpp")
b5_add_dll(b5_arch64       "64"            B5_MOD_ARCH64       "src/core/arch64_dll.cpp")

b5_add_dll(b5_security     "boostsecurity" B5_MOD_SECURITY     "src/core/boostsecurity_dll.cpp")
target_link_libraries(b5_security PRIVATE bcrypt)

b5_add_dll(b5_boost        "boost"         B5_MOD_BOOST        "src/core/boost_dll.cpp")
target_link_libraries(b5_boost PRIVATE b5_memory)

b5_add_dll(b5_codesboost   "codesboost"    B5_MOD_CODESBOOST   "src/core/codesboost_dll.cpp")
b5_add_dll(b5_fiber        "fiber"         B5_MOD_FIBER        "src/core/fiber_dll.cpp")

# ==============================================================================
# 2. Compiler, Binary, BIB, EXE, DLL, Machine & Runner DLLs (10)
# ==============================================================================
b5_add_dll(b5_compiler       "compiler"            B5_MOD_COMPILER       "src/compiler/compiler_dll.cpp")
target_link_libraries(b5_compiler PRIVATE b5_codesboost)

b5_add_dll(b5_machinecompile "machinecompile"      B5_MOD_MACHINECOMPILE "src/compiler/machinecompile_dll.cpp")
target_link_libraries(b5_machinecompile PRIVATE b5_arch64)

b5_add_dll(b5_bib            "bib"                 B5_MOD_BIB            "src/compiler/bib_dll.cpp")
target_link_libraries(b5_bib PRIVATE b5_security b5_machinecompile)

b5_add_dll(b5_exe            "exe"                 B5_MOD_EXE            "src/compiler/exe_dll.cpp")
target_link_libraries(b5_exe PRIVATE b5_security)

b5_add_dll(b5_dll            "dll"                 B5_MOD_DLL            "src/compiler/dll_dll.cpp")
target_link_libraries(b5_dll PRIVATE b5_security)

b5_add_dll(b5_cmd_runner     "compiler-cmd-runner" B5_MOD_CMD_RUNNER     "src/compiler/compiler_cmd_runner_dll.cpp")

b5_add_dll(b5_cmd_runner_sdk "cmd-runner-sdk"      B5_MOD_CMD_RUNNER_SDK "src/compiler/cmd_runner_sdk_dll.cpp")
target_link_libraries(b5_cmd_runner_sdk PRIVATE
    b5_compiler b5_machinecompile b5_bib b5_exe b5_dll b5_cmd_runner
)

b5_add_dll(b5_dllrun         "dllrun"              B5_MOD_DLLRUN         "src/runtime/dllrun_dll.cpp")
b5_add_dll(b5_bibrun         "bibrun"              B5_MOD_BIBRUN         "src/runtime/bibrun_dll.cpp")
target_link_libraries(b5_bibrun PRIVATE b5_bib b5_security b5_machinecompile)

b5_add_dll(b5_boostrun       "boostrun"            B5_MOD_BOOSTRUN       "src/runtime/boostrun_dll.cpp")
target_link_libraries(b5_boostrun PRIVATE
    b5_boost b5_memory b5_security b5_bibrun b5_dllrun b5_fiber
)

# ==============================================================================
# 3. Graphics, Physics, Media, Network, i18n & Supabase Packs DLLs (9)
# ==============================================================================
b5_add_dll(b5_physics        "boostide-physics"          B5_MOD_PHYSICS     "src/engine/physics_dll.cpp")

b5_add_dll(b5_fw3d2d         "3d-frameworks-2d-frameworks" B5_MOD_FW3D2D    "src/engine/frameworks_3d_2d_dll.cpp")
target_include_directories(b5_fw3d2d PRIVATE "${B5_VCPKG_INCLUDE}")
target_link_libraries(b5_fw3d2d PRIVATE d3d12 dxgi d3dcompiler)

b5_add_dll(b5_assets2d       "assets2d"                  B5_MOD_ASSETS2D    "src/engine/assets2d_dll.cpp")
target_include_directories(b5_assets2d PRIVATE "${B5_VCPKG_INCLUDE}")

b5_add_dll(b5_assetsvideo    "assetsvideo"               B5_MOD_ASSETSVIDEO "src/engine/assetsvideo_dll.cpp")
target_include_directories(b5_assetsvideo PRIVATE "${B5_VCPKG_INCLUDE}")
target_link_libraries(b5_assetsvideo PRIVATE ole32 mfplat mfreadwrite mfuuid winmm)

b5_add_dll(b5_net            "http-https-wwwroot-ethernet-internet" B5_MOD_NET "src/net/net_dll.cpp")
target_link_libraries(b5_net PRIVATE winhttp ws2_32 iphlpapi)

b5_add_dll(b5_packs          "packs"                     B5_MOD_PACKS       "src/net/packs_dll.cpp")
target_include_directories(b5_packs PRIVATE "${B5_VCPKG_INCLUDE}")
target_link_libraries(b5_packs PRIVATE winhttp b5_security)

b5_add_dll(b5_tr_tr          "tr-TR"                     B5_MOD_TR_TR       "src/i18n/tr_tr_dll.cpp")
b5_add_dll(b5_en_en          "en-EN"                     B5_MOD_EN_EN       "src/i18n/en_en_dll.cpp")
b5_add_dll(b5_langs          "langs"                     B5_MOD_LANGS       "src/i18n/langs_dll.cpp")

# ==============================================================================
# 4. EXEs (3)
# ==============================================================================
add_executable(ccr "src/apps/ccr_main.cpp")
b5_apply_common(ccr)
target_link_libraries(ccr PRIVATE
    b5_boost b5_memory b5_security b5_arch32 b5_arch64 b5_codesboost b5_fiber
    b5_compiler b5_machinecompile b5_bib b5_exe b5_dll b5_cmd_runner b5_cmd_runner_sdk
    b5_dllrun b5_bibrun b5_boostrun b5_packs b5_langs
)

add_executable(main "src/apps/main_app.cpp")
b5_apply_common(main)
target_link_libraries(main PRIVATE
    b5_boost b5_memory b5_security b5_arch32 b5_arch64 b5_fiber
    b5_langs b5_packs b5_bibrun b5_dllrun b5_boostrun
)

add_executable(main2 "src/apps/main2_app.cpp")
b5_apply_common(main2)
target_link_libraries(main2 PRIVATE
    b5_physics b5_fw3d2d b5_assets2d b5_assetsvideo b5_net b5_boost
)

# Yapilandirma dosyasini derleme cikti klasorune kopyala
add_custom_command(TARGET ccr POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_SOURCE_DIR}/config/cli-wenitor.config"
        "${CMAKE_BINARY_DIR}/cli-wenitor.config"
    COMMENT "cli-wenitor.config cikti klasorune kopyalaniyor"
)

# Agent 2 tarafindan eklenecek IDE alt dizini (varsa dahil et)
if(EXISTS "${CMAKE_SOURCE_DIR}/ide/CMakeLists.txt")
    add_subdirectory(ide)
endif()
