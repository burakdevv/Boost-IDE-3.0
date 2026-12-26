# ============================================================================
# Dosya:   CMakeLists.txt
# Modül:   Boost.Build
# Amaç:    Boost 6.0 CMD ekosistemi için hedef odaklı (target-based) CMake 3.24+
#          yapılandırması: 2 DLL (boost_core.dll, boost_packs.dll), 2 EXE
#          (boost.exe, boost-packs.exe) ve birim/entegrasyon test paketi.
# ============================================================================
cmake_minimum_required(VERSION 3.24)
project(BoostCompilerEcosystem VERSION 6.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Ortak derleyici uyarı ve optimizasyon arayüz hedefi (global komutlar yasaktır)
add_library(boost_compile_options INTERFACE)
if(MSVC)
  target_compile_options(boost_compile_options INTERFACE
    /W4 /permissive- /utf-8 /EHsc /D_CRT_SECURE_NO_WARNINGS
    $<$<CONFIG:Release>:/O2 /Ob2 /GL /arch:AVX2 /DNDEBUG>
  )
  target_link_options(boost_compile_options INTERFACE
    $<$<CONFIG:Release>:/LTCG>
  )
else()
  target_compile_options(boost_compile_options INTERFACE
    -Wall -Wextra -Wpedantic
    $<$<CONFIG:Release>:-O3 -flto -march=x86-64-v3 -DNDEBUG>
  )
endif()

# ============================================================================
# DLL 1: boost_core.dll (Dil VM + Lua mantığı + WinHTTP + PE64/BIB/MCHB/BOOST)
# ============================================================================
add_library(boost_core SHARED
  src/core/crypto.cpp
  src/core/http_client.cpp
  src/core/emitters.cpp
  src/core/lang_vm.cpp
  src/core/core_api.cpp
)
target_include_directories(boost_core
  PUBLIC  "${CMAKE_CURRENT_SOURCE_DIR}/include"
  PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src"
)
target_compile_definitions(boost_core PRIVATE BOOST_CORE_EXPORTS)
target_link_libraries(boost_core
  PRIVATE boost_compile_options bcrypt winhttp
)
set_target_properties(boost_core PROPERTIES
  OUTPUT_NAME "boost_core"
  RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
  ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib"
)

# ============================================================================
# DLL 2: boost_packs.dll (CMD Paket Yöneticisi Çekirdeği + Kayıt Defteri)
# ============================================================================
add_library(boost_packs SHARED
  src/packs/packs_api.cpp
)
target_include_directories(boost_packs
  PUBLIC  "${CMAKE_CURRENT_SOURCE_DIR}/include"
  PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src"
)
target_compile_definitions(boost_packs PRIVATE BOOST_PACKS_EXPORTS)
target_link_libraries(boost_packs
  PUBLIC  boost_core
  PRIVATE boost_compile_options
)
set_target_properties(boost_packs PROPERTIES
  OUTPUT_NAME "boost_packs"
  RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
  ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib"
)

# ============================================================================
# EXE 1: boost.exe (CMD Derleyici + Sürükle-Bırak Menü + Lua REPL + Self-Host)
# ============================================================================
add_executable(boost_cli
  src/apps/boost_cli_main.cpp
)
target_include_directories(boost_cli PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(boost_cli PRIVATE boost_core boost_packs boost_compile_options)
set_target_properties(boost_cli PROPERTIES
  OUTPUT_NAME "boost"
  RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
)

# ============================================================================
# EXE 2: boost-packs.exe (Entegre CMD Paket Kurucu)
# ============================================================================
add_executable(boost_packs_cli
  src/apps/boost_packs_main.cpp
)
target_include_directories(boost_packs_cli PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(boost_packs_cli PRIVATE boost_core boost_packs boost_compile_options)
set_target_properties(boost_packs_cli PROPERTIES
  OUTPUT_NAME "boost-packs"
  RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
)

# ============================================================================
# Test Paketi (CTest)
# ============================================================================
enable_testing()
add_executable(boost_tests
  tests/boost_tests.cpp
)
target_include_directories(boost_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(boost_tests PRIVATE boost_core boost_packs boost_compile_options)
set_target_properties(boost_tests PROPERTIES
  RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
)
add_test(NAME boost_all_tests COMMAND boost_tests)
