/**
 * @file    process_runner.hpp
 * @module  Boost.CLI.NativeBuild (cmp.exe)
 * @purpose Compiler.dll tarafından üretilen C++20 kodunu sistemdeki cl.exe (veya clang++)
 *          ile _frameworkboost.dll bağlantılı gerçek bir Windows .exe dosyasına derler.
 */
#pragma once

#include <string>
#include <string_view>

namespace boost::cli {

/// @brief Native C++20 -> .exe derleme parametreleri.
struct NativeBuildRequest {
    std::string cpp_source;
    std::string output_exe_path;
};

/**
 * @brief  Üretilen C++20 kodunu geçici dosyaya yazar, sistemdeki cl.exe (gerekirse
 *         vcvarsall.bat x64 ile) veya clang++ ile _frameworkboost.lib bağlayarak
 *         gerçek Windows .exe çıktısını üretir ve çalışma zamanı DLL'lerini yanına kopyalar.
 * @param  request    C++20 kaynak metni ve hedef .exe yolu.
 * @param  out_log    Derleyici stdout/stderr çıktısı.
 * @param  out_error  Hata durumunda kök neden açıklaması.
 * @return Başarılıysa true, hata varsa false.
 */
bool CompileCppToExecutable(
    const NativeBuildRequest& request,
    std::string& out_log,
    std::string& out_error
);

} // namespace boost::cli
