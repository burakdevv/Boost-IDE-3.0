# Boost 4.0 Core SDK CMake yapılandırması
# Hedefler: bcs (SHARED -> bcs.dll) ve bibcompiler_sdk (EXECUTABLE -> bibcompiler_sdk.exe)
cmake_minimum_required(VERSION 3.24)

project(Boost40CoreSDK
    VERSION 4.0.0
    LANGUAGES CXX
)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# vcpkg kurulum kökü (varsayılan: C:/vcpkg/installed/x64-windows)
if(NOT DEFINED BOOST_VCPKG_INSTALLED)
    set(BOOST_VCPKG_INSTALLED "C:/vcpkg/installed/x64-windows" CACHE PATH "vcpkg x64-windows installed root")
endif()

# Paket aramasında vcpkg share dizinlerini doğrudan kullan
list(APPEND CMAKE_PREFIX_PATH "${BOOST_VCPKG_INSTALLED}")

find_package(assimp CONFIG REQUIRED)
find_package(glm CONFIG REQUIRED)
find_package(nlohmann_json CONFIG REQUIRED)

set(BCS_INCLUDE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/include")
set(VCPKG_INCLUDE_DIR "${BOOST_VCPKG_INSTALLED}/include")
set(VCPKG_BIN_DIR "${BOOST_VCPKG_INSTALLED}/bin")

# ---------------------------------------------------------------------------
# Hedef 1: bcs (SHARED -> bcs.dll)
# ---------------------------------------------------------------------------
add_library(bcs SHARED
    src/bcs_core.cpp
    src/bcs_media.cpp
    src/bcs_3d_engine.cpp
    src/bcs_compiler_sdk.cpp
    src/bcs_exports_catalog.cpp
)

set_target_properties(bcs PROPERTIES
    OUTPUT_NAME "bcs"
    WINDOWS_EXPORT_ALL_SYMBOLS OFF
    CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON
)

target_include_directories(bcs
    PUBLIC
        "${BCS_INCLUDE_DIR}"
    PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src"
        "${VCPKG_INCLUDE_DIR}"
)

target_compile_definitions(bcs
    PRIVATE
        BCS_EXPORTS
        WIN32_LEAN_AND_MEAN
        NOMINMAX
        _CRT_SECURE_NO_WARNINGS
        UNICODE
        _UNICODE
)

if(MSVC)
    target_compile_options(bcs PRIVATE
        /W4
        /permissive-
        /utf-8
        /EHsc
        $<$<CONFIG:Release>:/O2;/Ob2;/arch:AVX2;/DNDEBUG>
        $<$<CONFIG:Debug>:/Od;/Zi>
    )
endif()

target_link_libraries(bcs
    PRIVATE
        assimp::assimp
        glm::glm
        nlohmann_json::nlohmann_json
        d3d12
        dxgi
        d3dcompiler
        mfplat
        mfreadwrite
        mfuuid
        ole32
        bcrypt
        shlwapi
        winmm
        version
)

# ---------------------------------------------------------------------------
# Hedef 2: bibcompiler_sdk (EXECUTABLE -> bibcompiler_sdk.exe)
# ---------------------------------------------------------------------------
add_executable(bibcompiler_sdk
    src/bibcompiler_sdk_main.cpp
)

set_target_properties(bibcompiler_sdk PROPERTIES
    OUTPUT_NAME "bibcompiler_sdk"
)

target_include_directories(bibcompiler_sdk
    PRIVATE
        "${BCS_INCLUDE_DIR}"
        "${CMAKE_CURRENT_SOURCE_DIR}/src"
)

target_compile_definitions(bibcompiler_sdk
    PRIVATE
        WIN32_LEAN_AND_MEAN
        NOMINMAX
        _CRT_SECURE_NO_WARNINGS
        UNICODE
        _UNICODE
)

if(MSVC)
    target_compile_options(bibcompiler_sdk PRIVATE
        /W4
        /permissive-
        /utf-8
        /EHsc
        $<$<CONFIG:Release>:/O2;/Ob2;/arch:AVX2;/DNDEBUG>
        $<$<CONFIG:Debug>:/Od;/Zi>
    )
endif()

target_link_libraries(bibcompiler_sdk
    PRIVATE
        bcs
)

# Çalışma zamanı DLL kopyalama (assimp ve bağımlılıkları bin/ klasöründen alınır)
set(BCS_RUNTIME_DLLS
    "assimp-vc145-mt.dll"
    "kubazip.dll"
    "libminizip.dll"
    "libz.dll"
    "poly2tri.dll"
    "pugixml.dll"
    "bz2.dll"
)

foreach(_dll IN LISTS BCS_RUNTIME_DLLS)
    if(EXISTS "${VCPKG_BIN_DIR}/${_dll}")
        add_custom_command(TARGET bibcompiler_sdk POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${VCPKG_BIN_DIR}/${_dll}"
                "$<TARGET_FILE_DIR:bibcompiler_sdk>/${_dll}"
            VERBATIM
        )
    endif()
endforeach()
