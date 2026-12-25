cmake_minimum_required(VERSION 3.24)

# ==============================================================================
# BoostIDE — Boost 5.0 Desktop IDE (Dear ImGui 1.93.0 Docking + FreeType + DX12)
# Donanim hedefi: AMD Ryzen 5 5600 + Radeon RX 580 (8 GB VRAM, CUDA YOK)
# ==============================================================================

find_package(imgui CONFIG REQUIRED)
find_package(implot CONFIG REQUIRED)
find_package(imguizmo CONFIG REQUIRED)
find_package(unofficial-imgui-node-editor CONFIG REQUIRED)
find_package(nfd CONFIG REQUIRED)
find_package(nlohmann_json CONFIG REQUIRED)
find_package(glm CONFIG REQUIRED)

set(B5_IMGUI_BACKEND_DIR "C:/Boost/boost_4_0/third_party/imgui_backends")

add_executable(BoostIDE WIN32
    "src/ide_main.cpp"
    "src/msvc_stl_compat.cpp"
    "${B5_IMGUI_BACKEND_DIR}/imgui_impl_win32.cpp"
    "${B5_IMGUI_BACKEND_DIR}/imgui_impl_dx12.cpp"
)

set_target_properties(BoostIDE PROPERTIES
    OUTPUT_NAME "BoostIDE"
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}"
)

target_include_directories(BoostIDE PRIVATE
    "${CMAKE_SOURCE_DIR}/include"
    "${B5_IMGUI_BACKEND_DIR}"
)

target_compile_definitions(BoostIDE PRIVATE
    WIN32_LEAN_AND_MEAN
    NOMINMAX
    _CRT_SECURE_NO_WARNINGS
    UNICODE
    _UNICODE
)

if(MSVC)
    target_compile_options(BoostIDE PRIVATE
        /W4 /permissive- /utf-8 /EHsc /bigobj
        $<$<CONFIG:Release>:/O2 /Ob2 /arch:AVX2 /DNDEBUG>
        $<$<CONFIG:Debug>:/Od /Zi>
    )
    # imgui_impl_*.cpp dosyalari ucuncu taraf oldugu icin olasi harici uyarilari sinirla
    set_source_files_properties(
        "${B5_IMGUI_BACKEND_DIR}/imgui_impl_win32.cpp"
        "${B5_IMGUI_BACKEND_DIR}/imgui_impl_dx12.cpp"
        PROPERTIES COMPILE_OPTIONS "/W0"
    )
endif()

target_link_libraries(BoostIDE PRIVATE
    # UI, grafik, dugum editoru, diyalog, JSON ve matematik paketleri
    imgui::imgui
    implot::implot
    imguizmo::imguizmo
    unofficial::imgui-node-editor::imgui-node-editor
    nfd::nfd
    nlohmann_json::nlohmann_json
    glm::glm
    # Windows ve DirectX 12 sistem kutuphaneleri (CUDA YOK)
    d3d12
    dxgi
    d3dcompiler
    dwmapi
    winhttp
    # Boost 5.0 DLL baglantilari
    b5_boost
    b5_codesboost
    b5_langs
    b5_packs
    b5_cmd_runner_sdk
    b5_cmd_runner
    b5_compiler
    b5_memory
    b5_arch64
    b5_physics
    b5_fw3d2d
    b5_assets2d
    b5_assetsvideo
    b5_bib
)
