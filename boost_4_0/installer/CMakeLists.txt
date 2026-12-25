# =============================================================================
# BoostInstaller-4.0 — Bagimsiz Win32 + BCrypt Kurulum Sihirbazi (CMake 3.24+)
# Harici vcpkg DLL bagimliligi YOKTUR; saf Win32/COM/BCrypt + C++20 STL.
# =============================================================================
cmake_minimum_required(VERSION 3.24)

if(POLICY CMP0091)
    cmake_policy(SET CMP0091 NEW)
endif()

project(BoostInstaller_4_0
    VERSION 4.0.0
    DESCRIPTION "Boost 4.0 Kurulum Sihirbazi"
    LANGUAGES CXX
)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_executable(BoostInstaller-4.0 WIN32
    installer_4_main.cpp
)

set_target_properties(BoostInstaller-4.0 PROPERTIES
    OUTPUT_NAME "BoostInstaller-4.0"
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
)

target_compile_definitions(BoostInstaller-4.0 PRIVATE
    WIN32_LEAN_AND_MEAN
    NOMINMAX
    UNICODE
    _UNICODE
    _CRT_SECURE_NO_WARNINGS
)

if(MSVC)
    target_compile_options(BoostInstaller-4.0 PRIVATE
        /W4
        /permissive-
        /utf-8
        /EHsc
        $<$<CONFIG:Release>:/O2 /Ob2 /arch:AVX2 /DNDEBUG>
        $<$<CONFIG:Debug>:/Od /Zi>
    )
    target_link_options(BoostInstaller-4.0 PRIVATE
        "/SUBSYSTEM:WINDOWS"
        "/ENTRY:WinMainCRTStartup"
    )
endif()

# Yalnizca Windows sistem kutuphaneleri baglanir (harici runtime DLL gerektirmez)
target_link_libraries(BoostInstaller-4.0 PRIVATE
    bcrypt
    dwmapi
    ole32
    shell32
    shlwapi
    uuid
    advapi32
    user32
    gdi32
)
