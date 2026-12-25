# =============================================================================
# Boost 4.0 — Ust Duzey (Top-Level) CMake Yapilandirmasi
# C++20 | CMP0091 NEW | /MD | /W4 (ucuncu parti /W3) | /utf-8 /EHsc /arch:AVX2
# Hedefler: bcs (bcs.dll), bibcompiler_sdk, BoostIDE-4.0, BoostInstaller-4.0
# =============================================================================
cmake_minimum_required(VERSION 3.24)

# Dinamik CRT (/MD ve /MDd) secimi icin CMP0091 politikasini zorla (project() oncesi)
if(POLICY CMP0091)
    cmake_policy(SET CMP0091 NEW)
endif()

# Varsayilan vcpkg arac zinciri (CLI'dan -DCMAKE_TOOLCHAIN_FILE verilmediyse)
if(NOT DEFINED CMAKE_TOOLCHAIN_FILE AND EXISTS "C:/vcpkg/scripts/buildsystems/vcpkg.cmake")
    set(CMAKE_TOOLCHAIN_FILE "C:/vcpkg/scripts/buildsystems/vcpkg.cmake" CACHE STRING "Vcpkg toolchain file")
endif()
if(NOT DEFINED VCPKG_TARGET_TRIPLET)
    set(VCPKG_TARGET_TRIPLET "x64-windows" CACHE STRING "Vcpkg target triplet")
endif()

# Release/Debug icin MSVC dinamik calisma zamani kutuphanesi (/MD / /MDd)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>DLL" CACHE STRING "MSVC runtime library" FORCE)

project(Boost_4_0
    VERSION 4.0.0
    DESCRIPTION "Boost 4.0 Core SDK, IDE ve Kurulum Sihirbazi"
    LANGUAGES CXX
)

# C++20 zorunludur; derleyiciye ozel uzantilar kapatilir
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Tum calistirilabilir dosyalar ve DLL'ler tek bin/ dizininde toplanir
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")

# vcpkg kurulu paket kokunu arama yollarina ekle
if(NOT DEFINED BOOST_VCPKG_INSTALLED)
    set(BOOST_VCPKG_INSTALLED "C:/vcpkg/installed/x64-windows" CACHE PATH "vcpkg x64-windows installed root")
endif()
list(APPEND CMAKE_PREFIX_PATH "${BOOST_VCPKG_INSTALLED}")

# Windows temel baslik kisitlamalari ve global derleyici tanimlari (hedef tabanli yayilim)
add_library(boost_4_0_build_options INTERFACE)
target_compile_definitions(boost_4_0_build_options INTERFACE
    WIN32_LEAN_AND_MEAN
    NOMINMAX
    UNICODE
    _UNICODE
)
if(MSVC)
    target_compile_options(boost_4_0_build_options INTERFACE
        /W4
        /utf-8
        /EHsc
        /permissive-
        $<$<CONFIG:Release>:/O2 /arch:AVX2 /DNDEBUG>
        $<$<CONFIG:Debug>:/Od /Zi>
    )
endif()

# Ucuncu parti kaynaklar icin /W3 uyari seviyesi arayuz hedefi
add_library(boost_4_0_third_party_options INTERFACE)
if(MSVC)
    target_compile_options(boost_4_0_third_party_options INTERFACE
        /W3
        /utf-8
        /EHsc
        $<$<CONFIG:Release>:/O2 /arch:AVX2 /DNDEBUG>
    )
endif()

# Alt projeler: once SDK (bcs + bibcompiler_sdk), sonra IDE (bcs'e baglanir), en son Installer
add_subdirectory(sdk)
add_subdirectory(ide)
add_subdirectory(installer)
