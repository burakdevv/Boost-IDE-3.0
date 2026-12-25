# BoostIDE-4.0 — CMake Yapilandirmasi (CMake 3.24+, C++20, Win32 + DirectX 12)
cmake_minimum_required(VERSION 3.24)

# vcpkg kurulu paketleri (C:\vcpkg\installed\x64-windows) — project() oncesinde tanimlanmalidir.
if(NOT DEFINED CMAKE_TOOLCHAIN_FILE AND EXISTS "C:/vcpkg/scripts/buildsystems/vcpkg.cmake")
    set(CMAKE_TOOLCHAIN_FILE "C:/vcpkg/scripts/buildsystems/vcpkg.cmake" CACHE STRING "Vcpkg toolchain file")
endif()
if(NOT DEFINED VCPKG_TARGET_TRIPLET)
    set(VCPKG_TARGET_TRIPLET "x64-windows" CACHE STRING "Vcpkg triplet")
endif()

project(BoostIDE_4_0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

list(APPEND CMAKE_PREFIX_PATH "C:/vcpkg/installed/x64-windows")

find_package(imgui CONFIG REQUIRED)
find_package(implot CONFIG REQUIRED)
find_package(imguizmo CONFIG REQUIRED)
find_package(unofficial-imgui-node-editor CONFIG REQUIRED)
find_package(nfd CONFIG REQUIRED)
find_package(nlohmann_json CONFIG REQUIRED)
find_package(glm CONFIG REQUIRED)

# ImGui 1.93.0 Win32 ve DirectX 12 arka uc (backend) dosyalari
set(IMGUI_BACKEND_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../third_party/imgui_backends")

set(BOOST_IDE_SOURCES
    src/main.cpp
    src/theme.cpp
    src/dx12_context.cpp
    src/bcs_bridge.cpp
    src/code_editor.cpp
    src/viewport_3d.cpp
    src/media_panel.cpp
    src/node_editor_panel.cpp
    src/telemetry_panel.cpp
    src/supabase_panel.cpp
    src/msvc_stl_compat.cpp
    "${IMGUI_BACKEND_DIR}/imgui_impl_win32.cpp"
    "${IMGUI_BACKEND_DIR}/imgui_impl_dx12.cpp"
)

add_executable(BoostIDE-4.0 WIN32 ${BOOST_IDE_SOURCES})

set_target_properties(BoostIDE-4.0 PROPERTIES
    OUTPUT_NAME "BoostIDE-4.0"
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
)

target_include_directories(BoostIDE-4.0 PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${IMGUI_BACKEND_DIR}"
)

# bcs.dll SDK basligi mevcutsa dahil et (sdk/ klasorune dokunulmaz, salt okunur kontrol).
set(BOOST_SDK_INCLUDE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../sdk/include")
if(EXISTS "${BOOST_SDK_INCLUDE_DIR}/bcs_api.h")
    target_include_directories(BoostIDE-4.0 PRIVATE "${BOOST_SDK_INCLUDE_DIR}")
    target_compile_definitions(BoostIDE-4.0 PRIVATE BOOST_HAS_BCS_HEADER=1)
endif()

# bcs hedefi ust CMake uzerinden mevcutsa dogrudan bagla; aksi halde bcs.lib ara.
if(TARGET bcs)
    target_link_libraries(BoostIDE-4.0 PRIVATE bcs)
    target_compile_definitions(BoostIDE-4.0 PRIVATE BOOST_LINKED_BCS_LIB=1)
else()
    find_library(BOOST_BCS_LIBRARY NAMES bcs PATHS
        "${CMAKE_CURRENT_SOURCE_DIR}/../sdk/lib"
        "${CMAKE_CURRENT_SOURCE_DIR}/../sdk/build"
        "${CMAKE_CURRENT_SOURCE_DIR}/../sdk/build/Release"
        "${CMAKE_CURRENT_SOURCE_DIR}/../sdk/build/bin"
        NO_DEFAULT_PATH
    )
    if(BOOST_BCS_LIBRARY)
        target_link_libraries(BoostIDE-4.0 PRIVATE "${BOOST_BCS_LIBRARY}")
        target_compile_definitions(BoostIDE-4.0 PRIVATE BOOST_LINKED_BCS_LIB=1)
    endif()
endif()

target_compile_definitions(BoostIDE-4.0 PRIVATE
    WIN32_LEAN_AND_MEAN
    NOMINMAX
    UNICODE
    _UNICODE
    _CRT_SECURE_NO_WARNINGS
    IMGUI_DEFINE_MATH_OPERATORS
)

if(MSVC)
    target_compile_options(BoostIDE-4.0 PRIVATE
        /W4
        /permissive-
        /utf-8
        /EHsc
        $<$<CONFIG:Release>:/O2 /arch:AVX2 /DNDEBUG>
        $<$<CONFIG:Debug>:/Zi /Od>
    )
    # Ucuncu parti ImGui backend dosyalarindaki uyarilari bastir, kendi kodumuzda /W4 koru.
    set_source_files_properties(
        "${IMGUI_BACKEND_DIR}/imgui_impl_win32.cpp"
        "${IMGUI_BACKEND_DIR}/imgui_impl_dx12.cpp"
        PROPERTIES COMPILE_OPTIONS "/W0"
    )
    target_link_options(BoostIDE-4.0 PRIVATE
        "/SUBSYSTEM:WINDOWS"
        "/ENTRY:WinMainCRTStartup"
    )
endif()

target_link_libraries(BoostIDE-4.0 PRIVATE
    imgui::imgui
    implot::implot
    imguizmo::imguizmo
    unofficial::imgui-node-editor::imgui-node-editor
    nfd::nfd
    nlohmann_json::nlohmann_json
    glm::glm
    d3d12
    dxgi
    d3dcompiler
    dwmapi
    psapi
    winhttp
    crypt32
    bcrypt
    ws2_32
    shell32
    ole32
    windowscodecs
    winmm
    mfplat
    mfreadwrite
    mfuuid
    propsys
    shlwapi
    advapi32
    user32
    gdi32
    imm32
)

# Yapilandirma dosyasini calistirilabilir dosya yanina kopyala.
add_custom_command(TARGET BoostIDE-4.0 POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:BoostIDE-4.0>/config"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/config/supabase_config.json"
        "$<TARGET_FILE_DIR:BoostIDE-4.0>/config/supabase_config.json"
    COMMENT "supabase_config.json cikti klasorune kopyalaniyor"
)

# Ust duzey derlemede taze bcs.dll zaten ayni cikti klasorundedir; yalnizca bagimsiz derlemede kopyala.
if(NOT TARGET bcs)
    file(GLOB BOOST_SDK_RUNTIME_DLLS "${CMAKE_CURRENT_SOURCE_DIR}/../sdk/build/*.dll")
    foreach(_sdk_dll IN LISTS BOOST_SDK_RUNTIME_DLLS)
        add_custom_command(TARGET BoostIDE-4.0 POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${_sdk_dll}"
                "$<TARGET_FILE_DIR:BoostIDE-4.0>/"
            COMMENT "SDK DLL kopyalaniyor: ${_sdk_dll}"
        )
    endforeach()
endif()
