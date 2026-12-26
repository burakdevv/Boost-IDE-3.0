#pragma once
/**
 * @file    lang_vm.hpp
 * @module  Boost.Core.LangVM
 * @purpose Lua mantığında ve Boost 6.0 uyumlu (.bst / .bs / .bsm) dinamik betik
 *          motoru, HTTP istemci bağlayıcısı, dosya G/Ç ve self-hosting derleyici
 *          yerleşik fonksiyonlarını tanımlar.
 */

#include <string>

namespace boost_core {

/// @brief Betik yürütme sonucu: standart çıktı ve hata bilgisi.
struct EvalResult {
  bool        ok = false;
  std::string output;
  std::string error;
};

/**
 * @brief  Verilen Boost/Lua kaynak kodunu (.bst/.bs/.bsm) çalıştırır.
 * @param  source       Ham UTF-8 kaynak kodu.
 * @param  packages_dir `import` / `require` için paket arama dizini.
 * @param  base_dir     Göreli dosya yolları için temel çalışma dizini.
 */
EvalResult EvalBoostScript(const std::string& source,
                           const std::string& packages_dir,
                           const std::string& base_dir = "");

} // namespace boost_core
