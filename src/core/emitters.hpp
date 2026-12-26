#pragma once
/**
 * @file    emitters.hpp
 * @module  Boost.Core.Emitters
 * @purpose .bsm/.bst/.bs/.bsd ayrıştırma, IR/C++20 üretimi ve 5 ikili hedef
 *          (PE64 .exe, PE64 .dll, BOOSTBIB2 .bib, B5MCHB01 .mchb, BOOSTUI1 .boost)
 *          üretici/doğrulayıcı bildirimlerini içerir.
 */

#include "boost/core_api.h"

#include <cstdint>
#include <string>
#include <vector>

namespace boost_core {

/// @brief `.bsm` tek-dosya modülünden ayrıştırılmış bölümler.
struct BsmSections {
  bool        has_logic  = false;
  bool        has_design = false;
  bool        has_three  = false;
  bool        has_hw     = false;
  std::string logic;
  std::string design;
  std::string three;
  std::string hw;
};

/// @brief `.bsm` veya düz `.bst`/`.bs` metnini bölümlere ayırır.
BsmSections SplitBsmSource(const std::string& raw_source);

/// @brief Kaynak koddan deterministik Boost IR (Intermediate Representation) üretir.
std::string EmitIrFromSource(const std::string& raw_source);

/// @brief Kaynak koddan derlenebilir C++20 kodu üretir.
std::string EmitCpp20FromSource(const std::string& raw_source, const std::string& module_name);

/// @brief Gerçek PE64 Windows `.exe` üretir ve doğrular.
int32_t EmitPe64Exe(const std::string& out_path, uint32_t exit_code, uint32_t subsystem);

/// @brief Gerçek PE64 Windows `.dll` (`b5_module_entry` export) üretir ve doğrular.
int32_t EmitPe64Dll(const std::string& out_path, const std::string& internal_name, const std::string& export_sym);

/// @brief PE64 `.exe` veya `.dll` dosyasını yapısal olarak doğrular.
int32_t VerifyPe64File(const std::string& path, BoostPe64Info* out_info);

/// @brief Derlenmiş `.dll` içindeki `int32_t fn(void)` sembolünü yükleyip çağırır.
int32_t InvokeDllEntrySymbol(const std::string& dll_path, const std::string& symbol_name, int32_t* out_ret);

/// @brief `.bst`/`.bs`/`.bsm` kaynağından imzalı `BOOSTBIB2` `.bib` üretir.
int32_t EmitBibFromSource(const std::string& raw_source, const std::string& out_path, const std::string& mod_name);

/// @brief `BOOSTBIB2` `.bib` dosyasının CRC-64 ve SHA-256 bütünlüğünü doğrular.
int32_t VerifyBibFile(const std::string& path, BoostBibInfo* out_info);

/// @brief `BOOSTBIB2` `.bib` dosyasını doğrulayıp dahili bayt kodu VM'inde yürütür.
int32_t RunBibFile(const std::string& path, std::string& out_text);

/// @brief `B5MCHB01` `.mchb` konteynerini üretir.
int32_t EmitMchbContainer(const std::string& out_path,
                          const std::string& mod_name,
                          const std::string& bib_path,
                          const std::string& dll_path,
                          const std::string& boost_path,
                          const std::string& settings_kv);

/// @brief `B5MCHB01` `.mchb` dosyasını doğrular.
int32_t VerifyMchbFile(const std::string& path, BoostMchbInfo* out_info);

/// @brief `BOOSTUI1` `.boost` ikili tasarım dosyasını üretir.
int32_t EmitBoostUiBinary(const std::string& raw_source, const std::string& out_path);

/// @brief `BOOSTUI1` `.boost` dosyasını doğrular.
int32_t VerifyBoostUiFile(const std::string& path, BoostUiInfo* out_info);

} // namespace boost_core
